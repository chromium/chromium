// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/trusted_vault_connection_impl.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "base/base64url.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/containers/span.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gmock_move_support.h"
#include "base/test/gtest_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/trusted_vault/features.h"
#include "components/trusted_vault/product_key_and_version.h"
#include "components/trusted_vault/proto/vault.pb.h"
#include "components/trusted_vault/proto_string_bytes_conversion.h"
#include "components/trusted_vault/securebox.h"
#include "components/trusted_vault/security_domain_service_client.h"
#include "components/trusted_vault/standalone_trusted_vault_server_constants.h"
#include "components/trusted_vault/test/mock_security_domain_service_client.h"
#include "components/trusted_vault/trusted_vault_connection.h"
#include "components/trusted_vault/trusted_vault_crypto.h"
#include "components/trusted_vault/trusted_vault_histograms.h"
#include "components/trusted_vault/trusted_vault_key_and_version.h"
#include "components/trusted_vault/trusted_vault_request.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "google_apis/gaia/core_account_id.h"
#include "net/base/net_errors.h"
#include "net/http/http_status_code.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"

namespace trusted_vault {

namespace {

using testing::_;
using testing::ByMove;
using testing::ElementsAreArray;
using testing::Eq;
using testing::IsEmpty;
using testing::NotNull;
using testing::Return;
using testing::SizeIs;

const char kEncodedPrivateKey[] =
    "49e052293c29b5a50b0013eec9d030ac2ad70a42fe093be084264647cb04e16f";

std::unique_ptr<SecureBoxKeyPair> MakeTestKeyPair() {
  std::vector<uint8_t> private_key_bytes;
  bool success = base::HexStringToBytes(kEncodedPrivateKey, &private_key_bytes);
  DCHECK(success);
  return SecureBoxKeyPair::CreateByPrivateKeyImport(private_key_bytes);
}

std::vector<uint8_t> GenerateRandomPublicKey() {
  return SecureBoxKeyPair::GenerateRandom()->public_key().ExportToBytes();
}

trusted_vault_pb::SecurityDomain MakeSecurityDomainWithDegradedRecoverability(
    SecurityDomainId security_domain_id,
    bool recoverability_degraded) {
  trusted_vault_pb::SecurityDomain security_domain;
  security_domain.set_name(GetSecurityDomainPath(security_domain_id));
  security_domain.mutable_security_domain_details()
      ->mutable_sync_details()
      ->set_degraded_recoverability(recoverability_degraded);
  return security_domain;
}

trusted_vault_pb::JoinSecurityDomainsResponse MakeJoinSecurityDomainsResponse(
    SecurityDomainId security_domain_id,
    int current_epoch) {
  trusted_vault_pb::JoinSecurityDomainsResponse response;
  trusted_vault_pb::SecurityDomain* security_domain =
      response.mutable_security_domain();
  security_domain->set_name(GetSecurityDomainPath(security_domain_id));
  security_domain->set_current_epoch(current_epoch);
  return response;
}

constexpr char kTestSerializedWrappedPIN[] = "wrapped PIN";
constexpr int kTestKeyVersion = 100;
constexpr int kTestGPMExpirySeconds = 1000000;
constexpr int kTestLSKFExpirySeconds = 1000001;

struct Member {
  enum class MemberType {
    kPhysical,
    kUsableVirtual,
    kUnusableVirtual,
    kGooglePasswordManagerPIN,
    kUnusableGooglePasswordManagerPIN,
    kICloudKeychain,
    kInvalidICloudKeychain,
  };

  MemberType member_type;
  std::vector<std::variant<SecurityDomainId, std::string>> security_domains;
  std::vector<uint8_t> public_key;
  TrustedVaultKeyAndVersion key_and_version;
};

trusted_vault_pb::ListSecurityDomainMembersResponse MakeSecurityDomainMembers(
    const std::vector<Member>& members,
    std::optional<std::string_view> next_page_token) {
  trusted_vault_pb::ListSecurityDomainMembersResponse response;

  for (const Member& member_info : members) {
    std::unique_ptr<SecureBoxPublicKey> public_key =
        SecureBoxPublicKey::CreateByImport(member_info.public_key);
    CHECK(public_key);

    std::string encoded_public_key = base::Base64UrlEncode(
        member_info.public_key, base::Base64UrlEncodePolicy::OMIT_PADDING);

    trusted_vault_pb::SecurityDomainMember* member =
        response.add_security_domain_members();
    member->set_name(kSecurityDomainMemberNamePrefix + encoded_public_key);
    AssignBytesToProtoString(member_info.public_key,
                             member->mutable_public_key());

    for (const auto& security_domain : member_info.security_domains) {
      auto* membership = member->add_memberships();
      membership->set_security_domain(
          std::visit(absl::Overload{
                         [](SecurityDomainId domain) {
                           return GetSecurityDomainPath(domain);
                         },
                         [](const std::string& domain) { return domain; },
                     },
                     security_domain));

      auto* key = membership->add_keys();
      key->set_epoch(member_info.key_and_version.version);
      AssignBytesToProtoString(
          ComputeMemberProof(*public_key, member_info.key_and_version.key),
          key->mutable_member_proof());
      AssignBytesToProtoString(
          ComputeTrustedVaultWrappedKey(*public_key,
                                        member_info.key_and_version.key),
          key->mutable_wrapped_key());
    }

    switch (member_info.member_type) {
      case Member::MemberType::kPhysical:
        member->set_member_type(trusted_vault_pb::SecurityDomainMember::
                                    MEMBER_TYPE_PHYSICAL_DEVICE);
        break;
      case Member::MemberType::kUnusableVirtual:
        member->set_member_type(trusted_vault_pb::SecurityDomainMember::
                                    MEMBER_TYPE_LOCKSCREEN_KNOWLEDGE_FACTOR);
        break;
      case Member::MemberType::kUsableVirtual: {
        member->set_member_type(trusted_vault_pb::SecurityDomainMember::
                                    MEMBER_TYPE_LOCKSCREEN_KNOWLEDGE_FACTOR);
        member->mutable_member_metadata()->set_usable_for_retrieval(true);
        auto* metadata =
            member->mutable_member_metadata()->mutable_lskf_metadata();
        metadata->mutable_expiration_time()->set_seconds(
            kTestLSKFExpirySeconds);
        break;
      }
      case Member::MemberType::kICloudKeychain:
        member->set_member_type(trusted_vault_pb::SecurityDomainMember::
                                    MEMBER_TYPE_ICLOUD_KEYCHAIN);
        break;
      case Member::MemberType::kInvalidICloudKeychain:
        member->set_public_key("invalid-public-key");
        member->set_member_type(trusted_vault_pb::SecurityDomainMember::
                                    MEMBER_TYPE_ICLOUD_KEYCHAIN);
        break;
      case Member::MemberType::kGooglePasswordManagerPIN: {
        member->set_member_type(trusted_vault_pb::SecurityDomainMember::
                                    MEMBER_TYPE_GOOGLE_PASSWORD_MANAGER_PIN);
        member->mutable_member_metadata()->set_usable_for_retrieval(true);
        auto* gpm_metadata =
            member->mutable_member_metadata()
                ->mutable_google_password_manager_pin_metadata();
        gpm_metadata->mutable_expiration_time()->set_seconds(
            kTestGPMExpirySeconds);
        gpm_metadata->set_encrypted_pin_hash(kTestSerializedWrappedPIN);
        break;
      }
      case Member::MemberType::kUnusableGooglePasswordManagerPIN:
        member->set_member_type(trusted_vault_pb::SecurityDomainMember::
                                    MEMBER_TYPE_GOOGLE_PASSWORD_MANAGER_PIN);
        member->mutable_member_metadata()->set_usable_for_retrieval(false);
        break;
    }
  }
  if (next_page_token) {
    response.set_next_page_token(*next_page_token);
  }
  return response;
}

const trusted_vault_pb::RotatedSharedMemberKey* FindRotatedSharedMemberKey(
    const trusted_vault_pb::RotateSharedKeyRequest& request,
    const SecureBoxPublicKey& public_key) {
  std::string encoded_public_key = base::Base64UrlEncode(
      public_key.ExportToBytes(), base::Base64UrlEncodePolicy::OMIT_PADDING);
  const std::string member_name =
      kSecurityDomainMemberNamePrefix + encoded_public_key;
  auto it = std::ranges::find_if(
      request.rotated_shared_member_keys(),
      [&member_name](const auto& rotated_key) {
        return rotated_key.security_domain_member() == member_name;
      });
  return it != request.rotated_shared_member_keys().end() ? &*it : nullptr;
}

const trusted_vault_pb::RotatedSharedMemberKey* FindRotatedSharedMemberKey(
    const trusted_vault_pb::RotateSharedKeyRequest& request,
    const SecureBoxKeyPair& key_pair) {
  return FindRotatedSharedMemberKey(request, key_pair.public_key());
}

struct PendingJoinCall {
  trusted_vault_pb::JoinSecurityDomainsRequest request;
  TrustedVaultRequest::RecordFetchStatusCallback record_fetch_status_callback;
  SecurityDomainServiceClient::JoinSecurityDomainsCallback callback;
};

struct PendingGetSecurityDomainCall {
  TrustedVaultRequest::RecordFetchStatusCallback record_fetch_status_callback;
  SecurityDomainServiceClient::GetSecurityDomainCallback callback;
};

struct PendingListMembersCall {
  TrustedVaultRequest::RecordFetchStatusCallback record_fetch_status_callback;
  SecurityDomainServiceClient::ListSecurityDomainMembersPageCallback
      page_callback;
  SecurityDomainServiceClient::ListSecurityDomainMembersCallback
      completion_callback;
};

struct PendingRotateSharedKeyCall {
  trusted_vault_pb::RotateSharedKeyRequest request;
  TrustedVaultRequest::RecordFetchStatusCallback record_fetch_status_callback;
  SecurityDomainServiceClient::RotateSharedKeyCallback callback;
};

struct PendingListProductKeysCall {
  TrustedVaultRequest::RecordFetchStatusCallback record_fetch_status_callback;
  SecurityDomainServiceClient::ListProductKeysCallback callback;
};

struct PendingStoreProductKeyCall {
  trusted_vault_pb::StoreProductKeyRequest request;
  TrustedVaultRequest::RecordFetchStatusCallback record_fetch_status_callback;
  SecurityDomainServiceClient::StoreProductKeyCallback callback;
};

using DownloadProductKeysFuture =
    base::test::TestFuture<TrustedVaultDownloadProductKeysStatus,
                           std::vector<ProductKeyAndVersion>>;
using UploadProductKeyFuture =
    base::test::TestFuture<TrustedVaultUploadProductKeyStatus,
                           std::optional<ProductKeyAndVersion>>;

void AddWrappedProductKey(
    trusted_vault_pb::WrappedProductKeysByProductName* by_product,
    base::span<const uint8_t> wrapped_material,
    int shared_key_epoch,
    int product_key_epoch) {
  trusted_vault_pb::WrappedProductKey* entry =
      by_product->add_wrapped_product_keys();
  AssignBytesToProtoString(wrapped_material,
                           entry->mutable_wrapped_product_key_material());
  entry->set_shared_key_epoch(shared_key_epoch);
  entry->set_product_key_epoch(product_key_epoch);
}

class TrustedVaultConnectionImplTest
    : public testing::TestWithParam<SecurityDomainId> {
 public:
  TrustedVaultConnectionImplTest() {
    auto mock_client =
        std::make_unique<testing::NiceMock<MockSecurityDomainServiceClient>>();
    mock_security_domain_service_client_ = mock_client.get();
    connection_ =
        std::make_unique<TrustedVaultConnectionImpl>(std::move(mock_client));
  }
  ~TrustedVaultConnectionImplTest() override = default;

  SecurityDomainId security_domain() { return GetParam(); }

  std::string security_domain_name_uma() {
    return GetSecurityDomainNameForUma(security_domain());
  }

  TrustedVaultConnectionImpl* connection() { return connection_.get(); }

  MockSecurityDomainServiceClient& mock_security_domain_service_client() {
    return *mock_security_domain_service_client_;
  }

  void ExpectJoinSecurityDomains(
      PendingJoinCall* pending_call,
      base::TimeDelta expected_max_retry_duration =
          TrustedVaultConnectionImpl::kMaxJoinSecurityDomainRetryDuration) {
    EXPECT_CALL(*mock_security_domain_service_client_,
                JoinSecurityDomains(Eq(CoreAccountId()), Eq(security_domain()),
                                    _, Eq(expected_max_retry_duration), _, _))
        .WillOnce(
            [pending_call](
                const CoreAccountId&, SecurityDomainId,
                const trusted_vault_pb::JoinSecurityDomainsRequest& req_proto,
                base::TimeDelta,
                TrustedVaultRequest::RecordFetchStatusCallback
                    fetch_status_callback,
                SecurityDomainServiceClient::JoinSecurityDomainsCallback
                    callback) {
              pending_call->request = req_proto;
              pending_call->record_fetch_status_callback =
                  std::move(fetch_status_callback);
              pending_call->callback = std::move(callback);
              return std::make_unique<TrustedVaultConnection::Request>();
            });
  }

  void ExpectGetSecurityDomain(PendingGetSecurityDomainCall* pending_call) {
    EXPECT_CALL(
        *mock_security_domain_service_client_,
        GetSecurityDomain(Eq(CoreAccountId()), Eq(security_domain()), _, _))
        .WillOnce([pending_call](
                      const CoreAccountId&, SecurityDomainId,
                      TrustedVaultRequest::RecordFetchStatusCallback
                          fetch_status_callback,
                      SecurityDomainServiceClient::GetSecurityDomainCallback
                          callback) {
          pending_call->record_fetch_status_callback =
              std::move(fetch_status_callback);
          pending_call->callback = std::move(callback);
          return std::make_unique<TrustedVaultConnection::Request>();
        });
  }

  void ExpectListSecurityDomainMembers(
      PendingListMembersCall* pending_call,
      const std::set<trusted_vault_pb::SecurityDomainMember_MemberType>&
          expected_filter = {},
      bool expected_force_strong_read = false,
      base::TimeDelta expected_max_retry_duration = base::Seconds(0)) {
    EXPECT_CALL(*mock_security_domain_service_client_,
                ListSecurityDomainMembers(
                    Eq(CoreAccountId()), Eq(security_domain()),
                    Eq(expected_filter), Eq(expected_force_strong_read),
                    Eq(expected_max_retry_duration), _, _, _))
        .WillOnce(
            [pending_call](
                const CoreAccountId&, SecurityDomainId,
                std::set<trusted_vault_pb::SecurityDomainMember_MemberType>,
                bool, base::TimeDelta,
                TrustedVaultRequest::RecordFetchStatusCallback
                    fetch_status_callback,
                SecurityDomainServiceClient::
                    ListSecurityDomainMembersPageCallback page_callback,
                SecurityDomainServiceClient::ListSecurityDomainMembersCallback
                    completion_callback) {
              pending_call->record_fetch_status_callback =
                  std::move(fetch_status_callback);
              pending_call->page_callback = std::move(page_callback);
              pending_call->completion_callback =
                  std::move(completion_callback);
              return std::make_unique<TrustedVaultConnection::Request>();
            });
  }

  void ExpectListMembersForKeyRotation(PendingListMembersCall* pending_call) {
    ExpectListSecurityDomainMembers(
        pending_call, /*expected_filter=*/{},
        /*expected_force_strong_read=*/true,
        TrustedVaultConnectionImpl::kMaxKeyRotationRetryDuration);
  }

  void ExpectRotateSharedKey(PendingRotateSharedKeyCall* pending_call) {
    EXPECT_CALL(
        *mock_security_domain_service_client_,
        RotateSharedKey(
            Eq(CoreAccountId()), Eq(security_domain()), _,
            Eq(TrustedVaultConnectionImpl::kMaxKeyRotationRetryDuration), _, _))
        .WillOnce(
            [pending_call](
                const CoreAccountId&, SecurityDomainId,
                const trusted_vault_pb::RotateSharedKeyRequest& req,
                base::TimeDelta,
                TrustedVaultRequest::RecordFetchStatusCallback
                    fetch_status_callback,
                SecurityDomainServiceClient::RotateSharedKeyCallback callback) {
              pending_call->request = req;
              pending_call->record_fetch_status_callback =
                  std::move(fetch_status_callback);
              pending_call->callback = std::move(callback);
              return std::make_unique<TrustedVaultConnection::Request>();
            });
  }

  void ExpectListProductKeys(PendingListProductKeysCall* pending_call,
                             std::string_view expected_product_name) {
    EXPECT_CALL(*mock_security_domain_service_client_,
                ListProductKeys(
                    Eq(CoreAccountId()),
                    Eq(std::optional<std::string_view>(expected_product_name)),
                    Eq(base::Seconds(0)), _, _))
        .WillOnce(
            [pending_call](
                const CoreAccountId&, std::optional<std::string_view>,
                base::TimeDelta,
                TrustedVaultRequest::RecordFetchStatusCallback
                    fetch_status_callback,
                SecurityDomainServiceClient::ListProductKeysCallback callback) {
              pending_call->record_fetch_status_callback =
                  std::move(fetch_status_callback);
              pending_call->callback = std::move(callback);
              return std::make_unique<TrustedVaultConnection::Request>();
            });
  }

  void ExpectStoreProductKey(PendingStoreProductKeyCall* pending_call) {
    EXPECT_CALL(*mock_security_domain_service_client_,
                StoreProductKey(Eq(CoreAccountId()), _, _, _))
        .WillOnce(
            [pending_call](
                const CoreAccountId&,
                const trusted_vault_pb::StoreProductKeyRequest& req,
                TrustedVaultRequest::RecordFetchStatusCallback
                    fetch_status_callback,
                SecurityDomainServiceClient::StoreProductKeyCallback callback) {
              pending_call->request = req;
              pending_call->record_fetch_status_callback =
                  std::move(fetch_status_callback);
              pending_call->callback = std::move(callback);
              return std::make_unique<TrustedVaultConnection::Request>();
            });
  }

  const std::vector<std::vector<uint8_t>> kTrustedVaultKeys = {{1, 2},
                                                               {1, 2, 3, 4}};

 private:
  base::test::SingleThreadTaskEnvironment task_environment_;
  std::unique_ptr<TrustedVaultConnectionImpl> connection_;
  raw_ptr<testing::NiceMock<MockSecurityDomainServiceClient>>
      mock_security_domain_service_client_ = nullptr;
};

INSTANTIATE_TEST_SUITE_P(ForSecurityDomain,
                         TrustedVaultConnectionImplTest,
                         testing::ValuesIn(kAllSecurityDomainIdValues.begin(),
                                           kAllSecurityDomainIdValues.end()));

TEST_P(TrustedVaultConnectionImplTest,
       ShouldSendJoinSecurityDomainsRequestWithoutKeys) {
  std::unique_ptr<SecureBoxKeyPair> key_pair = MakeTestKeyPair();
  ASSERT_THAT(key_pair, NotNull());

  PendingJoinCall join_call;
  ExpectJoinSecurityDomains(&join_call);

  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->RegisterLocalDeviceWithoutKeys(
          /*account_info=*/CoreAccountInfo(), security_domain(),
          key_pair->public_key(),
          TrustedVaultConnection::RegisterAuthenticationFactorCallback());
  ASSERT_THAT(request, NotNull());

  EXPECT_THAT(join_call.request.security_domain().name(),
              Eq(GetSecurityDomainPath(security_domain())));

  std::string public_key_string;
  AssignBytesToProtoString(key_pair->public_key().ExportToBytes(),
                           &public_key_string);
  std::string encoded_public_key = base::Base64UrlEncode(
      public_key_string, base::Base64UrlEncodePolicy::OMIT_PADDING);

  const trusted_vault_pb::SecurityDomainMember& member =
      join_call.request.security_domain_member();
  EXPECT_THAT(member.name(),
              Eq(kSecurityDomainMemberNamePrefix + encoded_public_key));
  EXPECT_THAT(member.public_key(), Eq(public_key_string));
  EXPECT_THAT(
      member.member_type(),
      Eq(trusted_vault_pb::SecurityDomainMember::MEMBER_TYPE_PHYSICAL_DEVICE));

  // Constant key with |epoch| set to kUnknownConstantKeyVersion must be sent.
  ASSERT_THAT(join_call.request.shared_member_key(), SizeIs(1));
  const trusted_vault_pb::SharedMemberKey& shared_key =
      join_call.request.shared_member_key(0);
  EXPECT_THAT(shared_key.epoch(), Eq(0));

  EXPECT_THAT(DecryptTrustedVaultWrappedKey(
                  key_pair->private_key(),
                  /*wrapped_key=*/ProtoStringToBytes(shared_key.wrapped_key())),
              Eq(GetConstantTrustedVaultKey()));
  EXPECT_TRUE(VerifyMemberProof(key_pair->public_key(),
                                GetConstantTrustedVaultKey(),
                                ProtoStringToBytes(shared_key.member_proof())));
}

TEST_P(TrustedVaultConnectionImplTest,
       ShouldSendJoinSecurityDomainsRequestWithKeys) {
  const int kLastKeyVersion = 1234;
  std::unique_ptr<SecureBoxKeyPair> key_pair = MakeTestKeyPair();
  ASSERT_THAT(key_pair, NotNull());

  PendingJoinCall join_call;
  ExpectJoinSecurityDomains(&join_call);

  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->RegisterAuthenticationFactor(
          /*account_info=*/CoreAccountInfo(), security_domain(),
          GetTrustedVaultKeysWithVersions(kTrustedVaultKeys, kLastKeyVersion),
          key_pair->public_key(), LocalPhysicalDevice(),
          TrustedVaultConnection::RegisterAuthenticationFactorCallback());
  EXPECT_THAT(request, NotNull());

  EXPECT_THAT(join_call.request.security_domain().name(),
              Eq(GetSecurityDomainPath(security_domain())));

  std::string public_key_string;
  AssignBytesToProtoString(key_pair->public_key().ExportToBytes(),
                           &public_key_string);
  std::string encoded_public_key = base::Base64UrlEncode(
      public_key_string, base::Base64UrlEncodePolicy::OMIT_PADDING);

  const trusted_vault_pb::SecurityDomainMember& member =
      join_call.request.security_domain_member();
  EXPECT_THAT(member.name(),
              Eq(kSecurityDomainMemberNamePrefix + encoded_public_key));
  EXPECT_THAT(member.public_key(), Eq(public_key_string));
  EXPECT_THAT(
      member.member_type(),
      Eq(trusted_vault_pb::SecurityDomainMember::MEMBER_TYPE_PHYSICAL_DEVICE));

  ASSERT_THAT(join_call.request.shared_member_key(),
              SizeIs(kTrustedVaultKeys.size()));
  const trusted_vault_pb::SharedMemberKey& shared_key_1 =
      join_call.request.shared_member_key(0);
  EXPECT_THAT(shared_key_1.epoch(), Eq(kLastKeyVersion - 1));
  EXPECT_THAT(DecryptTrustedVaultWrappedKey(key_pair->private_key(),
                                            /*wrapped_key=*/ProtoStringToBytes(
                                                shared_key_1.wrapped_key())),
              Eq(kTrustedVaultKeys[0]));
  EXPECT_TRUE(
      VerifyMemberProof(key_pair->public_key(), kTrustedVaultKeys[0],
                        ProtoStringToBytes(shared_key_1.member_proof())));

  const trusted_vault_pb::SharedMemberKey& shared_key_2 =
      join_call.request.shared_member_key(1);
  EXPECT_THAT(shared_key_2.epoch(), Eq(kLastKeyVersion));
  EXPECT_THAT(DecryptTrustedVaultWrappedKey(key_pair->private_key(),
                                            /*wrapped_key=*/ProtoStringToBytes(
                                                shared_key_2.wrapped_key())),
              Eq(kTrustedVaultKeys[1]));
  EXPECT_TRUE(
      VerifyMemberProof(key_pair->public_key(), kTrustedVaultKeys[1],
                        ProtoStringToBytes(shared_key_2.member_proof())));
}

TEST_P(TrustedVaultConnectionImplTest,
       ShouldSendJoinSecurityDomainsRequestWithPrecomputedKeys) {
  constexpr int kVersion = 123;
  const std::vector<uint8_t> kWrappedKey{1, 2, 3};
  const std::vector<uint8_t> kProof{4, 5, 6};
  std::unique_ptr<SecureBoxKeyPair> key_pair = MakeTestKeyPair();

  PendingJoinCall join_call;
  ExpectJoinSecurityDomains(&join_call);

  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->RegisterAuthenticationFactor(
          /*account_info=*/CoreAccountInfo(), security_domain(),
          MemberKeys(kVersion, kWrappedKey, kProof), key_pair->public_key(),
          LocalPhysicalDevice(),
          TrustedVaultConnection::RegisterAuthenticationFactorCallback());
  EXPECT_THAT(request, NotNull());

  ASSERT_THAT(join_call.request.shared_member_key(), SizeIs(1));
  const trusted_vault_pb::SharedMemberKey& shared_key_1 =
      join_call.request.shared_member_key(0);
  EXPECT_THAT(shared_key_1.epoch(), Eq(kVersion));
  EXPECT_THAT(shared_key_1.wrapped_key(),
              Eq(std::string(kWrappedKey.begin(), kWrappedKey.end())));
  EXPECT_THAT(shared_key_1.member_proof(),
              Eq(std::string(kProof.begin(), kProof.end())));
}

TEST_P(TrustedVaultConnectionImplTest,
       ShouldSendJoinSecurityDomainsRequestTypeHint) {
  const int kTypeHint = 19;
  std::unique_ptr<SecureBoxKeyPair> key_pair = MakeTestKeyPair();
  ASSERT_THAT(key_pair, NotNull());

  PendingJoinCall join_call;
  ExpectJoinSecurityDomains(&join_call);

  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->RegisterAuthenticationFactor(
          /*account_info=*/CoreAccountInfo(), security_domain(),
          GetTrustedVaultKeysWithVersions(kTrustedVaultKeys,
                                          /*last_key_version=*/1234),
          key_pair->public_key(),
          UnspecifiedAuthenticationFactorType(kTypeHint),
          TrustedVaultConnection::RegisterAuthenticationFactorCallback());
  ASSERT_THAT(request, NotNull());

  EXPECT_THAT(join_call.request.member_type_hint(), Eq(kTypeHint));
  EXPECT_THAT(
      join_call.request.security_domain_member().member_type(),
      Eq(trusted_vault_pb::SecurityDomainMember::MEMBER_TYPE_UNSPECIFIED));
}

TEST_P(TrustedVaultConnectionImplTest,
       ShouldSendJoinSecurityDomainsRequestGpmPinMetadata) {
  const std::string old_public_key = "old_public_key";
  const std::string metadata = "metadata";
  std::unique_ptr<SecureBoxKeyPair> key_pair = MakeTestKeyPair();
  ASSERT_THAT(key_pair, NotNull());

  PendingJoinCall join_call;
  ExpectJoinSecurityDomains(&join_call);

  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->RegisterAuthenticationFactor(
          /*account_info=*/CoreAccountInfo(), security_domain(),
          GetTrustedVaultKeysWithVersions(kTrustedVaultKeys,
                                          /*last_key_version=*/1234),
          key_pair->public_key(),
          GpmPinMetadata(old_public_key,
                         UsableRecoveryPinMetadata(metadata,
                                                   /*expiry=*/base::Time())),
          TrustedVaultConnection::RegisterAuthenticationFactorCallback());
  ASSERT_THAT(request, NotNull());

  EXPECT_THAT(join_call.request.current_public_key_to_replace(),
              Eq(old_public_key));
  EXPECT_THAT(join_call.request.security_domain_member().member_type(),
              Eq(trusted_vault_pb::SecurityDomainMember::
                     MEMBER_TYPE_GOOGLE_PASSWORD_MANAGER_PIN));
  EXPECT_THAT(join_call.request.security_domain_member()
                  .member_metadata()
                  .google_password_manager_pin_metadata()
                  .encrypted_pin_hash(),
              Eq(metadata));
}

TEST_P(TrustedVaultConnectionImplTest,
       ShouldSendJoinSecurityDomainsRequestForLskf) {
  std::unique_ptr<SecureBoxKeyPair> key_pair = MakeTestKeyPair();
  ASSERT_THAT(key_pair, NotNull());

  PendingJoinCall join_call;
  ExpectJoinSecurityDomains(&join_call);

  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->RegisterAuthenticationFactor(
          /*account_info=*/CoreAccountInfo(), security_domain(),
          GetTrustedVaultKeysWithVersions(kTrustedVaultKeys,
                                          /*last_key_version=*/1234),
          key_pair->public_key(), LockScreenKnowledgeFactor(),
          TrustedVaultConnection::RegisterAuthenticationFactorCallback());
  ASSERT_THAT(request, NotNull());

  EXPECT_THAT(join_call.request.security_domain_member().member_type(),
              Eq(trusted_vault_pb::SecurityDomainMember::
                     MEMBER_TYPE_LOCKSCREEN_KNOWLEDGE_FACTOR));
}

TEST_P(TrustedVaultConnectionImplTest,
       ShouldSendJoinSecurityDomainsRequestForGaiaPassword) {
  std::unique_ptr<SecureBoxKeyPair> key_pair = MakeTestKeyPair();
  ASSERT_THAT(key_pair, NotNull());

  PendingJoinCall join_call;
  ExpectJoinSecurityDomains(&join_call);

  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->RegisterAuthenticationFactor(
          /*account_info=*/CoreAccountInfo(), security_domain(),
          GetTrustedVaultKeysWithVersions(kTrustedVaultKeys,
                                          /*last_key_version=*/1234),
          key_pair->public_key(), GaiaPassword(),
          TrustedVaultConnection::RegisterAuthenticationFactorCallback());
  ASSERT_THAT(request, NotNull());

  EXPECT_THAT(
      join_call.request.security_domain_member().member_type(),
      Eq(trusted_vault_pb::SecurityDomainMember::MEMBER_TYPE_GAIA_PASSWORD));
}

TEST_P(TrustedVaultConnectionImplTest,
       ShouldHandleSuccessfulJoinSecurityDomainsRequest) {
  std::unique_ptr<SecureBoxKeyPair> key_pair = MakeTestKeyPair();
  ASSERT_THAT(key_pair, NotNull());

  base::HistogramTester histogram_tester;
  PendingJoinCall join_call;
  ExpectJoinSecurityDomains(&join_call);

  base::MockCallback<
      TrustedVaultConnection::RegisterAuthenticationFactorCallback>
      callback;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->RegisterAuthenticationFactor(
          /*account_info=*/CoreAccountInfo(), security_domain(),
          GetTrustedVaultKeysWithVersions(kTrustedVaultKeys,
                                          /*last_key_version=*/2),
          key_pair->public_key(), LocalPhysicalDevice(), callback.Get());
  ASSERT_THAT(request, NotNull());

  join_call.record_fetch_status_callback.Run(net::HTTP_OK, net::OK);
  EXPECT_CALL(callback, Run(Eq(TrustedVaultRegistrationStatus::kSuccess),
                            /*key_version=*/Eq(2)));
  std::move(join_call.callback)
      .Run(SecurityDomainServiceClient::JoinSecurityDomainsResult{
          MakeJoinSecurityDomainsResponse(security_domain(),
                                          /*current_epoch=*/2),
          /*already_exists=*/false});

  histogram_tester.ExpectUniqueSample(
      "TrustedVault.SecurityDomainServiceURLFetchResponse",
      /*sample=*/net::HTTP_OK,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.SecurityDomainServiceURLFetchResponse.RegisterDevice",
      /*sample=*/net::HTTP_OK,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat(
          {"TrustedVault.SecurityDomainServiceURLFetchResponse.RegisterDevice.",
           security_domain_name_uma()}),
      /*sample=*/net::HTTP_OK,
      /*expected_bucket_count=*/1);
}

TEST_P(TrustedVaultConnectionImplTest,
       ShouldPopulateConstantKeyAndVersionWhenJoinSecurityDomain) {
  std::unique_ptr<SecureBoxKeyPair> key_pair = MakeTestKeyPair();
  ASSERT_THAT(key_pair, NotNull());

  PendingJoinCall join_call;
  ExpectJoinSecurityDomains(&join_call);

  base::MockCallback<
      TrustedVaultConnection::RegisterAuthenticationFactorCallback>
      callback;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->RegisterLocalDeviceWithoutKeys(
          /*account_info=*/CoreAccountInfo(), security_domain(),
          key_pair->public_key(), callback.Get());
  ASSERT_THAT(request, NotNull());

  const int kServerConstantKeyVersion = 100;
  EXPECT_CALL(callback, Run(Eq(TrustedVaultRegistrationStatus::kSuccess),
                            Eq(kServerConstantKeyVersion)));
  std::move(join_call.callback)
      .Run(SecurityDomainServiceClient::JoinSecurityDomainsResult{
          MakeJoinSecurityDomainsResponse(
              security_domain(),
              /*current_epoch=*/kServerConstantKeyVersion),
          /*already_exists=*/false});
}

TEST_P(TrustedVaultConnectionImplTest,
       ShouldHandleJoinSecurityDomainsResponseWithConflictError) {
  std::unique_ptr<SecureBoxKeyPair> key_pair = MakeTestKeyPair();
  ASSERT_THAT(key_pair, NotNull());

  PendingJoinCall join_call;
  ExpectJoinSecurityDomains(&join_call);

  base::MockCallback<
      TrustedVaultConnection::RegisterAuthenticationFactorCallback>
      callback;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->RegisterLocalDeviceWithoutKeys(
          /*account_info=*/CoreAccountInfo(), security_domain(),
          key_pair->public_key(), callback.Get());
  ASSERT_THAT(request, NotNull());

  const int kServerConstantKeyVersion = 100;
  EXPECT_CALL(callback,
              Run(Eq(TrustedVaultRegistrationStatus::kAlreadyRegistered),
                  Eq(kServerConstantKeyVersion)));
  std::move(join_call.callback)
      .Run(SecurityDomainServiceClient::JoinSecurityDomainsResult{
          MakeJoinSecurityDomainsResponse(
              security_domain(),
              /*current_epoch=*/kServerConstantKeyVersion),
          /*already_exists=*/true});
}

TEST_P(TrustedVaultConnectionImplTest,
       ShouldHandleJoinSecurityDomainsRequestWithEmptyResponse) {
  std::unique_ptr<SecureBoxKeyPair> key_pair = MakeTestKeyPair();
  ASSERT_THAT(key_pair, NotNull());

  PendingJoinCall join_call;
  ExpectJoinSecurityDomains(&join_call);

  base::MockCallback<
      TrustedVaultConnection::RegisterAuthenticationFactorCallback>
      callback;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->RegisterAuthenticationFactor(
          /*account_info=*/CoreAccountInfo(), security_domain(),
          GetTrustedVaultKeysWithVersions(kTrustedVaultKeys,
                                          /*last_key_version=*/2),
          key_pair->public_key(), LocalPhysicalDevice(), callback.Get());
  ASSERT_THAT(request, NotNull());

  EXPECT_CALL(callback,
              Run(Eq(TrustedVaultRegistrationStatus::kOtherError), Eq(0)));
  std::move(join_call.callback)
      .Run(SecurityDomainServiceClient::JoinSecurityDomainsResult{
          trusted_vault_pb::JoinSecurityDomainsResponse(),
          /*already_exists=*/false});
}

TEST_P(TrustedVaultConnectionImplTest,
       ShouldHandleJoinSecurityDomainsRequestErrors) {
  std::unique_ptr<SecureBoxKeyPair> key_pair = MakeTestKeyPair();
  ASSERT_THAT(key_pair, NotNull());

  struct ErrorCase {
    TrustedVaultRequest::HttpStatus http_status;
    TrustedVaultRegistrationStatus expected_status;
  };
  constexpr ErrorCase kErrorCases[] = {
      {TrustedVaultRequest::HttpStatus::kOtherError,
       TrustedVaultRegistrationStatus::kOtherError},
      {TrustedVaultRequest::HttpStatus::kConflict,
       TrustedVaultRegistrationStatus::kOtherError},
      {TrustedVaultRequest::HttpStatus::kNetworkError,
       TrustedVaultRegistrationStatus::kNetworkError},
      {TrustedVaultRequest::HttpStatus::kNotFound,
       TrustedVaultRegistrationStatus::kLocalDataObsolete},
      {TrustedVaultRequest::HttpStatus::kBadRequest,
       TrustedVaultRegistrationStatus::kLocalDataObsolete},
      {TrustedVaultRequest::HttpStatus::kPersistentAccessTokenFetchError,
       TrustedVaultRegistrationStatus::kPersistentAccessTokenFetchError},
      {TrustedVaultRequest::HttpStatus::kTransientAccessTokenFetchError,
       TrustedVaultRegistrationStatus::kTransientAccessTokenFetchError},
      {TrustedVaultRequest::HttpStatus::
           kPrimaryAccountChangeAccessTokenFetchError,
       TrustedVaultRegistrationStatus::
           kPrimaryAccountChangeAccessTokenFetchError},
  };

  for (const ErrorCase& error_case : kErrorCases) {
    SCOPED_TRACE(testing::Message()
                 << "http_status=" << static_cast<int>(error_case.http_status));
    PendingJoinCall join_call;
    ExpectJoinSecurityDomains(&join_call);

    base::MockCallback<
        TrustedVaultConnection::RegisterAuthenticationFactorCallback>
        callback;
    std::unique_ptr<TrustedVaultConnection::Request> request =
        connection()->RegisterAuthenticationFactor(
            /*account_info=*/CoreAccountInfo(), security_domain(),
            GetTrustedVaultKeysWithVersions(kTrustedVaultKeys,
                                            /*last_key_version=*/2),
            key_pair->public_key(), LocalPhysicalDevice(), callback.Get());
    ASSERT_THAT(request, NotNull());

    EXPECT_CALL(callback, Run(Eq(error_case.expected_status), Eq(0)));
    std::move(join_call.callback).Run(base::unexpected(error_case.http_status));
  }
}

TEST_P(TrustedVaultConnectionImplTest, ShouldReregisterLocalDevice) {
  const std::vector<TrustedVaultKeyAndVersion> kKeysAndVersions = {
      TrustedVaultKeyAndVersion(/*key=*/{1, 2}, /*version=*/100),
      TrustedVaultKeyAndVersion(/*key=*/{1, 2, 3, 4}, /*version=*/101),
  };
  std::unique_ptr<SecureBoxKeyPair> key_pair = MakeTestKeyPair();
  ASSERT_THAT(key_pair, NotNull());

  base::HistogramTester histogram_tester;
  PendingJoinCall join_call;
  // `ReregisterLocalDevice()` must not retry on transient errors.
  ExpectJoinSecurityDomains(&join_call,
                            /*expected_max_retry_duration=*/base::Seconds(0));

  base::MockCallback<
      TrustedVaultConnection::RegisterAuthenticationFactorCallback>
      callback;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->ReregisterLocalDevice(
          /*account_info=*/CoreAccountInfo(), security_domain(),
          kKeysAndVersions, key_pair->public_key(), callback.Get());
  ASSERT_THAT(request, NotNull());

  EXPECT_THAT(join_call.request.security_domain().name(),
              Eq(GetSecurityDomainPath(security_domain())));
  EXPECT_THAT(
      join_call.request.security_domain_member().member_type(),
      Eq(trusted_vault_pb::SecurityDomainMember::MEMBER_TYPE_PHYSICAL_DEVICE));
  ASSERT_THAT(join_call.request.shared_member_key(), SizeIs(2));
  EXPECT_EQ(join_call.request.shared_member_key(0).epoch(), 100);
  EXPECT_THAT(DecryptTrustedVaultWrappedKey(
                  key_pair->private_key(),
                  ProtoStringToBytes(
                      join_call.request.shared_member_key(0).wrapped_key())),
              Eq(kKeysAndVersions[0].key));
  EXPECT_TRUE(VerifyMemberProof(
      key_pair->public_key(), kKeysAndVersions[0].key,
      ProtoStringToBytes(
          join_call.request.shared_member_key(0).member_proof())));
  EXPECT_EQ(join_call.request.shared_member_key(1).epoch(), 101);
  EXPECT_THAT(DecryptTrustedVaultWrappedKey(
                  key_pair->private_key(),
                  ProtoStringToBytes(
                      join_call.request.shared_member_key(1).wrapped_key())),
              Eq(kKeysAndVersions[1].key));
  EXPECT_TRUE(VerifyMemberProof(
      key_pair->public_key(), kKeysAndVersions[1].key,
      ProtoStringToBytes(
          join_call.request.shared_member_key(1).member_proof())));

  join_call.record_fetch_status_callback.Run(net::HTTP_OK, net::OK);
  EXPECT_CALL(callback, Run(Eq(TrustedVaultRegistrationStatus::kSuccess),
                            /*key_version=*/Eq(101)));
  std::move(join_call.callback)
      .Run(SecurityDomainServiceClient::JoinSecurityDomainsResult{
          MakeJoinSecurityDomainsResponse(security_domain(),
                                          /*current_epoch=*/101),
          /*already_exists=*/false});

  histogram_tester.ExpectUniqueSample(
      "TrustedVault.SecurityDomainServiceURLFetchResponse",
      /*sample=*/net::HTTP_OK,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.SecurityDomainServiceURLFetchResponse.ReregisterDevice",
      /*sample=*/net::HTTP_OK,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({"TrustedVault.SecurityDomainServiceURLFetchResponse."
                    "ReregisterDevice.",
                    security_domain_name_uma()}),
      /*sample=*/net::HTTP_OK,
      /*expected_bucket_count=*/1);
}

TEST(TrustedVaultConnectionImplDeathTest,
     ReregisterLocalDeviceRejectsInvalidKeys) {
  TrustedVaultConnectionImpl connection(
      std::make_unique<testing::NiceMock<MockSecurityDomainServiceClient>>());
  std::unique_ptr<SecureBoxKeyPair> key_pair = MakeTestKeyPair();
  ASSERT_THAT(key_pair, NotNull());

  EXPECT_CHECK_DEATH(static_cast<void>(connection.ReregisterLocalDevice(
      /*account_info=*/CoreAccountInfo(), SecurityDomainId::kChromeSync,
      /*trusted_vault_keys=*/{}, key_pair->public_key(), base::DoNothing())));
  EXPECT_CHECK_DEATH(static_cast<void>(connection.ReregisterLocalDevice(
      /*account_info=*/CoreAccountInfo(), SecurityDomainId::kChromeSync,
      {TrustedVaultKeyAndVersion(/*key=*/{1, 2, 3}, /*version=*/0)},
      key_pair->public_key(), base::DoNothing())));
  EXPECT_CHECK_DEATH(static_cast<void>(connection.ReregisterLocalDevice(
      /*account_info=*/CoreAccountInfo(), SecurityDomainId::kChromeSync,
      {TrustedVaultKeyAndVersion(/*key=*/{1, 2, 3}, /*version=*/0),
       TrustedVaultKeyAndVersion(/*key=*/{4, 5, 6}, /*version=*/1)},
      key_pair->public_key(), base::DoNothing())));
  EXPECT_CHECK_DEATH(static_cast<void>(connection.ReregisterLocalDevice(
      /*account_info=*/CoreAccountInfo(), SecurityDomainId::kChromeSync,
      {TrustedVaultKeyAndVersion(/*key=*/{1, 2, 3}, /*version=*/-1)},
      key_pair->public_key(), base::DoNothing())));
  EXPECT_CHECK_DEATH(static_cast<void>(connection.ReregisterLocalDevice(
      /*account_info=*/CoreAccountInfo(), SecurityDomainId::kChromeSync,
      {TrustedVaultKeyAndVersion(/*key=*/{4, 5, 6}, /*version=*/2),
       TrustedVaultKeyAndVersion(/*key=*/{1, 2, 3}, /*version=*/1)},
      key_pair->public_key(), base::DoNothing())));
  EXPECT_CHECK_DEATH(static_cast<void>(connection.ReregisterLocalDevice(
      /*account_info=*/CoreAccountInfo(), SecurityDomainId::kChromeSync,
      {TrustedVaultKeyAndVersion(/*key=*/{1, 2, 3}, /*version=*/1),
       TrustedVaultKeyAndVersion(/*key=*/{4, 5, 6}, /*version=*/1)},
      key_pair->public_key(), base::DoNothing())));
}

TEST_P(TrustedVaultConnectionImplTest,
       ShouldRejectRegisterAuthenticationFactorWithUnknownKeyVersion) {
  base::test::ScopedFeatureList scoped_feature_list(
      kTrustedVaultClearLocalStateOnReset);
  std::unique_ptr<SecureBoxKeyPair> key_pair = MakeTestKeyPair();
  ASSERT_THAT(key_pair, NotNull());

  EXPECT_CALL(mock_security_domain_service_client(), JoinSecurityDomains)
      .Times(0);

  const std::vector<TrustedVaultKeyAndVersion> single_epoch_zero_key = {
      TrustedVaultKeyAndVersion(kTrustedVaultKeys[0], /*version=*/0)};

  base::MockCallback<
      TrustedVaultConnection::RegisterAuthenticationFactorCallback>
      callback;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->RegisterAuthenticationFactor(
          /*account_info=*/CoreAccountInfo(), security_domain(),
          single_epoch_zero_key, key_pair->public_key(), LocalPhysicalDevice(),
          callback.Get());
  ASSERT_THAT(request, NotNull());

  // Callback is invoked asynchronously; no RPC is sent. Resetting `request`
  // from inside the callback must be safe.
  base::RunLoop callback_run_loop;
  EXPECT_CALL(
      callback,
      Run(Eq(TrustedVaultRegistrationStatus::kSecurityDomainCreationNotAllowed),
          Eq(0)))
      .WillOnce([&request, &callback_run_loop]() {
        request.reset();
        callback_run_loop.Quit();
      });
  callback_run_loop.Run();

  // Destroying the returned request before the posted task runs cancels the
  // callback.
  base::MockCallback<
      TrustedVaultConnection::RegisterAuthenticationFactorCallback>
      cancelled_callback;
  EXPECT_CALL(cancelled_callback, Run).Times(0);
  std::unique_ptr<TrustedVaultConnection::Request> cancelled_request =
      connection()->RegisterAuthenticationFactor(
          /*account_info=*/CoreAccountInfo(), security_domain(),
          single_epoch_zero_key, key_pair->public_key(), LocalPhysicalDevice(),
          cancelled_callback.Get());
  ASSERT_THAT(cancelled_request, NotNull());
  cancelled_request.reset();
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

TEST_P(TrustedVaultConnectionImplTest,
       ShouldRejectRegisterAuthenticationFactorWithNonPositiveKeyVersion) {
  base::test::ScopedFeatureList scoped_feature_list(
      kTrustedVaultClearLocalStateOnReset);
  std::unique_ptr<SecureBoxKeyPair> key_pair = MakeTestKeyPair();
  ASSERT_THAT(key_pair, NotNull());

  EXPECT_CALL(mock_security_domain_service_client(), JoinSecurityDomains)
      .Times(0);

  auto expect_rejected = [&](const MemberKeysSource& member_keys_source) {
    base::test::TestFuture<TrustedVaultRegistrationStatus, int> future;
    std::unique_ptr<TrustedVaultConnection::Request> request =
        connection()->RegisterAuthenticationFactor(
            /*account_info=*/CoreAccountInfo(), security_domain(),
            member_keys_source, key_pair->public_key(), LocalPhysicalDevice(),
            future.GetCallback());
    ASSERT_THAT(request, NotNull());
    EXPECT_THAT(
        future.Get<0>(),
        Eq(TrustedVaultRegistrationStatus::kSecurityDomainCreationNotAllowed));
    EXPECT_THAT(future.Get<1>(), Eq(0));
  };

  expect_rejected(std::vector<TrustedVaultKeyAndVersion>{});
  expect_rejected(GetTrustedVaultKeysWithVersions(kTrustedVaultKeys,
                                                  /*last_key_version=*/1));
  expect_rejected(std::vector<TrustedVaultKeyAndVersion>{
      TrustedVaultKeyAndVersion(kTrustedVaultKeys[0], /*version=*/-1)});
  expect_rejected(MemberKeys(/*version=*/0, /*wrapped_key=*/{1, 2, 3},
                             /*proof=*/{4, 5, 6}));
  expect_rejected(MemberKeys(/*version=*/-1, /*wrapped_key=*/{1, 2, 3},
                             /*proof=*/{4, 5, 6}));
}

TEST_P(
    TrustedVaultConnectionImplTest,
    ShouldAllowRegisterAuthenticationFactorWithUnknownKeyVersionWhenFlagOff) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      kTrustedVaultClearLocalStateOnReset);
  std::unique_ptr<SecureBoxKeyPair> key_pair = MakeTestKeyPair();
  ASSERT_THAT(key_pair, NotNull());

  PendingJoinCall join_call;
  ExpectJoinSecurityDomains(&join_call);

  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->RegisterAuthenticationFactor(
          /*account_info=*/CoreAccountInfo(), security_domain(),
          std::vector<TrustedVaultKeyAndVersion>{
              TrustedVaultKeyAndVersion(kTrustedVaultKeys[0], /*version=*/0)},
          key_pair->public_key(), LocalPhysicalDevice(),
          TrustedVaultConnection::RegisterAuthenticationFactorCallback());
  ASSERT_THAT(request, NotNull());
}

TEST_P(
    TrustedVaultConnectionImplTest,
    ShouldAllowRegisterAuthenticationFactorWithUnknownKeyVersionWhenAllowed) {
  base::test::ScopedFeatureList scoped_feature_list(
      kTrustedVaultClearLocalStateOnReset);
  std::unique_ptr<SecureBoxKeyPair> key_pair = MakeTestKeyPair();
  ASSERT_THAT(key_pair, NotNull());

  auto mock_client =
      std::make_unique<testing::NiceMock<MockSecurityDomainServiceClient>>();
  EXPECT_CALL(
      *mock_client,
      JoinSecurityDomains(
          Eq(CoreAccountId()), Eq(security_domain()), _,
          Eq(TrustedVaultConnectionImpl::kMaxJoinSecurityDomainRetryDuration),
          _, _))
      .WillOnce(
          Return(ByMove(std::make_unique<TrustedVaultConnection::Request>())));

  TrustedVaultConnectionImpl connection(
      std::move(mock_client),
      /*allow_silent_security_domain_creation=*/true);
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection.RegisterAuthenticationFactor(
          /*account_info=*/CoreAccountInfo(), security_domain(),
          std::vector<TrustedVaultKeyAndVersion>{
              TrustedVaultKeyAndVersion(kTrustedVaultKeys[0], /*version=*/0)},
          key_pair->public_key(), LocalPhysicalDevice(),
          TrustedVaultConnection::RegisterAuthenticationFactorCallback());
  ASSERT_THAT(request, NotNull());
}

TEST_P(TrustedVaultConnectionImplTest,
       ShouldSendGetSecurityDomainMemberRequest) {
  EXPECT_CALL(
      mock_security_domain_service_client(),
      GetSecurityDomainMember(
          Eq(CoreAccountId()),
          ElementsAreArray(MakeTestKeyPair()->public_key().ExportToBytes()), _,
          _))
      .WillOnce(
          Return(ByMove(std::make_unique<TrustedVaultConnection::Request>())));

  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->DownloadNewKeys(
          /*account_info=*/CoreAccountInfo(), security_domain(),
          {TrustedVaultKeyAndVersion(/*key=*/std::vector<uint8_t>(),
                                     /*version=*/1)},
          /*device_key_pair=*/MakeTestKeyPair(), base::DoNothing());
  EXPECT_THAT(request, NotNull());
}

// TODO(crbug.com/40143544): Add coverage for at least one successful case.
TEST_P(TrustedVaultConnectionImplTest,
       ShouldHandleFailedGetSecurityDomainMemberRequest) {
  SecurityDomainServiceClient::GetSecurityDomainMemberCallback client_callback;
  EXPECT_CALL(mock_security_domain_service_client(), GetSecurityDomainMember)
      .WillOnce(MoveArgAndReturn<3>(
          &client_callback,
          std::make_unique<TrustedVaultConnection::Request>()));

  base::MockCallback<TrustedVaultConnection::DownloadNewKeysCallback> callback;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->DownloadNewKeys(
          /*account_info=*/CoreAccountInfo(), security_domain(),
          {TrustedVaultKeyAndVersion(/*key=*/std::vector<uint8_t>(),
                                     /*version=*/1)},
          /*device_key_pair=*/MakeTestKeyPair(), callback.Get());
  ASSERT_THAT(request, NotNull());

  EXPECT_CALL(callback,
              Run(Eq(TrustedVaultDownloadKeysStatus::kOtherError), _, _));
  std::move(client_callback)
      .Run(base::unexpected(TrustedVaultRequest::HttpStatus::kOtherError));
}

TEST_P(TrustedVaultConnectionImplTest,
       ShouldHandleValidResponseWhenDownloadingState) {
  base::MockCallback<
      TrustedVaultConnection::DownloadSecurityDomainStateCallback>
      callback;

  base::HistogramTester histogram_tester;
  {
    PendingGetSecurityDomainCall get_call;
    ExpectGetSecurityDomain(&get_call);

    std::unique_ptr<TrustedVaultConnection::Request> request =
        connection()->DownloadSecurityDomainState(
            /*account_info=*/CoreAccountInfo(), security_domain(),
            callback.Get());
    ASSERT_THAT(request, NotNull());

    get_call.record_fetch_status_callback.Run(net::HTTP_OK, net::OK);
    EXPECT_CALL(callback,
                Run(SecurityDomainState{
                    .recoverability_status =
                        TrustedVaultRecoverabilityStatus::kNotDegraded}));
    std::move(get_call.callback)
        .Run(MakeSecurityDomainWithDegradedRecoverability(
            security_domain(),
            /*recoverability_degraded=*/false));
    testing::Mock::VerifyAndClearExpectations(&callback);
  }

  {
    PendingGetSecurityDomainCall get_call;
    ExpectGetSecurityDomain(&get_call);

    std::unique_ptr<TrustedVaultConnection::Request> request =
        connection()->DownloadSecurityDomainState(
            /*account_info=*/CoreAccountInfo(), security_domain(),
            callback.Get());
    ASSERT_THAT(request, NotNull());

    get_call.record_fetch_status_callback.Run(net::HTTP_OK, net::OK);
    EXPECT_CALL(callback,
                Run(SecurityDomainState{
                    .recoverability_status =
                        TrustedVaultRecoverabilityStatus::kDegraded}));
    std::move(get_call.callback)
        .Run(MakeSecurityDomainWithDegradedRecoverability(
            security_domain(),
            /*recoverability_degraded=*/true));
  }

  histogram_tester.ExpectUniqueSample(
      "TrustedVault.SecurityDomainServiceURLFetchResponse."
      "DownloadSecurityDomainState",
      /*sample=*/net::HTTP_OK,
      /*expected_bucket_count=*/2);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({"TrustedVault.SecurityDomainServiceURLFetchResponse."
                    "DownloadSecurityDomainState.",
                    security_domain_name_uma()}),
      /*sample=*/net::HTTP_OK,
      /*expected_bucket_count=*/2);
}

TEST_P(TrustedVaultConnectionImplTest,
       ShouldHandleFailedAndCorruptedResponseWhenDownloadingState) {
  base::MockCallback<
      TrustedVaultConnection::DownloadSecurityDomainStateCallback>
      callback;

  // Error from SecurityDomainServiceClient.
  {
    PendingGetSecurityDomainCall get_call;
    ExpectGetSecurityDomain(&get_call);

    std::unique_ptr<TrustedVaultConnection::Request> request =
        connection()->DownloadSecurityDomainState(
            /*account_info=*/CoreAccountInfo(), security_domain(),
            callback.Get());
    ASSERT_THAT(request, NotNull());
    EXPECT_CALL(
        callback,
        Run(SecurityDomainState{.recoverability_status =
                                    TrustedVaultRecoverabilityStatus::kError}));
    std::move(get_call.callback)
        .Run(base::unexpected(TrustedVaultRequest::HttpStatus::kOtherError));
    testing::Mock::VerifyAndClearExpectations(&callback);
  }

  // Empty SecurityDomain proto (missing security_domain_details).
  {
    PendingGetSecurityDomainCall get_call;
    ExpectGetSecurityDomain(&get_call);

    std::unique_ptr<TrustedVaultConnection::Request> request =
        connection()->DownloadSecurityDomainState(
            /*account_info=*/CoreAccountInfo(), security_domain(),
            callback.Get());
    ASSERT_THAT(request, NotNull());
    EXPECT_CALL(
        callback,
        Run(SecurityDomainState{.recoverability_status =
                                    TrustedVaultRecoverabilityStatus::kError}));
    std::move(get_call.callback).Run(trusted_vault_pb::SecurityDomain());
  }
}

TEST_P(TrustedVaultConnectionImplTest,
       ShouldParseDomainStatusWhenDownloadingState) {
  using SecurityDomainDetails = trusted_vault_pb::SecurityDomainDetails;

  struct TestCase {
    SecurityDomainDetails::DomainStatus proto_status;
    TrustedVaultEnrollmentStatus expected_enrollment_status;
  };
  static constexpr TestCase kTestCases[] = {
      {SecurityDomainDetails::DOMAIN_STATUS_EMPTY,
       TrustedVaultEnrollmentStatus::kNotEnrolled},
      {SecurityDomainDetails::DOMAIN_STATUS_PREENROLLED,
       TrustedVaultEnrollmentStatus::kNotEnrolled},
      {SecurityDomainDetails::DOMAIN_STATUS_DEGRADED_RECOVERABILITY,
       TrustedVaultEnrollmentStatus::kEnrolled},
      {SecurityDomainDetails::DOMAIN_STATUS_FULL_RECOVERABILITY,
       TrustedVaultEnrollmentStatus::kEnrolled},
      {SecurityDomainDetails::DOMAIN_STATUS_IRRETRIEVABLE,
       TrustedVaultEnrollmentStatus::kEnrolled},
      {SecurityDomainDetails::DOMAIN_STATUS_UNKNOWN,
       TrustedVaultEnrollmentStatus::kError},
      {static_cast<SecurityDomainDetails::DomainStatus>(99),
       TrustedVaultEnrollmentStatus::kError},
  };

  for (const TestCase& test_case : kTestCases) {
    SCOPED_TRACE(test_case.proto_status);
    PendingGetSecurityDomainCall get_call;
    ExpectGetSecurityDomain(&get_call);

    base::MockCallback<
        TrustedVaultConnection::DownloadSecurityDomainStateCallback>
        callback;
    std::unique_ptr<TrustedVaultConnection::Request> request =
        connection()->DownloadSecurityDomainState(
            /*account_info=*/CoreAccountInfo(), security_domain(),
            callback.Get());
    ASSERT_THAT(request, NotNull());

    trusted_vault_pb::SecurityDomain response_pb;
    response_pb.set_name(GetSecurityDomainPath(security_domain()));
    response_pb.mutable_security_domain_details()->set_domain_status(
        test_case.proto_status);

    EXPECT_CALL(callback,
                Run(SecurityDomainState{
                    .enrollment_status = test_case.expected_enrollment_status,
                    .recoverability_status =
                        TrustedVaultRecoverabilityStatus::kError}));
    std::move(get_call.callback).Run(std::move(response_pb));
  }
}

TEST_P(TrustedVaultConnectionImplTest,
       ShouldParseSyncRecoverabilityIndependentlyOfDomainStatus) {
  PendingGetSecurityDomainCall get_call;
  ExpectGetSecurityDomain(&get_call);

  base::MockCallback<
      TrustedVaultConnection::DownloadSecurityDomainStateCallback>
      callback;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->DownloadSecurityDomainState(
          /*account_info=*/CoreAccountInfo(), security_domain(),
          callback.Get());
  ASSERT_THAT(request, NotNull());

  // SDS can return DOMAIN_STATUS_IRRETRIEVABLE alongside
  // sync_details.degraded_recoverability=true (e.g. out-of-sync Gaia password
  // with no other usable retrieval factor).
  trusted_vault_pb::SecurityDomain response_pb;
  response_pb.set_name(GetSecurityDomainPath(security_domain()));
  response_pb.mutable_security_domain_details()->set_domain_status(
      trusted_vault_pb::SecurityDomainDetails::DOMAIN_STATUS_IRRETRIEVABLE);
  response_pb.mutable_security_domain_details()
      ->mutable_sync_details()
      ->set_degraded_recoverability(true);

  EXPECT_CALL(callback,
              Run(SecurityDomainState{
                  .enrollment_status = TrustedVaultEnrollmentStatus::kEnrolled,
                  .recoverability_status =
                      TrustedVaultRecoverabilityStatus::kDegraded}));
  std::move(get_call.callback).Run(std::move(response_pb));
}

TEST_P(TrustedVaultConnectionImplTest,
       ShouldTreatNotFoundAsNotEnrolledWhenDownloadingState) {
  PendingGetSecurityDomainCall get_call;
  ExpectGetSecurityDomain(&get_call);

  base::MockCallback<
      TrustedVaultConnection::DownloadSecurityDomainStateCallback>
      callback;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->DownloadSecurityDomainState(
          /*account_info=*/CoreAccountInfo(), security_domain(),
          callback.Get());
  ASSERT_THAT(request, NotNull());

  EXPECT_CALL(
      callback,
      Run(SecurityDomainState{
          .enrollment_status = TrustedVaultEnrollmentStatus::kNotEnrolled,
          .recoverability_status = TrustedVaultRecoverabilityStatus::kError}));
  std::move(get_call.callback)
      .Run(base::unexpected(TrustedVaultRequest::HttpStatus::kNotFound));
}

MATCHER_P(HasRecoveryState,
          state,
          "DownloadAuthenticationFactorsRegistrationStateResult::State") {
  return arg.state == state;
}

TEST_P(TrustedVaultConnectionImplTest,
       DownloadAuthenticationFactorsRegistrationState_RecoveryFactorFilter) {
  const std::set<trusted_vault_pb::SecurityDomainMember_MemberType> kFilter = {
      trusted_vault_pb::SecurityDomainMember::MEMBER_TYPE_PHYSICAL_DEVICE};
  PendingListMembersCall list_call;
  ExpectListSecurityDomainMembers(&list_call, kFilter);

  base::test::TestFuture<DownloadAuthenticationFactorsRegistrationStateResult>
      result_future;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->DownloadAuthenticationFactorsRegistrationState(
          /*account_info=*/CoreAccountInfo(), security_domain(), kFilter,
          /*force_strong_read=*/false, result_future.GetCallback(),
          base::NullCallback());
  ASSERT_THAT(request, NotNull());

  EXPECT_TRUE(list_call.page_callback.Run(
      MakeSecurityDomainMembers({}, /*next_page_token=*/std::nullopt)));
  std::move(list_call.completion_callback)
      .Run(TrustedVaultRequest::HttpStatus::kSuccess);
  EXPECT_EQ(
      result_future.Get().state,
      DownloadAuthenticationFactorsRegistrationStateResult::State::kEmpty);
}

TEST_P(TrustedVaultConnectionImplTest,
       DownloadAuthenticationFactorsRegistrationState_Cases) {
  using State = DownloadAuthenticationFactorsRegistrationStateResult::State;
  const TrustedVaultKeyAndVersion key_and_version(/*key=*/{1, 2, 3, 4},
                                                  /*version=*/kTestKeyVersion);

  const auto make_gpm_pin_metadata = [](const std::vector<uint8_t>& public_key,
                                        bool usable) {
    std::string public_key_bytes;
    AssignBytesToProtoString(public_key, &public_key_bytes);
    return GpmPinMetadata(
        std::move(public_key_bytes),
        usable ? std::make_optional(UsableRecoveryPinMetadata(
                     kTestSerializedWrappedPIN,
                     /*expiry=*/base::Time::FromTimeT(kTestGPMExpirySeconds)))
               : std::nullopt);
  };

  const std::vector<uint8_t> gpm_pin_public_key_1 = GenerateRandomPublicKey();
  const GpmPinMetadata gpm_pin_metadata_1 =
      make_gpm_pin_metadata(gpm_pin_public_key_1, /*usable=*/true);
  const std::vector<uint8_t> gpm_pin_public_key_2 = GenerateRandomPublicKey();
  const GpmPinMetadata gpm_pin_metadata_2 =
      make_gpm_pin_metadata(gpm_pin_public_key_2, /*usable=*/true);
  const std::vector<uint8_t> unusable_gpm_pin_public_key =
      GenerateRandomPublicKey();
  const GpmPinMetadata unusable_gpm_pin_metadata =
      make_gpm_pin_metadata(unusable_gpm_pin_public_key, /*usable=*/false);
  const std::unique_ptr<SecureBoxKeyPair> icloud_key_pair =
      SecureBoxKeyPair::GenerateRandom();
  const base::Time lskf_expiry = base::Time::FromTimeT(kTestLSKFExpirySeconds);

  const auto make_member = [&](Member::MemberType member_type) {
    return Member{
        .member_type = member_type,
        .security_domains = {security_domain()},
        .public_key = GenerateRandomPublicKey(),
        .key_and_version = key_and_version,
    };
  };
  const auto make_other_domain_member = [&]() {
    return Member{
        .member_type = Member::MemberType::kPhysical,
        .security_domains = {"other_security_domain"},
        .public_key = GenerateRandomPublicKey(),
        .key_and_version =
            TrustedVaultKeyAndVersion(/*key=*/{5, 6, 7, 8},
                                      /*version=*/kTestKeyVersion * 2),
    };
  };
  const Member gpm_pin_member_1{
      .member_type = Member::MemberType::kGooglePasswordManagerPIN,
      .security_domains = {security_domain()},
      .public_key = gpm_pin_public_key_1,
      .key_and_version = key_and_version,
  };
  const Member gpm_pin_member_2{
      .member_type = Member::MemberType::kGooglePasswordManagerPIN,
      .security_domains = {security_domain()},
      .public_key = gpm_pin_public_key_2,
      .key_and_version = key_and_version,
  };
  const Member unusable_gpm_pin_member{
      .member_type = Member::MemberType::kUnusableGooglePasswordManagerPIN,
      .security_domains = {security_domain()},
      .public_key = unusable_gpm_pin_public_key,
      .key_and_version = key_and_version,
  };
  const Member icloud_keychain_member{
      .member_type = Member::MemberType::kICloudKeychain,
      .security_domains = {security_domain()},
      .public_key = icloud_key_pair->public_key().ExportToBytes(),
      .key_and_version = key_and_version,
  };

  const struct TestCase {
    // responses contains the set of security domain members included in each
    // page of results from the "server".
    std::vector<std::vector<Member>> responses;
    State expected_result;
    std::optional<int> expected_key_version;
    std::optional<GpmPinMetadata> expected_gpm_pin_metadata;
    std::vector<base::Time> expected_lskf_expiries;
    std::optional<std::vector<uint8_t>> expected_icloud_key;
  } kTestCases[] = {
      {
          {{}},
          State::kEmpty,
          /*expected_key_version=*/std::nullopt,
          /*expected_gpm_pin_metadata=*/std::nullopt,
          /*expected_lskf_expiries=*/{},
      },
      {
          {{}, {}},
          State::kEmpty,
          /*expected_key_version=*/std::nullopt,
          /*expected_gpm_pin_metadata=*/std::nullopt,
          /*expected_lskf_expiries=*/{},
      },
      {
          {{make_other_domain_member()}, {make_other_domain_member()}},
          State::kEmpty,
          /*expected_key_version=*/std::nullopt,
          /*expected_gpm_pin_metadata=*/std::nullopt,
          /*expected_lskf_expiries=*/{},
      },
      {
          {{make_member(Member::MemberType::kPhysical)}},
          State::kIrrecoverable,
          /*expected_key_version=*/kTestKeyVersion,
          /*expected_gpm_pin_metadata=*/std::nullopt,
          /*expected_lskf_expiries=*/{},
      },
      {
          {{make_member(Member::MemberType::kPhysical),
            make_member(Member::MemberType::kUsableVirtual)}},
          State::kRecoverable,
          /*expected_key_version=*/kTestKeyVersion,
          /*expected_gpm_pin_metadata=*/std::nullopt,
          /*expected_lskf_expiries=*/{lskf_expiry},
      },
      {
          {{make_member(Member::MemberType::kPhysical),
            make_member(Member::MemberType::kUnusableVirtual)}},
          State::kIrrecoverable,
          /*expected_key_version=*/kTestKeyVersion,
          /*expected_gpm_pin_metadata=*/std::nullopt,
          /*expected_lskf_expiries=*/{},
      },
      {
          {{make_member(Member::MemberType::kPhysical)},
           {},
           {make_member(Member::MemberType::kUsableVirtual)}},
          State::kRecoverable,
          /*expected_key_version=*/kTestKeyVersion,
          /*expected_gpm_pin_metadata=*/std::nullopt,
          /*expected_lskf_expiries=*/{lskf_expiry},
      },
      {
          {{make_member(Member::MemberType::kUsableVirtual)},
           {},
           {make_member(Member::MemberType::kPhysical)}},
          State::kRecoverable,
          /*expected_key_version=*/kTestKeyVersion,
          /*expected_gpm_pin_metadata=*/std::nullopt,
          /*expected_lskf_expiries=*/{lskf_expiry},
      },
      {
          {{make_member(Member::MemberType::kPhysical)},
           {},
           {make_member(Member::MemberType::kUnusableVirtual)}},
          State::kIrrecoverable,
          /*expected_key_version=*/kTestKeyVersion,
          /*expected_gpm_pin_metadata=*/std::nullopt,
          /*expected_lskf_expiries=*/{},
      },
      {
          {{make_member(Member::MemberType::kPhysical)},
           {},
           {make_other_domain_member()}},
          State::kIrrecoverable,
          /*expected_key_version=*/kTestKeyVersion,
          /*expected_gpm_pin_metadata=*/std::nullopt,
          /*expected_lskf_expiries=*/{},
      },
      {
          {{gpm_pin_member_1}, {make_other_domain_member()}},
          State::kRecoverable,
          /*expected_key_version=*/kTestKeyVersion,
          /*expected_gpm_pin_metadata=*/gpm_pin_metadata_1,
          /*expected_lskf_expiries=*/{},
      },
      {
          {{gpm_pin_member_1}, {gpm_pin_member_2}},
          State::kRecoverable,
          /*expected_key_version=*/kTestKeyVersion,
          /*expected_gpm_pin_metadata=*/gpm_pin_metadata_2,
          /*expected_lskf_expiries=*/{},
      },
      {
          {{unusable_gpm_pin_member}},
          State::kIrrecoverable,
          /*expected_key_version=*/kTestKeyVersion,
          /*expected_gpm_pin_metadata=*/unusable_gpm_pin_metadata,
          /*expected_lskf_expiries=*/{},
      },
      {
          {{icloud_keychain_member}},
          State::kIrrecoverable,
          /*expected_key_version=*/kTestKeyVersion,
          /*expected_gpm_pin_metadata=*/std::nullopt,
          /*expected_lskf_expiries=*/{},
          /*expected_icloud_key=*/
          icloud_key_pair->public_key().ExportToBytes(),
      },
      {
          {{make_member(Member::MemberType::kInvalidICloudKeychain)}},
          State::kIrrecoverable,
          /*expected_key_version=*/kTestKeyVersion,
          /*expected_gpm_pin_metadata=*/std::nullopt,
          /*expected_lskf_expiries=*/{},
          /*expected_icloud_key=*/std::nullopt,
      },
      {
          {{make_member(Member::MemberType::kUsableVirtual),
            make_member(Member::MemberType::kUsableVirtual)}},
          State::kRecoverable,
          /*expected_key_version=*/kTestKeyVersion,
          /*expected_gpm_pin_metadata=*/std::nullopt,
          /*expected_lskf_expiries=*/{lskf_expiry, lskf_expiry},
          /*expected_icloud_key=*/std::nullopt,
      },
  };

  int test_case = 0;
  for (const auto& test : kTestCases) {
    SCOPED_TRACE(test_case);
    test_case++;

    PendingListMembersCall list_call;
    ExpectListSecurityDomainMembers(&list_call);

    std::optional<DownloadAuthenticationFactorsRegistrationStateResult> result;
    auto callback = base::BindLambdaForTesting(
        [&result](
            DownloadAuthenticationFactorsRegistrationStateResult in_result) {
          result.emplace(std::move(in_result));
        });
    testing::StrictMock<base::MockRepeatingClosure> keep_alive_callback;
    std::unique_ptr<TrustedVaultConnection::Request> request =
        connection()->DownloadAuthenticationFactorsRegistrationState(
            /*account_info=*/CoreAccountInfo(), security_domain(),
            std::move(callback), keep_alive_callback.Get());
    ASSERT_THAT(request, NotNull());

    for (size_t i = 0; i < test.responses.size(); i++) {
      std::optional<std::string> next_page_token;
      if (i < test.responses.size() - 1) {
        EXPECT_CALL(keep_alive_callback, Run());
        next_page_token = base::NumberToString(i);
      }
      EXPECT_TRUE(list_call.page_callback.Run(
          MakeSecurityDomainMembers(test.responses[i], next_page_token)));
      EXPECT_TRUE(
          testing::Mock::VerifyAndClearExpectations(&keep_alive_callback));
    }
    std::move(list_call.completion_callback)
        .Run(TrustedVaultRequest::HttpStatus::kSuccess);

    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->state, test.expected_result);
    EXPECT_EQ(result->key_version, test.expected_key_version);
    EXPECT_EQ(result->gpm_pin_metadata, test.expected_gpm_pin_metadata);
    EXPECT_EQ(result->lskf_expiries, test.expected_lskf_expiries);
    EXPECT_EQ(result->icloud_keys.size(), test.expected_icloud_key ? 1u : 0u);
    if (test.expected_icloud_key) {
      EXPECT_EQ(result->icloud_keys.at(0).public_key->ExportToBytes(),
                *test.expected_icloud_key);
      EXPECT_EQ(result->icloud_keys.at(0).member_keys.size(), 1u);
      EXPECT_THAT(
          result->icloud_keys.at(0).member_keys.at(0).proof,
          ElementsAreArray(ComputeMemberProof(
              *result->icloud_keys.at(0).public_key, key_and_version.key)));
      EXPECT_THAT(DecryptTrustedVaultWrappedKey(
                      icloud_key_pair->private_key(),
                      result->icloud_keys.at(0).member_keys.at(0).wrapped_key),
                  Eq(key_and_version.key));
      EXPECT_EQ(result->icloud_keys.at(0).member_keys.at(0).version,
                key_and_version.version);
    }
  }
}

TEST_P(TrustedVaultConnectionImplTest,
       DownloadAuthenticationFactorsRegistrationState_Error) {
  PendingListMembersCall list_call;
  ExpectListSecurityDomainMembers(&list_call);

  base::MockCallback<TrustedVaultConnection::
                         DownloadAuthenticationFactorsRegistrationStateCallback>
      callback;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->DownloadAuthenticationFactorsRegistrationState(
          /*account_info=*/CoreAccountInfo(), security_domain(), callback.Get(),
          base::NullCallback());
  ASSERT_THAT(request, NotNull());

  EXPECT_CALL(callback,
              Run(HasRecoveryState(
                  DownloadAuthenticationFactorsRegistrationStateResult::State::
                      kError)));
  std::move(list_call.completion_callback)
      .Run(TrustedVaultRequest::HttpStatus::kOtherError);
}

TEST_P(TrustedVaultConnectionImplTest,
       DownloadAuthenticationFactorsRegistrationState_ForceStrongRead) {
  PendingListMembersCall list_call;
  ExpectListSecurityDomainMembers(&list_call, /*expected_filter=*/{},
                                  /*expected_force_strong_read=*/true);

  base::test::TestFuture<DownloadAuthenticationFactorsRegistrationStateResult>
      result_future;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->DownloadAuthenticationFactorsRegistrationState(
          /*account_info=*/CoreAccountInfo(), security_domain(),
          /*recovery_factor_filter=*/{}, /*force_strong_read=*/true,
          result_future.GetCallback(), base::NullCallback());
  ASSERT_THAT(request, NotNull());

  EXPECT_TRUE(list_call.page_callback.Run(
      MakeSecurityDomainMembers({}, /*next_page_token=*/std::nullopt)));
  std::move(list_call.completion_callback)
      .Run(TrustedVaultRequest::HttpStatus::kSuccess);
  EXPECT_EQ(
      result_future.Get().state,
      DownloadAuthenticationFactorsRegistrationStateResult::State::kEmpty);
}

TEST_P(TrustedVaultConnectionImplTest, DownloadGaiaPasswordPublicKeySuccess) {
  std::string expected_public_key = "test_public_key_bytes";
  trusted_vault_pb::GetCurrentGaiaPasswordEncryptionKeyDataResponse response;
  response.mutable_current_gaia_password_encryption_key_data()->set_public_key(
      expected_public_key);

  base::HistogramTester histogram_tester;
  TrustedVaultRequest::RecordFetchStatusCallback record_fetch_status_callback;
  SecurityDomainServiceClient::GetCurrentGaiaPasswordEncryptionKeyDataCallback
      client_callback;
  EXPECT_CALL(
      mock_security_domain_service_client(),
      GetCurrentGaiaPasswordEncryptionKeyData(Eq(CoreAccountId()), _, _))
      .WillOnce(
          [&](const CoreAccountId&,
              TrustedVaultRequest::RecordFetchStatusCallback
                  fetch_status_callback,
              SecurityDomainServiceClient::
                  GetCurrentGaiaPasswordEncryptionKeyDataCallback callback) {
            record_fetch_status_callback = std::move(fetch_status_callback);
            client_callback = std::move(callback);
            return std::make_unique<TrustedVaultConnection::Request>();
          });

  base::test::TestFuture<TrustedVaultDownloadPasswordPublicKeyStatus,
                         const std::vector<uint8_t>&>
      future;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->DownloadGaiaPasswordPublicKey(CoreAccountInfo(),
                                                  future.GetCallback());
  ASSERT_THAT(request, NotNull());

  record_fetch_status_callback.Run(net::HTTP_OK, net::OK);
  std::move(client_callback).Run(response);

  EXPECT_EQ(future.Get<0>(),
            TrustedVaultDownloadPasswordPublicKeyStatus::kSuccess);
  EXPECT_THAT(future.Get<1>(), ElementsAreArray(expected_public_key.begin(),
                                                expected_public_key.end()));
  histogram_tester.ExpectUniqueSample(
      /*name=*/"TrustedVault.SecurityDomainServiceURLFetchResponse",
      /*sample=*/net::HTTP_OK,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      /*name=*/
      "TrustedVault.SecurityDomainServiceURLFetchResponse.NoSecurityDomain",
      /*sample=*/net::HTTP_OK,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      /*name=*/
      "TrustedVault.SecurityDomainServiceURLFetchResponse."
      "DownloadGaiaPasswordPublicKey",
      /*sample=*/net::HTTP_OK,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      /*name=*/
      "TrustedVault.SecurityDomainServiceURLFetchResponse."
      "DownloadGaiaPasswordPublicKey.NoSecurityDomain",
      /*sample=*/net::HTTP_OK,
      /*expected_bucket_count=*/1);
}

TEST_P(TrustedVaultConnectionImplTest, DownloadGaiaPasswordPublicKeyErrors) {
  struct ErrorCase {
    TrustedVaultRequest::HttpStatus http_status;
    TrustedVaultDownloadPasswordPublicKeyStatus expected_status;
  };
  constexpr ErrorCase kErrorCases[] = {
      {TrustedVaultRequest::HttpStatus::kNetworkError,
       TrustedVaultDownloadPasswordPublicKeyStatus::kNetworkError},
      {TrustedVaultRequest::HttpStatus::kBadRequest,
       TrustedVaultDownloadPasswordPublicKeyStatus::kOtherError},
      {TrustedVaultRequest::HttpStatus::kNotFound,
       TrustedVaultDownloadPasswordPublicKeyStatus::kOtherError},
      {TrustedVaultRequest::HttpStatus::kConflict,
       TrustedVaultDownloadPasswordPublicKeyStatus::kOtherError},
      {TrustedVaultRequest::HttpStatus::kOtherError,
       TrustedVaultDownloadPasswordPublicKeyStatus::kOtherError},
      {TrustedVaultRequest::HttpStatus::kTransientAccessTokenFetchError,
       TrustedVaultDownloadPasswordPublicKeyStatus::
           kTransientAccessTokenFetchError},
      {TrustedVaultRequest::HttpStatus::kPersistentAccessTokenFetchError,
       TrustedVaultDownloadPasswordPublicKeyStatus::
           kPersistentAccessTokenFetchError},
      {TrustedVaultRequest::HttpStatus::
           kPrimaryAccountChangeAccessTokenFetchError,
       TrustedVaultDownloadPasswordPublicKeyStatus::
           kPrimaryAccountChangeAccessTokenFetchError},
  };

  for (const ErrorCase& error_case : kErrorCases) {
    SCOPED_TRACE(testing::Message()
                 << "http_status=" << static_cast<int>(error_case.http_status));
    SecurityDomainServiceClient::GetCurrentGaiaPasswordEncryptionKeyDataCallback
        client_callback;
    EXPECT_CALL(mock_security_domain_service_client(),
                GetCurrentGaiaPasswordEncryptionKeyData)
        .WillOnce(MoveArgAndReturn<2>(
            &client_callback,
            std::make_unique<TrustedVaultConnection::Request>()));

    base::test::TestFuture<TrustedVaultDownloadPasswordPublicKeyStatus,
                           const std::vector<uint8_t>&>
        future;
    std::unique_ptr<TrustedVaultConnection::Request> request =
        connection()->DownloadGaiaPasswordPublicKey(CoreAccountInfo(),
                                                    future.GetCallback());
    ASSERT_THAT(request, NotNull());

    std::move(client_callback).Run(base::unexpected(error_case.http_status));

    EXPECT_EQ(future.Get<0>(), error_case.expected_status);
    EXPECT_THAT(future.Get<1>(), IsEmpty());
  }
}

TEST_P(TrustedVaultConnectionImplTest,
       DownloadGaiaPasswordPublicKeyNoPublicKey) {
  SecurityDomainServiceClient::GetCurrentGaiaPasswordEncryptionKeyDataCallback
      client_callback;
  EXPECT_CALL(mock_security_domain_service_client(),
              GetCurrentGaiaPasswordEncryptionKeyData)
      .WillOnce(MoveArgAndReturn<2>(
          &client_callback,
          std::make_unique<TrustedVaultConnection::Request>()));

  base::test::TestFuture<TrustedVaultDownloadPasswordPublicKeyStatus,
                         const std::vector<uint8_t>&>
      future;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->DownloadGaiaPasswordPublicKey(CoreAccountInfo(),
                                                  future.GetCallback());
  ASSERT_THAT(request, NotNull());

  // The public key inside the response is empty.
  std::move(client_callback)
      .Run(trusted_vault_pb::GetCurrentGaiaPasswordEncryptionKeyDataResponse());

  EXPECT_EQ(future.Get<0>(),
            TrustedVaultDownloadPasswordPublicKeyStatus::kNoPublicKey);
  EXPECT_THAT(future.Get<1>(), IsEmpty());
}

TEST_P(TrustedVaultConnectionImplTest, RotateSharedKeySuccess) {
  const TrustedVaultKeyAndVersion last_key_and_version(/*key=*/{1, 2, 3, 4},
                                                       /*version=*/200);
  const std::vector<uint8_t> new_key = {4, 5, 6};
  const int new_epoch = 201;

  std::unique_ptr<SecureBoxKeyPair> member_key_pair_1 =
      SecureBoxKeyPair::GenerateRandom();
  std::unique_ptr<SecureBoxKeyPair> member_key_pair_2 =
      SecureBoxKeyPair::GenerateRandom();
  const std::vector<const SecureBoxKeyPair*> member_key_pairs = {
      member_key_pair_1.get(), member_key_pair_2.get()};

  PendingListMembersCall list_call;
  ExpectListMembersForKeyRotation(&list_call);
  PendingRotateSharedKeyCall rotate_call;
  ExpectRotateSharedKey(&rotate_call);

  base::HistogramTester histogram_tester;
  base::test::TestFuture<TrustedVaultKeyRotationStatus, int> future;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->RotateSharedKey(CoreAccountInfo(), security_domain(),
                                    last_key_and_version, new_key,
                                    future.GetCallback());
  ASSERT_THAT(request, NotNull());

  // 1. Deliver ListSecurityDomainMembers page with two distinct members.
  list_call.record_fetch_status_callback.Run(net::HTTP_OK, net::OK);
  EXPECT_TRUE(list_call.page_callback.Run(MakeSecurityDomainMembers(
      {{
           .member_type = Member::MemberType::kPhysical,
           .security_domains = {security_domain()},
           .public_key = member_key_pair_1->public_key().ExportToBytes(),
           .key_and_version = last_key_and_version,
       },
       {
           .member_type = Member::MemberType::kUsableVirtual,
           .security_domains = {"other_security_domain", security_domain()},
           .public_key = member_key_pair_2->public_key().ExportToBytes(),
           .key_and_version = last_key_and_version,
       }},
      /*next_page_token=*/std::nullopt)));
  std::move(list_call.completion_callback)
      .Run(TrustedVaultRequest::HttpStatus::kSuccess);

  // 2. Verify RotateSharedKey request proto.
  EXPECT_THAT(rotate_call.request.security_domain(),
              Eq(GetSecurityDomainPath(security_domain())));
  EXPECT_THAT(rotate_call.request.base_epoch(),
              Eq(last_key_and_version.version));
  ASSERT_THAT(rotate_call.request.rotated_shared_member_keys(),
              SizeIs(member_key_pairs.size()));
  for (const auto* key_pair : member_key_pairs) {
    const trusted_vault_pb::RotatedSharedMemberKey* rotated_key =
        FindRotatedSharedMemberKey(rotate_call.request, *key_pair);
    ASSERT_THAT(rotated_key, NotNull());
    EXPECT_THAT(DecryptTrustedVaultWrappedKey(
                    key_pair->private_key(),
                    ProtoStringToBytes(rotated_key->wrapped_key())),
                Eq(new_key));
    EXPECT_TRUE(
        VerifyMemberProof(key_pair->public_key(), new_key,
                          ProtoStringToBytes(rotated_key->member_proof())));
  }
  EXPECT_TRUE(VerifyRotationProof(
      new_key, last_key_and_version.key,
      ProtoStringToBytes(rotate_call.request.rotation_proof())));

  // 3. Deliver RotateSharedKey response.
  trusted_vault_pb::RotateSharedKeyResponse response_proto;
  response_proto.set_new_epoch(new_epoch);
  ASSERT_TRUE(rotate_call.callback);
  rotate_call.record_fetch_status_callback.Run(net::HTTP_OK, net::OK);
  std::move(rotate_call.callback).Run(response_proto);

  EXPECT_THAT(future.Get<0>(), Eq(TrustedVaultKeyRotationStatus::kSuccess));
  EXPECT_THAT(future.Get<1>(), Eq(new_epoch));
  histogram_tester.ExpectUniqueSample(
      /*name=*/"TrustedVault.KeyRotationStatus." + security_domain_name_uma(),
      /*sample=*/TrustedVaultKeyRotationStatus::kSuccess,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({"TrustedVault.SecurityDomainServiceURLFetchResponse."
                    "DownloadRecoveryFactorsForKeyRotation.",
                    security_domain_name_uma()}),
      /*sample=*/net::HTTP_OK,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({"TrustedVault.SecurityDomainServiceURLFetchResponse."
                    "RotateSharedKey.",
                    security_domain_name_uma()}),
      /*sample=*/net::HTTP_OK,
      /*expected_bucket_count=*/1);
}

TEST_P(TrustedVaultConnectionImplTest, RotateSharedKeySuccessWithPagination) {
  const TrustedVaultKeyAndVersion last_key_and_version(/*key=*/{1, 2, 3, 4},
                                                       /*version=*/200);
  const std::vector<uint8_t> new_key = {4, 5, 6};
  const int new_epoch = 201;

  std::unique_ptr<SecureBoxKeyPair> member_key_pair_1 =
      SecureBoxKeyPair::GenerateRandom();
  std::unique_ptr<SecureBoxKeyPair> member_key_pair_2 =
      SecureBoxKeyPair::GenerateRandom();

  PendingListMembersCall list_call;
  ExpectListMembersForKeyRotation(&list_call);
  PendingRotateSharedKeyCall rotate_call;
  ExpectRotateSharedKey(&rotate_call);

  base::test::TestFuture<TrustedVaultKeyRotationStatus, int> future;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->RotateSharedKey(CoreAccountInfo(), security_domain(),
                                    last_key_and_version, new_key,
                                    future.GetCallback());
  ASSERT_THAT(request, NotNull());

  // Page 1: valid member of `security_domain()`.
  EXPECT_TRUE(list_call.page_callback.Run(MakeSecurityDomainMembers(
      {{
          .member_type = Member::MemberType::kPhysical,
          .security_domains = {security_domain()},
          .public_key = member_key_pair_1->public_key().ExportToBytes(),
          .key_and_version = last_key_and_version,
      }},
      "page2")));

  // Page 2: member of another domain.
  EXPECT_TRUE(list_call.page_callback.Run(MakeSecurityDomainMembers(
      {{
          .member_type = Member::MemberType::kPhysical,
          .security_domains = {"other_security_domain"},
          .public_key = GenerateRandomPublicKey(),
          .key_and_version =
              TrustedVaultKeyAndVersion(/*key=*/{9, 9}, /*version=*/100),
      }},
      "page3")));

  // Page 3: second valid member of `security_domain()`.
  EXPECT_TRUE(list_call.page_callback.Run(MakeSecurityDomainMembers(
      {{
          .member_type = Member::MemberType::kUsableVirtual,
          .security_domains = {security_domain()},
          .public_key = member_key_pair_2->public_key().ExportToBytes(),
          .key_and_version = last_key_and_version,
      }},
      /*next_page_token=*/std::nullopt)));
  std::move(list_call.completion_callback)
      .Run(TrustedVaultRequest::HttpStatus::kSuccess);

  ASSERT_THAT(rotate_call.request.rotated_shared_member_keys(), SizeIs(2));
  const trusted_vault_pb::RotatedSharedMemberKey* rotated_key_1 =
      FindRotatedSharedMemberKey(rotate_call.request, *member_key_pair_1);
  ASSERT_THAT(rotated_key_1, NotNull());
  EXPECT_THAT(DecryptTrustedVaultWrappedKey(
                  member_key_pair_1->private_key(),
                  ProtoStringToBytes(rotated_key_1->wrapped_key())),
              Eq(new_key));

  const trusted_vault_pb::RotatedSharedMemberKey* rotated_key_2 =
      FindRotatedSharedMemberKey(rotate_call.request, *member_key_pair_2);
  ASSERT_THAT(rotated_key_2, NotNull());
  EXPECT_THAT(DecryptTrustedVaultWrappedKey(
                  member_key_pair_2->private_key(),
                  ProtoStringToBytes(rotated_key_2->wrapped_key())),
              Eq(new_key));

  trusted_vault_pb::RotateSharedKeyResponse response_proto;
  response_proto.set_new_epoch(new_epoch);
  ASSERT_TRUE(rotate_call.callback);
  std::move(rotate_call.callback).Run(response_proto);

  EXPECT_THAT(future.Get<0>(), Eq(TrustedVaultKeyRotationStatus::kSuccess));
  EXPECT_THAT(future.Get<1>(), Eq(new_epoch));
}

TEST_P(TrustedVaultConnectionImplTest,
       RotateSharedKeySuccessWithDuplicateMembersAcrossPages) {
  const TrustedVaultKeyAndVersion last_key_and_version(/*key=*/{1, 2, 3, 4},
                                                       /*version=*/200);
  const std::vector<uint8_t> new_key = {4, 5, 6};
  const int new_epoch = 201;

  std::unique_ptr<SecureBoxKeyPair> member_key_pair_1 =
      SecureBoxKeyPair::GenerateRandom();
  std::unique_ptr<SecureBoxKeyPair> member_key_pair_2 =
      SecureBoxKeyPair::GenerateRandom();

  PendingListMembersCall list_call;
  ExpectListMembersForKeyRotation(&list_call);
  PendingRotateSharedKeyCall rotate_call;
  ExpectRotateSharedKey(&rotate_call);

  base::test::TestFuture<TrustedVaultKeyRotationStatus, int> future;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->RotateSharedKey(CoreAccountInfo(), security_domain(),
                                    last_key_and_version, new_key,
                                    future.GetCallback());
  ASSERT_THAT(request, NotNull());

  // Page 1: contains member 1.
  EXPECT_TRUE(list_call.page_callback.Run(MakeSecurityDomainMembers(
      {{
          .member_type = Member::MemberType::kPhysical,
          .security_domains = {security_domain()},
          .public_key = member_key_pair_1->public_key().ExportToBytes(),
          .key_and_version = last_key_and_version,
      }},
      "page2")));

  // Page 2: returns member 1 again (duplicate across pages) and member 2.
  EXPECT_TRUE(list_call.page_callback.Run(MakeSecurityDomainMembers(
      {{
           .member_type = Member::MemberType::kPhysical,
           .security_domains = {security_domain()},
           .public_key = member_key_pair_1->public_key().ExportToBytes(),
           .key_and_version = last_key_and_version,
       },
       {
           .member_type = Member::MemberType::kUsableVirtual,
           .security_domains = {security_domain()},
           .public_key = member_key_pair_2->public_key().ExportToBytes(),
           .key_and_version = last_key_and_version,
       }},
      /*next_page_token=*/std::nullopt)));
  std::move(list_call.completion_callback)
      .Run(TrustedVaultRequest::HttpStatus::kSuccess);

  // Verify member 1 was deduplicated and only 2 rotated keys were generated.
  ASSERT_THAT(rotate_call.request.rotated_shared_member_keys(), SizeIs(2));
  const trusted_vault_pb::RotatedSharedMemberKey* rotated_key_1 =
      FindRotatedSharedMemberKey(rotate_call.request, *member_key_pair_1);
  ASSERT_THAT(rotated_key_1, NotNull());
  EXPECT_THAT(DecryptTrustedVaultWrappedKey(
                  member_key_pair_1->private_key(),
                  ProtoStringToBytes(rotated_key_1->wrapped_key())),
              Eq(new_key));

  const trusted_vault_pb::RotatedSharedMemberKey* rotated_key_2 =
      FindRotatedSharedMemberKey(rotate_call.request, *member_key_pair_2);
  ASSERT_THAT(rotated_key_2, NotNull());
  EXPECT_THAT(DecryptTrustedVaultWrappedKey(
                  member_key_pair_2->private_key(),
                  ProtoStringToBytes(rotated_key_2->wrapped_key())),
              Eq(new_key));

  trusted_vault_pb::RotateSharedKeyResponse response_proto;
  response_proto.set_new_epoch(new_epoch);
  ASSERT_TRUE(rotate_call.callback);
  std::move(rotate_call.callback).Run(response_proto);

  EXPECT_THAT(future.Get<0>(), Eq(TrustedVaultKeyRotationStatus::kSuccess));
  EXPECT_THAT(future.Get<1>(), Eq(new_epoch));
}

TEST_P(TrustedVaultConnectionImplTest, RotateSharedKeyListMembersFailed) {
  const TrustedVaultKeyAndVersion last_key_and_version(/*key=*/{1, 2, 3, 4},
                                                       /*version=*/200);
  const std::vector<uint8_t> new_key = {4, 5, 6};

  struct ErrorCase {
    TrustedVaultRequest::HttpStatus http_status;
    TrustedVaultKeyRotationStatus expected_status;
  };
  constexpr ErrorCase kErrorCases[] = {
      {TrustedVaultRequest::HttpStatus::kNetworkError,
       TrustedVaultKeyRotationStatus::kNetworkError},
      {TrustedVaultRequest::HttpStatus::kBadRequest,
       TrustedVaultKeyRotationStatus::kOtherError},
      {TrustedVaultRequest::HttpStatus::kNotFound,
       TrustedVaultKeyRotationStatus::kOtherError},
      {TrustedVaultRequest::HttpStatus::kConflict,
       TrustedVaultKeyRotationStatus::kOtherError},
      {TrustedVaultRequest::HttpStatus::kOtherError,
       TrustedVaultKeyRotationStatus::kOtherError},
      {TrustedVaultRequest::HttpStatus::kTransientAccessTokenFetchError,
       TrustedVaultKeyRotationStatus::kTransientAccessTokenFetchError},
      {TrustedVaultRequest::HttpStatus::kPersistentAccessTokenFetchError,
       TrustedVaultKeyRotationStatus::kPersistentAccessTokenFetchError},
      {TrustedVaultRequest::HttpStatus::
           kPrimaryAccountChangeAccessTokenFetchError,
       TrustedVaultKeyRotationStatus::
           kPrimaryAccountChangeAccessTokenFetchError},
  };

  EXPECT_CALL(mock_security_domain_service_client(), RotateSharedKey).Times(0);

  for (const ErrorCase& error_case : kErrorCases) {
    SCOPED_TRACE(testing::Message()
                 << "http_status=" << static_cast<int>(error_case.http_status));
    PendingListMembersCall list_call;
    ExpectListMembersForKeyRotation(&list_call);

    base::HistogramTester histogram_tester;
    base::test::TestFuture<TrustedVaultKeyRotationStatus, int> future;
    std::unique_ptr<TrustedVaultConnection::Request> request =
        connection()->RotateSharedKey(CoreAccountInfo(), security_domain(),
                                      last_key_and_version, new_key,
                                      future.GetCallback());
    ASSERT_THAT(request, NotNull());

    std::move(list_call.completion_callback).Run(error_case.http_status);

    EXPECT_THAT(future.Get<0>(), Eq(error_case.expected_status));
    EXPECT_THAT(future.Get<1>(), Eq(0));
    histogram_tester.ExpectUniqueSample(
        "TrustedVault.KeyRotationStatus." + security_domain_name_uma(),
        error_case.expected_status, 1);
  }
}

TEST_P(TrustedVaultConnectionImplTest, RotateSharedKeyEmptySecurityDomain) {
  const TrustedVaultKeyAndVersion last_key_and_version(/*key=*/{1, 2, 3, 4},
                                                       /*version=*/200);
  const std::vector<uint8_t> new_key = {4, 5, 6};

  PendingListMembersCall list_call;
  ExpectListMembersForKeyRotation(&list_call);
  EXPECT_CALL(mock_security_domain_service_client(), RotateSharedKey).Times(0);

  base::test::TestFuture<TrustedVaultKeyRotationStatus, int> future;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->RotateSharedKey(CoreAccountInfo(), security_domain(),
                                    last_key_and_version, new_key,
                                    future.GetCallback());
  ASSERT_THAT(request, NotNull());

  EXPECT_TRUE(list_call.page_callback.Run(MakeSecurityDomainMembers(
      {{
          .member_type = Member::MemberType::kPhysical,
          .security_domains = {"other_security_domain"},
          .public_key = GenerateRandomPublicKey(),
          .key_and_version = last_key_and_version,
      }},
      /*next_page_token=*/std::nullopt)));
  std::move(list_call.completion_callback)
      .Run(TrustedVaultRequest::HttpStatus::kSuccess);

  EXPECT_THAT(future.Get<0>(),
              Eq(TrustedVaultKeyRotationStatus::kEmptySecurityDomain));
  EXPECT_THAT(future.Get<1>(), Eq(0));
}

TEST_P(TrustedVaultConnectionImplTest, RotateSharedKeyInvalidMemberProof) {
  const int epoch = 200;
  const TrustedVaultKeyAndVersion wrong_key_and_version(/*key=*/{9, 9, 9},
                                                        epoch);
  const std::vector<uint8_t> new_key = {4, 5, 6};

  PendingListMembersCall list_call;
  ExpectListMembersForKeyRotation(&list_call);
  EXPECT_CALL(mock_security_domain_service_client(), RotateSharedKey).Times(0);

  base::test::TestFuture<TrustedVaultKeyRotationStatus, int> future;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->RotateSharedKey(CoreAccountInfo(), security_domain(),
                                    wrong_key_and_version, new_key,
                                    future.GetCallback());
  ASSERT_THAT(request, NotNull());

  EXPECT_FALSE(list_call.page_callback.Run(MakeSecurityDomainMembers(
      {{
          .member_type = Member::MemberType::kPhysical,
          .security_domains = {security_domain()},
          .public_key = GenerateRandomPublicKey(),
          .key_and_version =
              TrustedVaultKeyAndVersion(/*key=*/{1, 2, 3, 4}, epoch),
      }},
      /*next_page_token=*/std::nullopt)));

  EXPECT_THAT(future.Get<0>(),
              Eq(TrustedVaultKeyRotationStatus::kKeyProofsVerificationFailed));
  EXPECT_THAT(future.Get<1>(), Eq(0));
}

TEST_P(TrustedVaultConnectionImplTest, RotateSharedKeyInvalidMemberPublicKey) {
  const TrustedVaultKeyAndVersion last_key_and_version(/*key=*/{1, 2, 3, 4},
                                                       /*version=*/200);
  const std::vector<uint8_t> new_key = {4, 5, 6};

  PendingListMembersCall list_call;
  ExpectListMembersForKeyRotation(&list_call);
  EXPECT_CALL(mock_security_domain_service_client(), RotateSharedKey).Times(0);

  base::test::TestFuture<TrustedVaultKeyRotationStatus, int> future;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->RotateSharedKey(CoreAccountInfo(), security_domain(),
                                    last_key_and_version, new_key,
                                    future.GetCallback());
  ASSERT_THAT(request, NotNull());

  trusted_vault_pb::ListSecurityDomainMembersResponse members_response =
      MakeSecurityDomainMembers(
          {{
               .member_type = Member::MemberType::kPhysical,
               .security_domains = {security_domain()},
               .public_key = GenerateRandomPublicKey(),
               .key_and_version = last_key_and_version,
           },
           {
               .member_type = Member::MemberType::kPhysical,
               .security_domains = {security_domain()},
               .public_key = GenerateRandomPublicKey(),
               .key_and_version = last_key_and_version,
           }},
          /*next_page_token=*/std::nullopt);
  members_response.mutable_security_domain_members(1)->set_public_key(
      "invalid-public-key");

  EXPECT_FALSE(list_call.page_callback.Run(members_response));

  EXPECT_THAT(future.Get<0>(),
              Eq(TrustedVaultKeyRotationStatus::kKeyProofsVerificationFailed));
  EXPECT_THAT(future.Get<1>(), Eq(0));
}

TEST_P(TrustedVaultConnectionImplTest, RotateSharedKeyMissingMemberEpochKey) {
  const std::vector<uint8_t> key = {1, 2, 3, 4};
  const TrustedVaultKeyAndVersion different_epoch_key_and_version(
      key, /*version=*/201);
  const std::vector<uint8_t> new_key = {4, 5, 6};

  PendingListMembersCall list_call;
  ExpectListMembersForKeyRotation(&list_call);
  EXPECT_CALL(mock_security_domain_service_client(), RotateSharedKey).Times(0);

  base::test::TestFuture<TrustedVaultKeyRotationStatus, int> future;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->RotateSharedKey(CoreAccountInfo(), security_domain(),
                                    different_epoch_key_and_version, new_key,
                                    future.GetCallback());
  ASSERT_THAT(request, NotNull());

  EXPECT_FALSE(list_call.page_callback.Run(MakeSecurityDomainMembers(
      {{
          .member_type = Member::MemberType::kPhysical,
          .security_domains = {security_domain()},
          .public_key = GenerateRandomPublicKey(),
          .key_and_version = TrustedVaultKeyAndVersion(key, /*version=*/200),
      }},
      /*next_page_token=*/std::nullopt)));

  EXPECT_THAT(future.Get<0>(),
              Eq(TrustedVaultKeyRotationStatus::kKeyProofsVerificationFailed));
  EXPECT_THAT(future.Get<1>(), Eq(0));
}

TEST_P(TrustedVaultConnectionImplTest,
       RotateSharedKeyMemberEpochGreaterThanLocalVersion) {
  const std::vector<uint8_t> key = {1, 2, 3, 4};
  const TrustedVaultKeyAndVersion last_key_and_version(key, /*version=*/200);
  const std::vector<uint8_t> new_key = {4, 5, 6};

  PendingListMembersCall list_call;
  ExpectListMembersForKeyRotation(&list_call);
  EXPECT_CALL(mock_security_domain_service_client(), RotateSharedKey).Times(0);

  base::test::TestFuture<TrustedVaultKeyRotationStatus, int> future;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->RotateSharedKey(CoreAccountInfo(), security_domain(),
                                    last_key_and_version, new_key,
                                    future.GetCallback());
  ASSERT_THAT(request, NotNull());

  EXPECT_FALSE(list_call.page_callback.Run(MakeSecurityDomainMembers(
      {{
          .member_type = Member::MemberType::kPhysical,
          .security_domains = {security_domain()},
          .public_key = GenerateRandomPublicKey(),
          .key_and_version = TrustedVaultKeyAndVersion(key, /*version=*/201),
      }},
      /*next_page_token=*/std::nullopt)));

  EXPECT_THAT(future.Get<0>(),
              Eq(TrustedVaultKeyRotationStatus::kLocalDataObsolete));
  EXPECT_THAT(future.Get<1>(), Eq(0));
}

TEST_P(TrustedVaultConnectionImplTest,
       RotateSharedKeyMemberHasNewerEpochAlongsideBaseEpoch) {
  const TrustedVaultKeyAndVersion last_key_and_version(/*key=*/{1, 2, 3, 4},
                                                       /*version=*/200);
  const std::vector<uint8_t> newer_key = {7, 8, 9};
  const std::vector<uint8_t> new_key = {4, 5, 6};

  std::unique_ptr<SecureBoxKeyPair> member_key_pair =
      SecureBoxKeyPair::GenerateRandom();
  trusted_vault_pb::ListSecurityDomainMembersResponse members_response =
      MakeSecurityDomainMembers(
          {{
              .member_type = Member::MemberType::kPhysical,
              .security_domains = {security_domain()},
              .public_key = member_key_pair->public_key().ExportToBytes(),
              .key_and_version = last_key_and_version,
          }},
          /*next_page_token=*/std::nullopt);
  trusted_vault_pb::SharedMemberKey* newer_shared_key =
      members_response.mutable_security_domain_members(0)
          ->mutable_memberships(0)
          ->add_keys();
  newer_shared_key->set_epoch(last_key_and_version.version + 1);
  AssignBytesToProtoString(
      ComputeTrustedVaultWrappedKey(member_key_pair->public_key(), newer_key),
      newer_shared_key->mutable_wrapped_key());
  AssignBytesToProtoString(
      ComputeMemberProof(member_key_pair->public_key(), newer_key),
      newer_shared_key->mutable_member_proof());

  PendingListMembersCall list_call;
  ExpectListMembersForKeyRotation(&list_call);
  EXPECT_CALL(mock_security_domain_service_client(), RotateSharedKey).Times(0);

  base::test::TestFuture<TrustedVaultKeyRotationStatus, int> future;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->RotateSharedKey(CoreAccountInfo(), security_domain(),
                                    last_key_and_version, new_key,
                                    future.GetCallback());
  ASSERT_THAT(request, NotNull());

  EXPECT_FALSE(list_call.page_callback.Run(members_response));

  EXPECT_THAT(future.Get<0>(),
              Eq(TrustedVaultKeyRotationStatus::kLocalDataObsolete));
  EXPECT_THAT(future.Get<1>(), Eq(0));
}

TEST_P(TrustedVaultConnectionImplTest, RotateSharedKeyEmptyMemberKeys) {
  const TrustedVaultKeyAndVersion last_key_and_version(/*key=*/{1, 2, 3, 4},
                                                       /*version=*/200);
  const std::vector<uint8_t> new_key = {4, 5, 6};

  trusted_vault_pb::ListSecurityDomainMembersResponse members_response =
      MakeSecurityDomainMembers(
          {{
              .member_type = Member::MemberType::kPhysical,
              .security_domains = {security_domain()},
              .public_key = GenerateRandomPublicKey(),
              .key_and_version = last_key_and_version,
          }},
          /*next_page_token=*/std::nullopt);
  members_response.mutable_security_domain_members(0)
      ->mutable_memberships(0)
      ->clear_keys();

  PendingListMembersCall list_call;
  ExpectListMembersForKeyRotation(&list_call);
  EXPECT_CALL(mock_security_domain_service_client(), RotateSharedKey).Times(0);

  base::test::TestFuture<TrustedVaultKeyRotationStatus, int> future;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->RotateSharedKey(CoreAccountInfo(), security_domain(),
                                    last_key_and_version, new_key,
                                    future.GetCallback());
  ASSERT_THAT(request, NotNull());

  EXPECT_FALSE(list_call.page_callback.Run(members_response));

  EXPECT_THAT(future.Get<0>(),
              Eq(TrustedVaultKeyRotationStatus::kKeyProofsVerificationFailed));
  EXPECT_THAT(future.Get<1>(), Eq(0));
}

TEST_P(TrustedVaultConnectionImplTest, RotateSharedKeyErrors) {
  const TrustedVaultKeyAndVersion last_key_and_version(/*key=*/{1, 2, 3, 4},
                                                       /*version=*/200);
  const std::vector<uint8_t> new_key = {4, 5, 6};
  const trusted_vault_pb::ListSecurityDomainMembersResponse members_response =
      MakeSecurityDomainMembers(
          {{
              .member_type = Member::MemberType::kPhysical,
              .security_domains = {security_domain()},
              .public_key = GenerateRandomPublicKey(),
              .key_and_version = last_key_and_version,
          }},
          /*next_page_token=*/std::nullopt);

  struct ErrorCase {
    TrustedVaultRequest::HttpStatus http_status;
    TrustedVaultKeyRotationStatus expected_status;
  };
  constexpr ErrorCase kErrorCases[] = {
      {TrustedVaultRequest::HttpStatus::kNetworkError,
       TrustedVaultKeyRotationStatus::kNetworkError},
      {TrustedVaultRequest::HttpStatus::kBadRequest,
       TrustedVaultKeyRotationStatus::kMembershipMismatch},
      {TrustedVaultRequest::HttpStatus::kNotFound,
       TrustedVaultKeyRotationStatus::kEmptySecurityDomain},
      {TrustedVaultRequest::HttpStatus::kConflict,
       TrustedVaultKeyRotationStatus::kLocalDataObsolete},
      {TrustedVaultRequest::HttpStatus::kOtherError,
       TrustedVaultKeyRotationStatus::kOtherError},
      {TrustedVaultRequest::HttpStatus::kTransientAccessTokenFetchError,
       TrustedVaultKeyRotationStatus::kTransientAccessTokenFetchError},
      {TrustedVaultRequest::HttpStatus::kPersistentAccessTokenFetchError,
       TrustedVaultKeyRotationStatus::kPersistentAccessTokenFetchError},
      {TrustedVaultRequest::HttpStatus::
           kPrimaryAccountChangeAccessTokenFetchError,
       TrustedVaultKeyRotationStatus::
           kPrimaryAccountChangeAccessTokenFetchError},
  };

  for (const ErrorCase& error_case : kErrorCases) {
    SCOPED_TRACE(testing::Message()
                 << "http_status=" << static_cast<int>(error_case.http_status));
    PendingListMembersCall list_call;
    ExpectListMembersForKeyRotation(&list_call);
    PendingRotateSharedKeyCall rotate_call;
    ExpectRotateSharedKey(&rotate_call);

    base::HistogramTester histogram_tester;
    base::test::TestFuture<TrustedVaultKeyRotationStatus, int> future;
    std::unique_ptr<TrustedVaultConnection::Request> request =
        connection()->RotateSharedKey(CoreAccountInfo(), security_domain(),
                                      last_key_and_version, new_key,
                                      future.GetCallback());
    ASSERT_THAT(request, NotNull());

    EXPECT_TRUE(list_call.page_callback.Run(members_response));
    std::move(list_call.completion_callback)
        .Run(TrustedVaultRequest::HttpStatus::kSuccess);

    ASSERT_TRUE(rotate_call.callback);
    std::move(rotate_call.callback)
        .Run(base::unexpected(error_case.http_status));

    EXPECT_THAT(future.Get<0>(), Eq(error_case.expected_status));
    EXPECT_THAT(future.Get<1>(), Eq(0));
    histogram_tester.ExpectUniqueSample(
        "TrustedVault.KeyRotationStatus." + security_domain_name_uma(),
        error_case.expected_status, 1);
  }
}

TEST_P(TrustedVaultConnectionImplTest, RotateSharedKeyInvalidNewEpoch) {
  const TrustedVaultKeyAndVersion last_key_and_version(/*key=*/{1, 2, 3, 4},
                                                       /*version=*/200);
  const std::vector<uint8_t> new_key = {4, 5, 6};
  const trusted_vault_pb::ListSecurityDomainMembersResponse members_response =
      MakeSecurityDomainMembers(
          {{
              .member_type = Member::MemberType::kPhysical,
              .security_domains = {security_domain()},
              .public_key = GenerateRandomPublicKey(),
              .key_and_version = last_key_and_version,
          }},
          /*next_page_token=*/std::nullopt);

  for (int invalid_epoch : {0, last_key_and_version.version}) {
    PendingListMembersCall list_call;
    ExpectListMembersForKeyRotation(&list_call);
    PendingRotateSharedKeyCall rotate_call;
    ExpectRotateSharedKey(&rotate_call);

    base::test::TestFuture<TrustedVaultKeyRotationStatus, int> future;
    std::unique_ptr<TrustedVaultConnection::Request> request =
        connection()->RotateSharedKey(CoreAccountInfo(), security_domain(),
                                      last_key_and_version, new_key,
                                      future.GetCallback());
    ASSERT_THAT(request, NotNull());

    EXPECT_TRUE(list_call.page_callback.Run(members_response));
    std::move(list_call.completion_callback)
        .Run(TrustedVaultRequest::HttpStatus::kSuccess);

    trusted_vault_pb::RotateSharedKeyResponse response_proto;
    response_proto.set_new_epoch(invalid_epoch);
    ASSERT_TRUE(rotate_call.callback);
    std::move(rotate_call.callback).Run(response_proto);

    EXPECT_THAT(future.Get<0>(),
                Eq(TrustedVaultKeyRotationStatus::kOtherError));
    EXPECT_THAT(future.Get<1>(), Eq(0));
  }
}

TEST_P(TrustedVaultConnectionImplTest, RotateSharedKeyCancellation) {
  class DestructionTrackingRequest : public TrustedVaultConnection::Request {
   public:
    explicit DestructionTrackingRequest(bool* destroyed)
        : destroyed_(CHECK_DEREF(destroyed)) {}
    ~DestructionTrackingRequest() override { *destroyed_ = true; }

   private:
    const raw_ref<bool> destroyed_;
  };

  const TrustedVaultKeyAndVersion last_key_and_version(/*key=*/{1, 2, 3, 4},
                                                       /*version=*/200);
  const std::vector<uint8_t> new_key = {4, 5, 6};
  const trusted_vault_pb::ListSecurityDomainMembersResponse members_response =
      MakeSecurityDomainMembers(
          {{
              .member_type = Member::MemberType::kPhysical,
              .security_domains = {security_domain()},
              .public_key = GenerateRandomPublicKey(),
              .key_and_version = last_key_and_version,
          }},
          /*next_page_token=*/std::nullopt);

  base::HistogramTester histogram_tester;
  base::MockCallback<TrustedVaultConnection::RotateSharedKeyCallback> callback;
  EXPECT_CALL(callback, Run).Times(0);

  // 1. Cancel while ListSecurityDomainMembers is in flight.
  {
    bool list_request_destroyed = false;
    EXPECT_CALL(
        mock_security_domain_service_client(),
        ListSecurityDomainMembers(Eq(CoreAccountId()), Eq(security_domain()), _,
                                  Eq(true), _, _, _, _))
        .WillOnce(testing::WithoutArgs([&] {
          return std::make_unique<DestructionTrackingRequest>(
              &list_request_destroyed);
        }));

    std::unique_ptr<TrustedVaultConnection::Request> request =
        connection()->RotateSharedKey(CoreAccountInfo(), security_domain(),
                                      last_key_and_version, new_key,
                                      callback.Get());
    ASSERT_THAT(request, NotNull());
    EXPECT_FALSE(list_request_destroyed);
    request.reset();
    EXPECT_TRUE(list_request_destroyed);
  }
  testing::Mock::VerifyAndClearExpectations(
      &mock_security_domain_service_client());

  // 2. Cancel while RotateSharedKey is in flight.
  {
    PendingListMembersCall list_call;
    ExpectListMembersForKeyRotation(&list_call);

    bool rotate_request_destroyed = false;
    EXPECT_CALL(
        mock_security_domain_service_client(),
        RotateSharedKey(Eq(CoreAccountId()), Eq(security_domain()), _, _, _, _))
        .WillOnce(testing::WithoutArgs([&] {
          return std::make_unique<DestructionTrackingRequest>(
              &rotate_request_destroyed);
        }));

    std::unique_ptr<TrustedVaultConnection::Request> request =
        connection()->RotateSharedKey(CoreAccountInfo(), security_domain(),
                                      last_key_and_version, new_key,
                                      callback.Get());
    ASSERT_THAT(request, NotNull());
    EXPECT_TRUE(list_call.page_callback.Run(members_response));
    std::move(list_call.completion_callback)
        .Run(TrustedVaultRequest::HttpStatus::kSuccess);
    EXPECT_FALSE(rotate_request_destroyed);
    request.reset();
    EXPECT_TRUE(rotate_request_destroyed);
  }

  histogram_tester.ExpectTotalCount(
      "TrustedVault.KeyRotationStatus." + security_domain_name_uma(), 0);

  // 3. Destroying `request` synchronously inside the `RotateSharedKey` callback
  // (e.g. on synchronous access token fetch failure) must not cause UAF.
  {
    PendingListMembersCall list_call;
    ExpectListMembersForKeyRotation(&list_call);
    EXPECT_CALL(
        mock_security_domain_service_client(),
        RotateSharedKey(Eq(CoreAccountId()), Eq(security_domain()), _, _, _, _))
        .WillOnce([](const CoreAccountId&, SecurityDomainId,
                     const trusted_vault_pb::RotateSharedKeyRequest&,
                     base::TimeDelta,
                     TrustedVaultRequest::RecordFetchStatusCallback,
                     SecurityDomainServiceClient::RotateSharedKeyCallback
                         rotate_callback) {
          std::move(rotate_callback)
              .Run(base::unexpected(
                  TrustedVaultRequest::HttpStatus::
                      kPrimaryAccountChangeAccessTokenFetchError));
          return std::make_unique<TrustedVaultConnection::Request>();
        });

    std::unique_ptr<TrustedVaultConnection::Request> request;
    TrustedVaultKeyRotationStatus received_status =
        TrustedVaultKeyRotationStatus::kSuccess;
    request = connection()->RotateSharedKey(
        CoreAccountInfo(), security_domain(), last_key_and_version, new_key,
        base::BindLambdaForTesting(
            [&](TrustedVaultKeyRotationStatus status, int) {
              received_status = status;
              request.reset();
            }));
    ASSERT_THAT(request, NotNull());
    EXPECT_TRUE(list_call.page_callback.Run(members_response));
    std::move(list_call.completion_callback)
        .Run(TrustedVaultRequest::HttpStatus::kSuccess);
    EXPECT_EQ(received_status, TrustedVaultKeyRotationStatus::
                                   kPrimaryAccountChangeAccessTokenFetchError);
    EXPECT_EQ(request, nullptr);
  }
}

TEST_P(TrustedVaultConnectionImplTest, DownloadProductKeysSuccess) {
  constexpr char kProductName[] = "test_product";
  const std::vector<uint8_t> domain_key_1(32, 0x11);
  const std::vector<uint8_t> domain_key_2(16, 0x22);
  const std::vector<uint8_t> version_0_key(32, 0x33);
  const std::vector<uint8_t> product_key_epoch_7(32, 0x77);
  const std::vector<uint8_t> product_key_epoch_12(32, 0xcc);

  std::optional<std::vector<uint8_t>> wrapped_epoch_7 =
      WrapProductKey(domain_key_1, product_key_epoch_7);
  std::optional<std::vector<uint8_t>> wrapped_epoch_12 =
      WrapProductKey(domain_key_2, product_key_epoch_12);
  std::optional<std::vector<uint8_t>> wrapped_with_version_0_key =
      WrapProductKey(version_0_key, product_key_epoch_7);
  std::optional<std::vector<uint8_t>> wrapped_epoch_7_alt =
      WrapProductKey(domain_key_2, std::vector<uint8_t>(32, 0x99));
  ASSERT_TRUE(wrapped_epoch_7.has_value());
  ASSERT_TRUE(wrapped_epoch_12.has_value());
  ASSERT_TRUE(wrapped_with_version_0_key.has_value());
  ASSERT_TRUE(wrapped_epoch_7_alt.has_value());

  PendingListProductKeysCall pending_call;
  ExpectListProductKeys(&pending_call, kProductName);

  DownloadProductKeysFuture future;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->DownloadProductKeys(
          CoreAccountInfo(), kProductName,
          {TrustedVaultKeyAndVersion(version_0_key, /*version=*/0),
           TrustedVaultKeyAndVersion(domain_key_1, /*version=*/3),
           TrustedVaultKeyAndVersion(domain_key_2, /*version=*/5)},
          future.GetCallback());
  ASSERT_THAT(request, NotNull());

  base::HistogramTester histogram_tester;
  pending_call.record_fetch_status_callback.Run(net::HTTP_OK, net::OK);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.SecurityDomainServiceURLFetchResponse.ListProductKeys."
      "NoSecurityDomain",
      net::HTTP_OK, 1);

  trusted_vault_pb::ListProductKeysResponse response_proto;
  // Unrelated product should be ignored.
  auto* other_product = response_proto.add_wrapped_product_keys();
  other_product->set_product_name("other_product");
  AddWrappedProductKey(other_product, *wrapped_epoch_7, /*shared_key_epoch=*/3,
                       /*product_key_epoch=*/99);

  auto* target_product = response_proto.add_wrapped_product_keys();
  target_product->set_product_name(kProductName);
  // Out-of-order epochs (12 before 7), skippable historical/invalid entries,
  // and duplicate `product_key_epoch` entries (unknown epoch first, then valid
  // epoch 7, then a duplicate that should not overwrite the first unwrapped).
  AddWrappedProductKey(target_product, *wrapped_epoch_12, 5, 12);
  AddWrappedProductKey(target_product, *wrapped_epoch_7, 999, 5);
  AddWrappedProductKey(target_product,
                       base::as_byte_span(std::string_view("corrupted_bytes")),
                       3, 6);
  AddWrappedProductKey(target_product, *wrapped_epoch_7, 3, 0);
  AddWrappedProductKey(target_product, *wrapped_with_version_0_key, 0, 4);
  AddWrappedProductKey(target_product, *wrapped_epoch_7, 999, 7);
  AddWrappedProductKey(target_product, *wrapped_epoch_7, 3, 7);
  AddWrappedProductKey(target_product, *wrapped_epoch_7_alt, 5, 7);

  std::move(pending_call.callback).Run(response_proto);

  EXPECT_EQ(future.Get<0>(), TrustedVaultDownloadProductKeysStatus::kSuccess);
  const std::vector<ProductKeyAndVersion>& downloaded = future.Get<1>();
  ASSERT_THAT(downloaded, SizeIs(2));
  EXPECT_EQ(downloaded[0], ProductKeyAndVersion(product_key_epoch_7, 7));
  EXPECT_EQ(downloaded[1], ProductKeyAndVersion(product_key_epoch_12, 12));
}

TEST_P(TrustedVaultConnectionImplTest, DownloadProductKeysEmptyOnServer) {
  constexpr char kProductName[] = "test_product";
  const std::vector<uint8_t> domain_key(32, 0x11);
  std::optional<std::vector<uint8_t>> wrapped_key =
      WrapProductKey(domain_key, std::vector<uint8_t>(32, 0x77));
  ASSERT_TRUE(wrapped_key.has_value());

  // Both an empty response and a response containing only unrelated products
  // return `kSuccess` with an empty key list.
  for (bool include_other_product : {false, true}) {
    PendingListProductKeysCall pending_call;
    ExpectListProductKeys(&pending_call, kProductName);

    DownloadProductKeysFuture future;
    std::unique_ptr<TrustedVaultConnection::Request> request =
        connection()->DownloadProductKeys(
            CoreAccountInfo(), kProductName,
            {TrustedVaultKeyAndVersion(domain_key, /*version=*/3)},
            future.GetCallback());
    ASSERT_THAT(request, NotNull());

    trusted_vault_pb::ListProductKeysResponse response_proto;
    if (include_other_product) {
      auto* other_product = response_proto.add_wrapped_product_keys();
      other_product->set_product_name("other_product");
      AddWrappedProductKey(other_product, *wrapped_key, /*shared_key_epoch=*/3,
                           /*product_key_epoch=*/1);
    }

    std::move(pending_call.callback).Run(response_proto);

    EXPECT_EQ(future.Get<0>(), TrustedVaultDownloadProductKeysStatus::kSuccess);
    EXPECT_THAT(future.Get<1>(), IsEmpty());
  }
}

TEST_P(TrustedVaultConnectionImplTest, DownloadProductKeysUnwrapFailed) {
  constexpr char kProductName[] = "test_product";
  const std::vector<uint8_t> domain_key(32, 0x11);
  const std::vector<uint8_t> other_domain_key(32, 0x22);
  const std::vector<uint8_t> product_key(32, 0x77);
  std::optional<std::vector<uint8_t>> wrapped_with_known_key =
      WrapProductKey(domain_key, product_key);
  std::optional<std::vector<uint8_t>> wrapped_with_other_key =
      WrapProductKey(other_domain_key, product_key);
  ASSERT_TRUE(wrapped_with_known_key.has_value());
  ASSERT_TRUE(wrapped_with_other_key.has_value());

  // Unknown `shared_key_epoch` (99) and authentication failure with matching
  // epoch (3) both report `kKeyUnwrapFailed`.
  for (int shared_key_epoch : {99, 3}) {
    PendingListProductKeysCall pending_call;
    ExpectListProductKeys(&pending_call, kProductName);

    DownloadProductKeysFuture future;
    std::unique_ptr<TrustedVaultConnection::Request> request =
        connection()->DownloadProductKeys(
            CoreAccountInfo(), kProductName,
            {TrustedVaultKeyAndVersion(domain_key, /*version=*/3)},
            future.GetCallback());
    ASSERT_THAT(request, NotNull());

    trusted_vault_pb::ListProductKeysResponse response_proto;
    auto* target_product = response_proto.add_wrapped_product_keys();
    target_product->set_product_name(kProductName);
    AddWrappedProductKey(target_product, *wrapped_with_other_key,
                         shared_key_epoch, /*product_key_epoch=*/1);

    std::move(pending_call.callback).Run(response_proto);

    EXPECT_EQ(future.Get<0>(),
              TrustedVaultDownloadProductKeysStatus::kKeyUnwrapFailed);
    EXPECT_THAT(future.Get<1>(), IsEmpty());
  }

  // Older epoch 1 unwraps, but newer epoch 2 was wrapped with an unknown
  // `shared_key_epoch` (stale local domain keys) -> `kKeyUnwrapFailed`.
  PendingListProductKeysCall pending_call;
  ExpectListProductKeys(&pending_call, kProductName);

  DownloadProductKeysFuture future;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->DownloadProductKeys(
          CoreAccountInfo(), kProductName,
          {TrustedVaultKeyAndVersion(domain_key, /*version=*/3)},
          future.GetCallback());
  ASSERT_THAT(request, NotNull());

  trusted_vault_pb::ListProductKeysResponse response_proto;
  auto* target_product = response_proto.add_wrapped_product_keys();
  target_product->set_product_name(kProductName);
  AddWrappedProductKey(target_product, *wrapped_with_known_key, 3, 1);
  AddWrappedProductKey(target_product, *wrapped_with_other_key, 5, 2);

  std::move(pending_call.callback).Run(response_proto);

  EXPECT_EQ(future.Get<0>(),
            TrustedVaultDownloadProductKeysStatus::kKeyUnwrapFailed);
  EXPECT_THAT(future.Get<1>(), IsEmpty());
}

TEST_P(TrustedVaultConnectionImplTest, DownloadProductKeysMalformedEpochsOnly) {
  constexpr char kProductName[] = "test_product";
  const std::vector<uint8_t> domain_key(32, 0x11);
  std::optional<std::vector<uint8_t>> wrapped_key =
      WrapProductKey(domain_key, std::vector<uint8_t>(32, 0x77));
  ASSERT_TRUE(wrapped_key.has_value());

  PendingListProductKeysCall pending_call;
  ExpectListProductKeys(&pending_call, kProductName);

  DownloadProductKeysFuture future;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->DownloadProductKeys(
          CoreAccountInfo(), kProductName,
          {TrustedVaultKeyAndVersion(domain_key, /*version=*/3)},
          future.GetCallback());
  ASSERT_THAT(request, NotNull());

  trusted_vault_pb::ListProductKeysResponse response_proto;
  auto* target_product = response_proto.add_wrapped_product_keys();
  target_product->set_product_name(kProductName);
  AddWrappedProductKey(target_product, *wrapped_key, 3, 0);
  AddWrappedProductKey(target_product, *wrapped_key, 3, -1);

  std::move(pending_call.callback).Run(response_proto);

  EXPECT_EQ(future.Get<0>(),
            TrustedVaultDownloadProductKeysStatus::kOtherError);
  EXPECT_THAT(future.Get<1>(), IsEmpty());
}

TEST_P(TrustedVaultConnectionImplTest, DownloadProductKeysErrors) {
  constexpr char kProductName[] = "test_product";
  struct ErrorCase {
    TrustedVaultRequest::HttpStatus http_status;
    TrustedVaultDownloadProductKeysStatus expected_status;
  };
  constexpr ErrorCase kErrorCases[] = {
      {TrustedVaultRequest::HttpStatus::kNetworkError,
       TrustedVaultDownloadProductKeysStatus::kNetworkError},
      {TrustedVaultRequest::HttpStatus::kTransientAccessTokenFetchError,
       TrustedVaultDownloadProductKeysStatus::kTransientAccessTokenFetchError},
      {TrustedVaultRequest::HttpStatus::kPersistentAccessTokenFetchError,
       TrustedVaultDownloadProductKeysStatus::kPersistentAccessTokenFetchError},
      {TrustedVaultRequest::HttpStatus::
           kPrimaryAccountChangeAccessTokenFetchError,
       TrustedVaultDownloadProductKeysStatus::
           kPrimaryAccountChangeAccessTokenFetchError},
      {TrustedVaultRequest::HttpStatus::kBadRequest,
       TrustedVaultDownloadProductKeysStatus::kOtherError},
      {TrustedVaultRequest::HttpStatus::kNotFound,
       TrustedVaultDownloadProductKeysStatus::kOtherError},
      {TrustedVaultRequest::HttpStatus::kConflict,
       TrustedVaultDownloadProductKeysStatus::kOtherError},
      {TrustedVaultRequest::HttpStatus::kOtherError,
       TrustedVaultDownloadProductKeysStatus::kOtherError},
  };

  for (const ErrorCase& error_case : kErrorCases) {
    SCOPED_TRACE(testing::Message()
                 << "http_status=" << static_cast<int>(error_case.http_status));
    PendingListProductKeysCall pending_call;
    ExpectListProductKeys(&pending_call, kProductName);

    DownloadProductKeysFuture future;
    std::unique_ptr<TrustedVaultConnection::Request> request =
        connection()->DownloadProductKeys(CoreAccountInfo(), kProductName, {},
                                          future.GetCallback());
    ASSERT_THAT(request, NotNull());
    std::move(pending_call.callback)
        .Run(base::unexpected(error_case.http_status));

    EXPECT_EQ(future.Get<0>(), error_case.expected_status);
    EXPECT_THAT(future.Get<1>(), IsEmpty());
  }
}

TEST_P(TrustedVaultConnectionImplTest, UploadProductKeySuccess) {
  constexpr char kProductName[] = "test_product";
  const TrustedVaultKeyAndVersion wrapping_domain_key(
      /*key=*/std::vector<uint8_t>(32, 0x33), /*version=*/5);
  const std::vector<uint8_t> product_key(32, 0xaa);

  PendingStoreProductKeyCall pending_call;
  ExpectStoreProductKey(&pending_call);

  UploadProductKeyFuture future;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->UploadProductKey(CoreAccountInfo(), kProductName,
                                     wrapping_domain_key, product_key,
                                     future.GetCallback());
  ASSERT_THAT(request, NotNull());

  EXPECT_EQ(pending_call.request.product_name(), kProductName);
  EXPECT_EQ(pending_call.request.shared_key_epoch(), 5);
  EXPECT_EQ(UnwrapProductKey(
                wrapping_domain_key.key,
                base::as_byte_span(
                    pending_call.request.wrapped_product_key_material())),
            product_key);

  base::HistogramTester histogram_tester;
  pending_call.record_fetch_status_callback.Run(net::HTTP_OK, net::OK);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.SecurityDomainServiceURLFetchResponse.StoreProductKey."
      "NoSecurityDomain",
      net::HTTP_OK, 1);

  trusted_vault_pb::StoreProductKeyResponse response_proto;
  response_proto.set_new_product_key_epoch(4);
  std::move(pending_call.callback).Run(response_proto);

  EXPECT_EQ(future.Get<0>(), TrustedVaultUploadProductKeyStatus::kSuccess);
  EXPECT_EQ(future.Get<1>(), ProductKeyAndVersion(product_key, 4));
}

TEST_P(TrustedVaultConnectionImplTest, UploadProductKeyErrors) {
  constexpr char kProductName[] = "test_product";
  const TrustedVaultKeyAndVersion wrapping_domain_key(
      /*key=*/std::vector<uint8_t>(32, 0x33), /*version=*/5);
  const std::vector<uint8_t> product_key(32, 0xaa);

  struct ErrorCase {
    TrustedVaultRequest::HttpStatus http_status;
    TrustedVaultUploadProductKeyStatus expected_status;
  };
  constexpr ErrorCase kErrorCases[] = {
      {TrustedVaultRequest::HttpStatus::kBadRequest,
       TrustedVaultUploadProductKeyStatus::kPreconditionFailed},
      {TrustedVaultRequest::HttpStatus::kNetworkError,
       TrustedVaultUploadProductKeyStatus::kNetworkError},
      {TrustedVaultRequest::HttpStatus::kTransientAccessTokenFetchError,
       TrustedVaultUploadProductKeyStatus::kTransientAccessTokenFetchError},
      {TrustedVaultRequest::HttpStatus::kPersistentAccessTokenFetchError,
       TrustedVaultUploadProductKeyStatus::kPersistentAccessTokenFetchError},
      {TrustedVaultRequest::HttpStatus::
           kPrimaryAccountChangeAccessTokenFetchError,
       TrustedVaultUploadProductKeyStatus::
           kPrimaryAccountChangeAccessTokenFetchError},
      {TrustedVaultRequest::HttpStatus::kNotFound,
       TrustedVaultUploadProductKeyStatus::kOtherError},
      {TrustedVaultRequest::HttpStatus::kConflict,
       TrustedVaultUploadProductKeyStatus::kOtherError},
      {TrustedVaultRequest::HttpStatus::kOtherError,
       TrustedVaultUploadProductKeyStatus::kOtherError},
  };

  for (const ErrorCase& error_case : kErrorCases) {
    SCOPED_TRACE(testing::Message()
                 << "http_status=" << static_cast<int>(error_case.http_status));
    PendingStoreProductKeyCall pending_call;
    ExpectStoreProductKey(&pending_call);

    UploadProductKeyFuture future;
    std::unique_ptr<TrustedVaultConnection::Request> request =
        connection()->UploadProductKey(CoreAccountInfo(), kProductName,
                                       wrapping_domain_key, product_key,
                                       future.GetCallback());
    ASSERT_THAT(request, NotNull());
    std::move(pending_call.callback)
        .Run(base::unexpected(error_case.http_status));

    EXPECT_EQ(future.Get<0>(), error_case.expected_status);
    EXPECT_EQ(future.Get<1>(), std::nullopt);
  }

  // Non-positive `new_product_key_epoch` should fail with `kOtherError`.
  PendingStoreProductKeyCall pending_call;
  ExpectStoreProductKey(&pending_call);

  UploadProductKeyFuture future;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->UploadProductKey(CoreAccountInfo(), kProductName,
                                     wrapping_domain_key, product_key,
                                     future.GetCallback());
  ASSERT_THAT(request, NotNull());
  trusted_vault_pb::StoreProductKeyResponse response_proto;
  response_proto.set_new_product_key_epoch(0);
  std::move(pending_call.callback).Run(response_proto);

  EXPECT_EQ(future.Get<0>(), TrustedVaultUploadProductKeyStatus::kOtherError);
  EXPECT_EQ(future.Get<1>(), std::nullopt);
}

TEST_P(TrustedVaultConnectionImplTest, UploadProductKeyInvalidLocalInputs) {
  constexpr char kProductName[] = "test_product";
  const TrustedVaultKeyAndVersion constant_domain_key(
      /*key=*/GetConstantTrustedVaultKey(), /*version=*/1);
  const std::vector<uint8_t> product_key(32, 0xaa);

  // Wrapping failure must not hit the network and invokes callback
  // asynchronously with `kOtherError`.
  EXPECT_CALL(mock_security_domain_service_client(), StoreProductKey).Times(0);

  UploadProductKeyFuture future;
  std::unique_ptr<TrustedVaultConnection::Request> request =
      connection()->UploadProductKey(CoreAccountInfo(), kProductName,
                                     constant_domain_key, product_key,
                                     future.GetCallback());
  ASSERT_THAT(request, NotNull());
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(future.Get<0>(), TrustedVaultUploadProductKeyStatus::kOtherError);
  EXPECT_EQ(future.Get<1>(), std::nullopt);

  // Destroying the returned request before the posted task runs cancels it.
  base::MockCallback<TrustedVaultConnection::UploadProductKeyCallback>
      cancelled_callback;
  EXPECT_CALL(cancelled_callback, Run).Times(0);
  request = connection()->UploadProductKey(CoreAccountInfo(), kProductName,
                                           constant_domain_key, product_key,
                                           cancelled_callback.Get());
  ASSERT_THAT(request, NotNull());
  request.reset();
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

}  // namespace

}  // namespace trusted_vault
