// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/test/fake_security_domains_server.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base64url.h"
#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "base/test/bind.h"
#include "components/trusted_vault/proto/vault.pb.h"
#include "components/trusted_vault/proto_string_bytes_conversion.h"
#include "components/trusted_vault/securebox.h"
#include "components/trusted_vault/standalone_trusted_vault_server_constants.h"
#include "components/trusted_vault/trusted_vault_crypto.h"
#include "components/trusted_vault/trusted_vault_key_and_version.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "net/base/url_util.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace trusted_vault {
namespace {

using testing::ElementsAre;
using testing::HasSubstr;
using testing::IsEmpty;
using testing::Optional;
using testing::Property;
using testing::UnorderedElementsAre;

constexpr char kBaseUrl[] = "http://trusted-vault.test/";

class ResponseExtractor : public net::test_server::HttpResponseDelegate {
 public:
  ResponseExtractor() = default;
  ResponseExtractor(const ResponseExtractor&) = delete;
  ResponseExtractor& operator=(const ResponseExtractor&) = delete;
  ~ResponseExtractor() override = default;

  // net::test_server::HttpResponseDelegate:
  void AddResponse(
      std::unique_ptr<net::test_server::HttpResponse> response) override {
    response_ = std::move(response);
  }

  void SendResponseHeaders(net::HttpStatusCode status,
                           std::string_view status_reason,
                           const base::StringPairs& headers) override {
    status_ = status;
  }

  void SendRawResponseHeaders(std::string_view headers) override {}

  void SendContents(std::string_view contents,
                    base::OnceClosure callback) override {
    content_.append(contents);
    std::move(callback).Run();
  }

  void FinishResponse() override {}

  void SendTrailersAndFinish(const base::StringPairs& trailers) override {
    ADD_FAILURE() << "Unexpected SendTrailersAndFinish() call.";
  }

  void SendContentsAndFinish(std::string_view contents) override {
    content_.append(contents);
  }

  void SendHeadersContentAndFinish(net::HttpStatusCode status,
                                   std::string_view status_reason,
                                   const base::StringPairs& headers,
                                   std::string_view contents) override {
    status_ = status;
    content_.append(contents);
  }

  base::WeakPtr<HttpResponseDelegate> AsWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  std::optional<net::HttpStatusCode> status() const { return status_; }
  const std::string& content() const { return content_; }

 private:
  std::unique_ptr<net::test_server::HttpResponse> response_;
  std::optional<net::HttpStatusCode> status_;
  std::string content_;
  base::WeakPtrFactory<ResponseExtractor> weak_ptr_factory_{this};
};

struct ExtractedResponse {
  std::optional<net::HttpStatusCode> status;
  std::string content;
};

std::string MakeMemberName(base::span<const uint8_t> public_key_bytes) {
  return base::StrCat(
      {kSecurityDomainMemberNamePrefix,
       base::Base64UrlEncode(public_key_bytes,
                             base::Base64UrlEncodePolicy::OMIT_PADDING)});
}

std::string MakeMemberName(const SecureBoxPublicKey& public_key) {
  return MakeMemberName(public_key.ExportToBytes());
}

trusted_vault_pb::JoinSecurityDomainsRequest MakeJoinRequest(
    SecurityDomainId security_domain,
    const SecureBoxPublicKey& public_key,
    trusted_vault_pb::SecurityDomainMember::MemberType member_type,
    base::span<const TrustedVaultKeyAndVersion> keys) {
  trusted_vault_pb::JoinSecurityDomainsRequest request;
  request.mutable_security_domain()->set_name(
      GetSecurityDomainPath(security_domain));
  trusted_vault_pb::SecurityDomainMember* member =
      request.mutable_security_domain_member();
  const std::vector<uint8_t> public_key_bytes = public_key.ExportToBytes();
  member->set_name(MakeMemberName(public_key_bytes));
  AssignBytesToProtoString(public_key_bytes, member->mutable_public_key());
  member->set_member_type(member_type);
  for (const TrustedVaultKeyAndVersion& key_and_version : keys) {
    trusted_vault_pb::SharedMemberKey* shared_key =
        request.add_shared_member_key();
    shared_key->set_epoch(key_and_version.version);
    AssignBytesToProtoString(
        ComputeTrustedVaultWrappedKey(public_key, key_and_version.key),
        shared_key->mutable_wrapped_key());
    AssignBytesToProtoString(
        ComputeMemberProof(public_key, key_and_version.key),
        shared_key->mutable_member_proof());
  }
  return request;
}

trusted_vault_pb::RotateSharedKeyRequest MakeRotateRequest(
    SecurityDomainId security_domain,
    int base_epoch,
    const std::vector<uint8_t>& prev_key,
    const std::vector<uint8_t>& new_key,
    base::span<const SecureBoxPublicKey* const> member_public_keys) {
  trusted_vault_pb::RotateSharedKeyRequest request;
  request.set_security_domain(GetSecurityDomainPath(security_domain));
  request.set_base_epoch(base_epoch);
  AssignBytesToProtoString(ComputeRotationProof(new_key, prev_key),
                           request.mutable_rotation_proof());
  for (const SecureBoxPublicKey* public_key : member_public_keys) {
    trusted_vault_pb::RotatedSharedMemberKey* rotated_key =
        request.add_rotated_shared_member_keys();
    rotated_key->set_security_domain_member(MakeMemberName(*public_key));
    AssignBytesToProtoString(
        ComputeTrustedVaultWrappedKey(*public_key, new_key),
        rotated_key->mutable_wrapped_key());
    AssignBytesToProtoString(ComputeMemberProof(*public_key, new_key),
                             rotated_key->mutable_member_proof());
  }
  return request;
}

class FakeSecurityDomainsServerTest : public testing::Test {
 public:
  FakeSecurityDomainsServerTest()
      : server_(GURL(kBaseUrl)),
        server_url_(FakeSecurityDomainsServer::GetServerURL(GURL(kBaseUrl))) {}

 protected:
  ExtractedResponse SendRequest(const GURL& url,
                                net::test_server::HttpMethod method,
                                std::string content = std::string()) {
    net::test_server::HttpRequest request;
    request.base_url = url.GetWithEmptyPath();
    request.relative_url = url.PathForRequest();
    request.method = method;
    request.content = std::move(content);

    std::unique_ptr<net::test_server::HttpResponse> response =
        server_.HandleRequest(request);
    if (!response) {
      ADD_FAILURE() << "Server did not handle request for " << url;
      return ExtractedResponse{};
    }

    ResponseExtractor extractor;
    response->SendResponse(extractor.AsWeakPtr());
    if (!extractor.status().has_value()) {
      ADD_FAILURE() << "Server response missing HTTP status for " << url;
      return ExtractedResponse{};
    }
    return ExtractedResponse{.status = *extractor.status(),
                             .content = extractor.content()};
  }

  ExtractedResponse JoinDomain(
      SecurityDomainId security_domain,
      const trusted_vault_pb::JoinSecurityDomainsRequest& request) {
    return SendRequest(
        GetFullJoinSecurityDomainsURLForTesting(server_url_, security_domain),
        net::test_server::METHOD_POST, request.SerializeAsString());
  }

  ExtractedResponse RotateSharedKey(
      SecurityDomainId security_domain,
      const trusted_vault_pb::RotateSharedKeyRequest& request) {
    return SendRequest(
        GetFullRotateSharedKeyURLForTesting(server_url_, security_domain),
        net::test_server::METHOD_POST, request.SerializeAsString());
  }

  FakeSecurityDomainsServer server_;
  const GURL server_url_;
};

TEST_F(FakeSecurityDomainsServerTest,
       StartsEmptyAndPreEnrollsOnConstantKeyJoin) {
  EXPECT_EQ(server_.GetCurrentEpoch(SecurityDomainId::kChromeSync), 0);
  EXPECT_EQ(server_.GetMemberCount(SecurityDomainId::kChromeSync), 0u);
  EXPECT_FALSE(server_.VerifyCryptographicProofs(
      SecurityDomainId::kChromeSync, {GetConstantTrustedVaultKey()}));

  std::unique_ptr<SecureBoxKeyPair> member_key_pair =
      SecureBoxKeyPair::GenerateRandom();
  const ExtractedResponse response = JoinDomain(
      SecurityDomainId::kChromeSync,
      MakeJoinRequest(
          SecurityDomainId::kChromeSync, member_key_pair->public_key(),
          trusted_vault_pb::SecurityDomainMember::MEMBER_TYPE_PHYSICAL_DEVICE,
          {{TrustedVaultKeyAndVersion(GetConstantTrustedVaultKey(),
                                      kUnknownConstantKeyVersion)}}));
  ASSERT_EQ(response.status, net::HTTP_OK);

  trusted_vault_pb::JoinSecurityDomainsResponse response_pb;
  ASSERT_TRUE(response_pb.ParseFromString(response.content));
  const int assigned_epoch = response_pb.security_domain().current_epoch();
  EXPECT_GT(assigned_epoch, 0);
  EXPECT_EQ(server_.GetCurrentEpoch(SecurityDomainId::kChromeSync),
            assigned_epoch);
  EXPECT_EQ(server_.GetMemberCount(SecurityDomainId::kChromeSync), 1u);
  EXPECT_TRUE(server_.VerifyCryptographicProofs(
      SecurityDomainId::kChromeSync, {GetConstantTrustedVaultKey()}));
  EXPECT_THAT(server_.UnwrapKeysForMember(SecurityDomainId::kChromeSync,
                                          *member_key_pair),
              Optional(ElementsAre(GetConstantTrustedVaultKey())));

  // A second member can pre-enroll with `kUnknownConstantKeyVersion` while the
  // domain is in `kPreEnrolled`.
  std::unique_ptr<SecureBoxKeyPair> second_member =
      SecureBoxKeyPair::GenerateRandom();
  EXPECT_EQ(
      JoinDomain(SecurityDomainId::kChromeSync,
                 MakeJoinRequest(
                     SecurityDomainId::kChromeSync, second_member->public_key(),
                     trusted_vault_pb::SecurityDomainMember::
                         MEMBER_TYPE_PHYSICAL_DEVICE,
                     {{TrustedVaultKeyAndVersion(GetConstantTrustedVaultKey(),
                                                 kUnknownConstantKeyVersion)}}))
          .status,
      net::HTTP_OK);
  EXPECT_EQ(server_.GetMemberCount(SecurityDomainId::kChromeSync), 2u);
  EXPECT_TRUE(server_.VerifyCryptographicProofs(
      SecurityDomainId::kChromeSync, {GetConstantTrustedVaultKey()}));
  EXPECT_FALSE(server_.ReceivedInvalidRequest());
}

TEST_F(FakeSecurityDomainsServerTest,
       CreatesEnrolledDomainOnNonConstantKeyFirstJoin) {
  const std::vector<uint8_t> kNonConstantKey = {1, 2, 3, 4};
  std::unique_ptr<SecureBoxKeyPair> member_key_pair =
      SecureBoxKeyPair::GenerateRandom();

  ASSERT_EQ(JoinDomain(SecurityDomainId::kChromeSync,
                       MakeJoinRequest(
                           SecurityDomainId::kChromeSync,
                           member_key_pair->public_key(),
                           trusted_vault_pb::SecurityDomainMember::
                               MEMBER_TYPE_PHYSICAL_DEVICE,
                           {{TrustedVaultKeyAndVersion(
                               kNonConstantKey, kUnknownConstantKeyVersion)}}))
                .status,
            net::HTTP_OK);
  EXPECT_GT(server_.GetCurrentEpoch(SecurityDomainId::kChromeSync), 0);
  EXPECT_TRUE(server_.VerifyCryptographicProofs(SecurityDomainId::kChromeSync,
                                                {kNonConstantKey}));

  // Because the domain is now `kEnrolled`, joining with
  // `kUnknownConstantKeyVersion` is rejected.
  std::unique_ptr<SecureBoxKeyPair> second_member =
      SecureBoxKeyPair::GenerateRandom();
  EXPECT_EQ(
      JoinDomain(SecurityDomainId::kChromeSync,
                 MakeJoinRequest(
                     SecurityDomainId::kChromeSync, second_member->public_key(),
                     trusted_vault_pb::SecurityDomainMember::
                         MEMBER_TYPE_PHYSICAL_DEVICE,
                     {{TrustedVaultKeyAndVersion(GetConstantTrustedVaultKey(),
                                                 kUnknownConstantKeyVersion)}}))
          .status,
      net::HTTP_BAD_REQUEST);

  // Like the real server, pre-enrollment is domain-agnostic: any domain joined
  // with the constant key enters `kPreEnrolled` and allows subsequent
  // `kUnknownConstantKeyVersion` constant-key joins.
  ASSERT_EQ(
      JoinDomain(SecurityDomainId::kPasskeys,
                 MakeJoinRequest(
                     SecurityDomainId::kPasskeys, member_key_pair->public_key(),
                     trusted_vault_pb::SecurityDomainMember::
                         MEMBER_TYPE_PHYSICAL_DEVICE,
                     {{TrustedVaultKeyAndVersion(GetConstantTrustedVaultKey(),
                                                 kUnknownConstantKeyVersion)}}))
          .status,
      net::HTTP_OK);
  EXPECT_TRUE(server_.VerifyCryptographicProofs(
      SecurityDomainId::kPasskeys, {GetConstantTrustedVaultKey()}));
  EXPECT_EQ(
      JoinDomain(SecurityDomainId::kPasskeys,
                 MakeJoinRequest(
                     SecurityDomainId::kPasskeys, second_member->public_key(),
                     trusted_vault_pb::SecurityDomainMember::
                         MEMBER_TYPE_PHYSICAL_DEVICE,
                     {{TrustedVaultKeyAndVersion(GetConstantTrustedVaultKey(),
                                                 kUnknownConstantKeyVersion)}}))
          .status,
      net::HTTP_OK);
  EXPECT_TRUE(server_.VerifyCryptographicProofs(
      SecurityDomainId::kPasskeys, {GetConstantTrustedVaultKey()}));
  EXPECT_FALSE(server_.ReceivedInvalidRequest());
}

TEST_F(FakeSecurityDomainsServerTest, ResetDomainToStateSupportsPreEnrolled) {
  server_.ResetDomainToState(SecurityDomainId::kChromeSync,
                             {GetConstantTrustedVaultKey()},
                             /*last_key_version=*/42);
  EXPECT_EQ(server_.GetCurrentEpoch(SecurityDomainId::kChromeSync), 42);
  EXPECT_TRUE(server_.VerifyCryptographicProofs(
      SecurityDomainId::kChromeSync, {GetConstantTrustedVaultKey()}));

  std::unique_ptr<SecureBoxKeyPair> member = SecureBoxKeyPair::GenerateRandom();
  EXPECT_EQ(
      JoinDomain(SecurityDomainId::kChromeSync,
                 MakeJoinRequest(
                     SecurityDomainId::kChromeSync, member->public_key(),
                     trusted_vault_pb::SecurityDomainMember::
                         MEMBER_TYPE_PHYSICAL_DEVICE,
                     {{TrustedVaultKeyAndVersion(GetConstantTrustedVaultKey(),
                                                 kUnknownConstantKeyVersion)}}))
          .status,
      net::HTTP_OK);
  EXPECT_EQ(server_.GetCurrentEpoch(SecurityDomainId::kChromeSync), 42);
  EXPECT_TRUE(server_.VerifyCryptographicProofs(
      SecurityDomainId::kChromeSync, {GetConstantTrustedVaultKey()}));
  EXPECT_FALSE(server_.ReceivedInvalidRequest());
}

TEST_F(FakeSecurityDomainsServerTest,
       RejectsInvalidJoinRequestsOnEmptyAndPreEnrolledDomains) {
  const std::vector<uint8_t> kKey1 = {1, 1, 1, 1};
  const std::vector<uint8_t> kKey2 = {2, 2, 2, 2};
  std::unique_ptr<SecureBoxKeyPair> member1 =
      SecureBoxKeyPair::GenerateRandom();

  // Empty domain rejects non-zero epoch and multi-key joins.
  EXPECT_EQ(JoinDomain(SecurityDomainId::kChromeSync,
                       MakeJoinRequest(
                           SecurityDomainId::kChromeSync, member1->public_key(),
                           trusted_vault_pb::SecurityDomainMember::
                               MEMBER_TYPE_PHYSICAL_DEVICE,
                           {{TrustedVaultKeyAndVersion(kKey1, 10)}}))
                .status,
            net::HTTP_BAD_REQUEST);
  EXPECT_EQ(
      JoinDomain(
          SecurityDomainId::kChromeSync,
          MakeJoinRequest(
              SecurityDomainId::kChromeSync, member1->public_key(),
              trusted_vault_pb::SecurityDomainMember::
                  MEMBER_TYPE_PHYSICAL_DEVICE,
              {{TrustedVaultKeyAndVersion(kKey1, kUnknownConstantKeyVersion),
                TrustedVaultKeyAndVersion(kKey2, kUnknownConstantKeyVersion)}}))
          .status,
      net::HTTP_BAD_REQUEST);

  // Pre-enrolled domain rejects a join with a non-constant key or a wrong
  // non-zero epoch.
  ASSERT_EQ(
      JoinDomain(SecurityDomainId::kChromeSync,
                 MakeJoinRequest(
                     SecurityDomainId::kChromeSync, member1->public_key(),
                     trusted_vault_pb::SecurityDomainMember::
                         MEMBER_TYPE_PHYSICAL_DEVICE,
                     {{TrustedVaultKeyAndVersion(GetConstantTrustedVaultKey(),
                                                 kUnknownConstantKeyVersion)}}))
          .status,
      net::HTTP_OK);
  std::unique_ptr<SecureBoxKeyPair> member2 =
      SecureBoxKeyPair::GenerateRandom();
  EXPECT_EQ(
      JoinDomain(
          SecurityDomainId::kChromeSync,
          MakeJoinRequest(
              SecurityDomainId::kChromeSync, member2->public_key(),
              trusted_vault_pb::SecurityDomainMember::
                  MEMBER_TYPE_PHYSICAL_DEVICE,
              {{TrustedVaultKeyAndVersion(kKey1, kUnknownConstantKeyVersion)}}))
          .status,
      net::HTTP_BAD_REQUEST);
  const int pre_enrolled_epoch =
      server_.GetCurrentEpoch(SecurityDomainId::kChromeSync);
  EXPECT_EQ(
      JoinDomain(SecurityDomainId::kChromeSync,
                 MakeJoinRequest(
                     SecurityDomainId::kChromeSync, member2->public_key(),
                     trusted_vault_pb::SecurityDomainMember::
                         MEMBER_TYPE_PHYSICAL_DEVICE,
                     {{TrustedVaultKeyAndVersion(GetConstantTrustedVaultKey(),
                                                 pre_enrolled_epoch + 1)}}))
          .status,
      net::HTTP_BAD_REQUEST);

  // Duplicate member returns `HTTP_CONFLICT` with `already_exists_response`
  // carrying the current security domain epoch.
  const ExtractedResponse duplicate_response = JoinDomain(
      SecurityDomainId::kChromeSync,
      MakeJoinRequest(
          SecurityDomainId::kChromeSync, member1->public_key(),
          trusted_vault_pb::SecurityDomainMember::MEMBER_TYPE_PHYSICAL_DEVICE,
          {{TrustedVaultKeyAndVersion(GetConstantTrustedVaultKey(),
                                      kUnknownConstantKeyVersion)}}));
  ASSERT_EQ(duplicate_response.status, net::HTTP_CONFLICT);
  trusted_vault_pb::RPCStatus rpc_status;
  ASSERT_TRUE(rpc_status.ParseFromString(duplicate_response.content));
  ASSERT_EQ(rpc_status.details_size(), 1);
  EXPECT_EQ(rpc_status.details(0).type_url(),
            kJoinSecurityDomainsErrorDetailTypeURL);
  trusted_vault_pb::JoinSecurityDomainsErrorDetail error_detail;
  ASSERT_TRUE(error_detail.ParseFromString(rpc_status.details(0).value()));
  EXPECT_EQ(error_detail.already_exists_response().security_domain().name(),
            GetSecurityDomainPath(SecurityDomainId::kChromeSync));
  EXPECT_EQ(
      error_detail.already_exists_response().security_domain().current_epoch(),
      pre_enrolled_epoch);
  EXPECT_FALSE(server_.ReceivedInvalidRequest());
}

TEST_F(FakeSecurityDomainsServerTest,
       RejectsInvalidJoinRequestsOnEnrolledDomainAndConflictingMemberType) {
  const std::vector<uint8_t> kKey1 = {1, 1, 1, 1};
  const std::vector<uint8_t> kKey2 = {2, 2, 2, 2};
  std::unique_ptr<SecureBoxKeyPair> member = SecureBoxKeyPair::GenerateRandom();

  // Enrolled domain with 2 keys rejects wrong key count and non-consecutive
  // epochs, and accepts consecutive epochs ending at `last_key_version`.
  server_.ResetDomainToState(SecurityDomainId::kChromeSync, {kKey1, kKey2},
                             /*last_key_version=*/5);
  EXPECT_EQ(JoinDomain(SecurityDomainId::kChromeSync,
                       MakeJoinRequest(SecurityDomainId::kChromeSync,
                                       member->public_key(),
                                       trusted_vault_pb::SecurityDomainMember::
                                           MEMBER_TYPE_PHYSICAL_DEVICE,
                                       {{TrustedVaultKeyAndVersion(kKey2, 5)}}))
                .status,
            net::HTTP_BAD_REQUEST);
  EXPECT_EQ(JoinDomain(SecurityDomainId::kChromeSync,
                       MakeJoinRequest(SecurityDomainId::kChromeSync,
                                       member->public_key(),
                                       trusted_vault_pb::SecurityDomainMember::
                                           MEMBER_TYPE_PHYSICAL_DEVICE,
                                       {{TrustedVaultKeyAndVersion(kKey1, 3),
                                         TrustedVaultKeyAndVersion(kKey2, 5)}}))
                .status,
            net::HTTP_BAD_REQUEST);
  EXPECT_EQ(JoinDomain(SecurityDomainId::kChromeSync,
                       MakeJoinRequest(SecurityDomainId::kChromeSync,
                                       member->public_key(),
                                       trusted_vault_pb::SecurityDomainMember::
                                           MEMBER_TYPE_PHYSICAL_DEVICE,
                                       {{TrustedVaultKeyAndVersion(kKey1, 4),
                                         TrustedVaultKeyAndVersion(kKey2, 5)}}))
                .status,
            net::HTTP_OK);
  EXPECT_FALSE(server_.ReceivedInvalidRequest());

  // Joining a second domain with the same public key but a conflicting member
  // type flags an invalid request.
  server_.ResetDomainToState(SecurityDomainId::kPasskeys, {kKey1},
                             /*last_key_version=*/1);
  EXPECT_EQ(JoinDomain(SecurityDomainId::kPasskeys,
                       MakeJoinRequest(SecurityDomainId::kPasskeys,
                                       member->public_key(),
                                       trusted_vault_pb::SecurityDomainMember::
                                           MEMBER_TYPE_ICLOUD_KEYCHAIN,
                                       {{TrustedVaultKeyAndVersion(kKey1, 1)}}))
                .status,
            net::HTTP_INTERNAL_SERVER_ERROR);
  EXPECT_TRUE(server_.ReceivedInvalidRequest());
}

TEST_F(FakeSecurityDomainsServerTest,
       IsolatesSecurityDomainsAcrossRotationAndGetMember) {
  const std::vector<uint8_t> kSyncKey = {1, 2, 3, 4};
  const std::vector<uint8_t> kPasskeysKey = {5, 6, 7, 8};
  server_.ResetDomainToState(SecurityDomainId::kChromeSync, {kSyncKey},
                             /*last_key_version=*/10);
  server_.ResetDomainToState(SecurityDomainId::kPasskeys, {kPasskeysKey},
                             /*last_key_version=*/20);

  std::unique_ptr<SecureBoxKeyPair> shared_device =
      SecureBoxKeyPair::GenerateRandom();
  ASSERT_EQ(
      JoinDomain(SecurityDomainId::kChromeSync,
                 MakeJoinRequest(SecurityDomainId::kChromeSync,
                                 shared_device->public_key(),
                                 trusted_vault_pb::SecurityDomainMember::
                                     MEMBER_TYPE_PHYSICAL_DEVICE,
                                 {{TrustedVaultKeyAndVersion(kSyncKey, 10)}}))
          .status,
      net::HTTP_OK);
  ASSERT_EQ(
      JoinDomain(SecurityDomainId::kPasskeys,
                 MakeJoinRequest(
                     SecurityDomainId::kPasskeys, shared_device->public_key(),
                     trusted_vault_pb::SecurityDomainMember::
                         MEMBER_TYPE_PHYSICAL_DEVICE,
                     {{TrustedVaultKeyAndVersion(kPasskeysKey, 20)}}))
          .status,
      net::HTTP_OK);

  // Rotating `kChromeSync` does not affect `kPasskeys`.
  const std::vector<uint8_t> rotated_sync_key =
      server_.RotateTrustedVaultKey(SecurityDomainId::kChromeSync, kSyncKey);
  EXPECT_EQ(server_.GetCurrentEpoch(SecurityDomainId::kChromeSync), 11);
  EXPECT_EQ(server_.GetCurrentEpoch(SecurityDomainId::kPasskeys), 20);
  EXPECT_TRUE(server_.VerifyCryptographicProofs(SecurityDomainId::kChromeSync,
                                                {kSyncKey, rotated_sync_key}));
  EXPECT_TRUE(server_.VerifyCryptographicProofs(SecurityDomainId::kPasskeys,
                                                {kPasskeysKey}));

  // `GetSecurityDomainMember` returns memberships for both domains, including
  // domain-wide rotation proofs for `kChromeSync` and none for `kPasskeys`.
  const ExtractedResponse get_member_response =
      SendRequest(GetFullGetSecurityDomainMemberURLForTesting(
                      server_url_, shared_device->public_key().ExportToBytes()),
                  net::test_server::METHOD_GET);
  ASSERT_EQ(get_member_response.status, net::HTTP_OK);
  trusted_vault_pb::SecurityDomainMember member_pb;
  ASSERT_TRUE(member_pb.ParseFromString(get_member_response.content));
  EXPECT_EQ(
      member_pb.member_type(),
      trusted_vault_pb::SecurityDomainMember::MEMBER_TYPE_PHYSICAL_DEVICE);
  std::vector<std::string> domains;
  for (const trusted_vault_pb::SecurityDomainMember::SecurityDomainMembership&
           membership : member_pb.memberships()) {
    domains.push_back(membership.security_domain());
    if (membership.security_domain() ==
        GetSecurityDomainPath(SecurityDomainId::kChromeSync)) {
      ASSERT_EQ(membership.rotation_proofs_size(), 1);
      EXPECT_EQ(membership.rotation_proofs(0).new_epoch(), 11);
      EXPECT_TRUE(VerifyRotationProof(
          rotated_sync_key, kSyncKey,
          ProtoStringToBytes(membership.rotation_proofs(0).rotation_proof())));
    } else if (membership.security_domain() ==
               GetSecurityDomainPath(SecurityDomainId::kPasskeys)) {
      EXPECT_EQ(membership.rotation_proofs_size(), 0);
    }
  }
  EXPECT_THAT(domains, UnorderedElementsAre(
                           GetSecurityDomainPath(SecurityDomainId::kChromeSync),
                           GetSecurityDomainPath(SecurityDomainId::kPasskeys)));
  EXPECT_FALSE(server_.ReceivedInvalidRequest());
}

TEST_F(FakeSecurityDomainsServerTest,
       FiltersListSecurityDomainMembersByDomainAndMemberType) {
  const std::vector<uint8_t> kSyncKey = {1, 2, 3, 4};
  const std::vector<uint8_t> kPasskeysKey = {5, 6, 7, 8};
  server_.ResetDomainToState(SecurityDomainId::kChromeSync, {kSyncKey},
                             /*last_key_version=*/10);
  server_.ResetDomainToState(SecurityDomainId::kPasskeys, {kPasskeysKey},
                             /*last_key_version=*/20);

  std::unique_ptr<SecureBoxKeyPair> sync_device =
      SecureBoxKeyPair::GenerateRandom();
  std::unique_ptr<SecureBoxKeyPair> passkeys_icloud =
      SecureBoxKeyPair::GenerateRandom();
  ASSERT_EQ(
      JoinDomain(SecurityDomainId::kChromeSync,
                 MakeJoinRequest(SecurityDomainId::kChromeSync,
                                 sync_device->public_key(),
                                 trusted_vault_pb::SecurityDomainMember::
                                     MEMBER_TYPE_PHYSICAL_DEVICE,
                                 {{TrustedVaultKeyAndVersion(kSyncKey, 10)}}))
          .status,
      net::HTTP_OK);
  ASSERT_EQ(
      JoinDomain(SecurityDomainId::kPasskeys,
                 MakeJoinRequest(
                     SecurityDomainId::kPasskeys, passkeys_icloud->public_key(),
                     trusted_vault_pb::SecurityDomainMember::
                         MEMBER_TYPE_ICLOUD_KEYCHAIN,
                     {{TrustedVaultKeyAndVersion(kPasskeysKey, 20)}}))
          .status,
      net::HTTP_OK);

  const ExtractedResponse sync_list_response = SendRequest(
      GetFullListSecurityDomainMembersURLForTesting(
          server_url_, {SecurityDomainId::kChromeSync}, /*member_filter=*/{},
          /*next_page_token=*/std::nullopt, /*force_strong_read=*/false),
      net::test_server::METHOD_GET);
  ASSERT_EQ(sync_list_response.status, net::HTTP_OK);
  trusted_vault_pb::ListSecurityDomainMembersResponse sync_list_pb;
  ASSERT_TRUE(sync_list_pb.ParseFromString(sync_list_response.content));
  EXPECT_THAT(
      sync_list_pb.security_domain_members(),
      ElementsAre(Property(&trusted_vault_pb::SecurityDomainMember::name,
                           MakeMemberName(sync_device->public_key()))));

  const ExtractedResponse icloud_list_response = SendRequest(
      GetFullListSecurityDomainMembersURLForTesting(
          server_url_, {SecurityDomainId::kPasskeys},
          {trusted_vault_pb::SecurityDomainMember::MEMBER_TYPE_ICLOUD_KEYCHAIN},
          /*next_page_token=*/std::nullopt, /*force_strong_read=*/false),
      net::test_server::METHOD_GET);
  ASSERT_EQ(icloud_list_response.status, net::HTTP_OK);
  trusted_vault_pb::ListSecurityDomainMembersResponse icloud_list_pb;
  ASSERT_TRUE(icloud_list_pb.ParseFromString(icloud_list_response.content));
  EXPECT_THAT(
      icloud_list_pb.security_domain_members(),
      ElementsAre(Property(&trusted_vault_pb::SecurityDomainMember::name,
                           MakeMemberName(passkeys_icloud->public_key()))));
  EXPECT_FALSE(server_.ReceivedInvalidRequest());

  // Invalid `include_member_types` query value sets `ReceivedInvalidRequest()`.
  const GURL invalid_filter_url = net::AppendQueryParameter(
      GetFullListSecurityDomainMembersURLForTesting(
          server_url_, {SecurityDomainId::kChromeSync}, /*member_filter=*/{},
          /*next_page_token=*/std::nullopt, /*force_strong_read=*/false),
      "include_member_types", "not_an_int");
  EXPECT_EQ(
      SendRequest(invalid_filter_url, net::test_server::METHOD_GET).status,
      net::HTTP_INTERNAL_SERVER_ERROR);
  EXPECT_TRUE(server_.ReceivedInvalidRequest());
}

TEST_F(FakeSecurityDomainsServerTest,
       ResetDomainToStatePrunesOrphanedMembersAndPreservesOtherDomains) {
  const std::vector<uint8_t> kSyncKey = {1, 2, 3, 4};
  const std::vector<uint8_t> kPasskeysKey = {5, 6, 7, 8};
  server_.ResetDomainToState(SecurityDomainId::kChromeSync, {kSyncKey},
                             /*last_key_version=*/10);
  server_.ResetDomainToState(SecurityDomainId::kPasskeys, {kPasskeysKey},
                             /*last_key_version=*/20);

  std::unique_ptr<SecureBoxKeyPair> sync_device =
      SecureBoxKeyPair::GenerateRandom();
  std::unique_ptr<SecureBoxKeyPair> passkeys_only_icloud =
      SecureBoxKeyPair::GenerateRandom();
  ASSERT_EQ(
      JoinDomain(SecurityDomainId::kChromeSync,
                 MakeJoinRequest(SecurityDomainId::kChromeSync,
                                 sync_device->public_key(),
                                 trusted_vault_pb::SecurityDomainMember::
                                     MEMBER_TYPE_PHYSICAL_DEVICE,
                                 {{TrustedVaultKeyAndVersion(kSyncKey, 10)}}))
          .status,
      net::HTTP_OK);
  ASSERT_EQ(JoinDomain(SecurityDomainId::kPasskeys,
                       MakeJoinRequest(
                           SecurityDomainId::kPasskeys,
                           passkeys_only_icloud->public_key(),
                           trusted_vault_pb::SecurityDomainMember::
                               MEMBER_TYPE_ICLOUD_KEYCHAIN,
                           {{TrustedVaultKeyAndVersion(kPasskeysKey, 20)}}))
                .status,
            net::HTTP_OK);

  // Resetting `kPasskeys` removes `passkeys_only_icloud` completely (so
  // `GetSecurityDomainMember` returns `HTTP_NOT_FOUND`) without disturbing
  // `kChromeSync`.
  const std::vector<uint8_t> kNewPasskeysKey1 = {9, 9, 9, 9};
  const std::vector<uint8_t> kNewPasskeysKey2 = {10, 10, 10, 10};
  server_.ResetDomainToState(SecurityDomainId::kPasskeys,
                             {kNewPasskeysKey1, kNewPasskeysKey2},
                             /*last_key_version=*/25);
  EXPECT_EQ(server_.GetMemberCount(SecurityDomainId::kPasskeys), 0u);
  EXPECT_EQ(server_.GetMemberCount(SecurityDomainId::kChromeSync), 1u);
  EXPECT_EQ(SendRequest(GetFullGetSecurityDomainMemberURLForTesting(
                            server_url_,
                            passkeys_only_icloud->public_key().ExportToBytes()),
                        net::test_server::METHOD_GET)
                .status,
            net::HTTP_NOT_FOUND);

  // Members joining after a multi-key `ResetDomainToState()` receive the
  // pre-populated domain-wide rotation proofs.
  ASSERT_EQ(JoinDomain(SecurityDomainId::kPasskeys,
                       MakeJoinRequest(
                           SecurityDomainId::kPasskeys,
                           passkeys_only_icloud->public_key(),
                           trusted_vault_pb::SecurityDomainMember::
                               MEMBER_TYPE_ICLOUD_KEYCHAIN,
                           {{TrustedVaultKeyAndVersion(kNewPasskeysKey1, 24),
                             TrustedVaultKeyAndVersion(kNewPasskeysKey2, 25)}}))
                .status,
            net::HTTP_OK);
  const ExtractedResponse reset_member_response = SendRequest(
      GetFullGetSecurityDomainMemberURLForTesting(
          server_url_, passkeys_only_icloud->public_key().ExportToBytes()),
      net::test_server::METHOD_GET);
  ASSERT_EQ(reset_member_response.status, net::HTTP_OK);
  trusted_vault_pb::SecurityDomainMember reset_member_pb;
  ASSERT_TRUE(reset_member_pb.ParseFromString(reset_member_response.content));
  ASSERT_EQ(reset_member_pb.memberships_size(), 1);
  ASSERT_EQ(reset_member_pb.memberships(0).rotation_proofs_size(), 1);
  EXPECT_EQ(reset_member_pb.memberships(0).rotation_proofs(0).new_epoch(), 25);
  EXPECT_TRUE(VerifyRotationProof(
      kNewPasskeysKey2, kNewPasskeysKey1,
      ProtoStringToBytes(
          reset_member_pb.memberships(0).rotation_proofs(0).rotation_proof())));
  EXPECT_FALSE(server_.ReceivedInvalidRequest());
}

TEST_F(FakeSecurityDomainsServerTest,
       HandlesClientSideKeyRotationWithoutPrivateKey) {
  std::unique_ptr<SecureBoxKeyPair> device = SecureBoxKeyPair::GenerateRandom();
  const std::vector<uint8_t> kRotatedKey = {42, 43, 44, 45};

  // Rotate on empty domain returns `HTTP_NOT_FOUND`.
  const std::vector<const SecureBoxPublicKey*> device_only = {
      &device->public_key()};
  EXPECT_EQ(RotateSharedKey(SecurityDomainId::kChromeSync,
                            MakeRotateRequest(SecurityDomainId::kChromeSync,
                                              /*base_epoch=*/100,
                                              GetConstantTrustedVaultKey(),
                                              kRotatedKey, device_only))
                .status,
            net::HTTP_NOT_FOUND);

  ASSERT_EQ(
      JoinDomain(SecurityDomainId::kChromeSync,
                 MakeJoinRequest(
                     SecurityDomainId::kChromeSync, device->public_key(),
                     trusted_vault_pb::SecurityDomainMember::
                         MEMBER_TYPE_PHYSICAL_DEVICE,
                     {{TrustedVaultKeyAndVersion(GetConstantTrustedVaultKey(),
                                                 kUnknownConstantKeyVersion)}}))
          .status,
      net::HTTP_OK);
  const int base_epoch = server_.GetCurrentEpoch(SecurityDomainId::kChromeSync);
  std::unique_ptr<SecureBoxKeyPair> gaia_password =
      SecureBoxKeyPair::GenerateRandom();
  ASSERT_EQ(
      JoinDomain(
          SecurityDomainId::kChromeSync,
          MakeJoinRequest(
              SecurityDomainId::kChromeSync, gaia_password->public_key(),
              trusted_vault_pb::SecurityDomainMember::MEMBER_TYPE_GAIA_PASSWORD,
              {{TrustedVaultKeyAndVersion(GetConstantTrustedVaultKey(),
                                          base_epoch)}}))
          .status,
      net::HTTP_OK);

  // Stale `base_epoch` returns `HTTP_CONFLICT`; missing or unknown member
  // returns `HTTP_BAD_REQUEST`.
  std::unique_ptr<SecureBoxKeyPair> unknown_member =
      SecureBoxKeyPair::GenerateRandom();
  const std::vector<const SecureBoxPublicKey*> both_members = {
      &device->public_key(), &gaia_password->public_key()};
  const std::vector<const SecureBoxPublicKey*> mismatched_members = {
      &device->public_key(), &unknown_member->public_key()};
  EXPECT_EQ(RotateSharedKey(
                SecurityDomainId::kChromeSync,
                MakeRotateRequest(SecurityDomainId::kChromeSync, base_epoch - 1,
                                  GetConstantTrustedVaultKey(), kRotatedKey,
                                  both_members))
                .status,
            net::HTTP_CONFLICT);
  EXPECT_EQ(RotateSharedKey(
                SecurityDomainId::kChromeSync,
                MakeRotateRequest(SecurityDomainId::kChromeSync, base_epoch,
                                  GetConstantTrustedVaultKey(), kRotatedKey,
                                  device_only))
                .status,
            net::HTTP_BAD_REQUEST);
  EXPECT_EQ(RotateSharedKey(
                SecurityDomainId::kChromeSync,
                MakeRotateRequest(SecurityDomainId::kChromeSync, base_epoch,
                                  GetConstantTrustedVaultKey(), kRotatedKey,
                                  mismatched_members))
                .status,
            net::HTTP_BAD_REQUEST);

  // Valid client-side rotation succeeds without giving the server any private
  // key; tests can unwrap the keys and verify cryptographic proofs afterward.
  const ExtractedResponse rotate_response = RotateSharedKey(
      SecurityDomainId::kChromeSync,
      MakeRotateRequest(SecurityDomainId::kChromeSync, base_epoch,
                        GetConstantTrustedVaultKey(), kRotatedKey,
                        both_members));
  ASSERT_EQ(rotate_response.status, net::HTTP_OK);
  trusted_vault_pb::RotateSharedKeyResponse rotate_response_pb;
  ASSERT_TRUE(rotate_response_pb.ParseFromString(rotate_response.content));
  EXPECT_EQ(rotate_response_pb.new_epoch(), base_epoch + 1);
  EXPECT_EQ(server_.GetCurrentEpoch(SecurityDomainId::kChromeSync),
            base_epoch + 1);

  EXPECT_THAT(
      server_.UnwrapKeysForMember(SecurityDomainId::kChromeSync, *device),
      Optional(ElementsAre(GetConstantTrustedVaultKey(), kRotatedKey)));
  EXPECT_THAT(server_.UnwrapKeysForMember(SecurityDomainId::kChromeSync,
                                          *gaia_password),
              Optional(ElementsAre(GetConstantTrustedVaultKey(), kRotatedKey)));
  EXPECT_TRUE(server_.VerifyCryptographicProofs(
      SecurityDomainId::kChromeSync,
      {GetConstantTrustedVaultKey(), kRotatedKey}));
  EXPECT_FALSE(server_.ReceivedInvalidRequest());
}

TEST_F(FakeSecurityDomainsServerTest,
       VerifyCryptographicProofsDetectsMismatches) {
  const std::vector<uint8_t> kKey1 = {1, 2, 3, 4};
  const std::vector<uint8_t> kKey2 = {5, 6, 7, 8};
  const std::vector<uint8_t> kWrongKey = {9, 9, 9, 9};

  // Empty expected keys or empty domain fail.
  {
    const testing::AssertionResult result =
        server_.VerifyCryptographicProofs(SecurityDomainId::kChromeSync, {});
    EXPECT_FALSE(result);
    EXPECT_THAT(result.message(), HasSubstr("at least one trusted vault key"));
  }
  {
    const testing::AssertionResult result = server_.VerifyCryptographicProofs(
        SecurityDomainId::kChromeSync, {kKey1});
    EXPECT_FALSE(result);
    EXPECT_THAT(result.message(), HasSubstr("Security domain is empty"));
  }

  std::unique_ptr<SecureBoxKeyPair> device = SecureBoxKeyPair::GenerateRandom();
  ASSERT_EQ(
      JoinDomain(SecurityDomainId::kChromeSync,
                 MakeJoinRequest(
                     SecurityDomainId::kChromeSync, device->public_key(),
                     trusted_vault_pb::SecurityDomainMember::
                         MEMBER_TYPE_PHYSICAL_DEVICE,
                     {{TrustedVaultKeyAndVersion(GetConstantTrustedVaultKey(),
                                                 kUnknownConstantKeyVersion)}}))
          .status,
      net::HTTP_OK);
  const int base_epoch = server_.GetCurrentEpoch(SecurityDomainId::kChromeSync);

  // Wrong key count and status mismatch fail.
  {
    const testing::AssertionResult result = server_.VerifyCryptographicProofs(
        SecurityDomainId::kChromeSync, {GetConstantTrustedVaultKey(), kKey1});
    EXPECT_FALSE(result);
    EXPECT_THAT(result.message(), HasSubstr("Domain key count"));
  }
  {
    const testing::AssertionResult result = server_.VerifyCryptographicProofs(
        SecurityDomainId::kChromeSync, {kWrongKey});
    EXPECT_FALSE(result);
    EXPECT_THAT(result.message(), HasSubstr("Domain status"));
  }

  // Client-side rotation with a bogus rotation proof is accepted by the
  // zero-knowledge server but rejected by `VerifyCryptographicProofs()`.
  const std::vector<const SecureBoxPublicKey*> members = {
      &device->public_key()};
  trusted_vault_pb::RotateSharedKeyRequest bad_rotation_request =
      MakeRotateRequest(SecurityDomainId::kChromeSync, base_epoch,
                        GetConstantTrustedVaultKey(), kKey2, members);
  bad_rotation_request.set_rotation_proof("corrupted-proof");
  ASSERT_EQ(RotateSharedKey(SecurityDomainId::kChromeSync, bad_rotation_request)
                .status,
            net::HTTP_OK);
  {
    const testing::AssertionResult result = server_.VerifyCryptographicProofs(
        SecurityDomainId::kChromeSync, {GetConstantTrustedVaultKey(), kKey2});
    EXPECT_FALSE(result);
    EXPECT_THAT(result.message(), HasSubstr("Invalid rotation proof"));
  }

  // On an enrolled domain, wrong key bytes fail `VerifyMemberProof()` directly
  // (not merely status mismatch).
  server_.ResetDomainToState(SecurityDomainId::kChromeSync, {kKey1},
                             /*last_key_version=*/5);
  ASSERT_EQ(JoinDomain(SecurityDomainId::kChromeSync,
                       MakeJoinRequest(SecurityDomainId::kChromeSync,
                                       device->public_key(),
                                       trusted_vault_pb::SecurityDomainMember::
                                           MEMBER_TYPE_PHYSICAL_DEVICE,
                                       {{TrustedVaultKeyAndVersion(kKey1, 5)}}))
                .status,
            net::HTTP_OK);
  EXPECT_TRUE(server_.VerifyCryptographicProofs(SecurityDomainId::kChromeSync,
                                                {kKey1}));
  {
    const testing::AssertionResult result = server_.VerifyCryptographicProofs(
        SecurityDomainId::kChromeSync, {kWrongKey});
    EXPECT_FALSE(result);
    EXPECT_THAT(result.message(), HasSubstr("Invalid member proof"));
  }
}

TEST_F(FakeSecurityDomainsServerTest,
       TracksDomainStatusTransitionsForDegradedRecoverability) {
  // Non-existent domain returns HTTP 404.
  EXPECT_EQ(SendRequest(GetFullGetSecurityDomainURLForTesting(
                            server_url_, SecurityDomainId::kChromeSync),
                        net::test_server::METHOD_GET)
                .status,
            net::HTTP_NOT_FOUND);

  // Registering a callback initializes an empty `DomainState` entry.
  std::optional<FakeSecurityDomainsServer::DomainStatus> observed_status;
  server_.SetIsRecoverabilityDegradedCallback(
      SecurityDomainId::kChromeSync,
      base::BindLambdaForTesting(
          [&observed_status](
              FakeSecurityDomainsServer::DomainStatus status,
              base::span<const FakeSecurityDomainsServer::Member> members) {
            observed_status = status;
            return status == FakeSecurityDomainsServer::DomainStatus::kEnrolled;
          }));

  auto fetch_details = [&]() {
    const ExtractedResponse response =
        SendRequest(GetFullGetSecurityDomainURLForTesting(
                        server_url_, SecurityDomainId::kChromeSync),
                    net::test_server::METHOD_GET);
    EXPECT_EQ(response.status, net::HTTP_OK);
    trusted_vault_pb::SecurityDomain domain_pb;
    EXPECT_TRUE(domain_pb.ParseFromString(response.content));
    return domain_pb.security_domain_details();
  };

  {
    const trusted_vault_pb::SecurityDomainDetails details = fetch_details();
    EXPECT_FALSE(details.sync_details().degraded_recoverability());
    EXPECT_EQ(details.domain_status(),
              trusted_vault_pb::SecurityDomainDetails::DOMAIN_STATUS_EMPTY);
    EXPECT_EQ(observed_status, FakeSecurityDomainsServer::DomainStatus::kEmpty);
  }

  std::unique_ptr<SecureBoxKeyPair> device = SecureBoxKeyPair::GenerateRandom();
  ASSERT_EQ(
      JoinDomain(SecurityDomainId::kChromeSync,
                 MakeJoinRequest(
                     SecurityDomainId::kChromeSync, device->public_key(),
                     trusted_vault_pb::SecurityDomainMember::
                         MEMBER_TYPE_PHYSICAL_DEVICE,
                     {{TrustedVaultKeyAndVersion(GetConstantTrustedVaultKey(),
                                                 kUnknownConstantKeyVersion)}}))
          .status,
      net::HTTP_OK);
  {
    const trusted_vault_pb::SecurityDomainDetails details = fetch_details();
    EXPECT_FALSE(details.sync_details().degraded_recoverability());
    EXPECT_EQ(
        details.domain_status(),
        trusted_vault_pb::SecurityDomainDetails::DOMAIN_STATUS_PREENROLLED);
    EXPECT_EQ(observed_status,
              FakeSecurityDomainsServer::DomainStatus::kPreEnrolled);
  }

  server_.RotateTrustedVaultKey(SecurityDomainId::kChromeSync,
                                GetConstantTrustedVaultKey());
  {
    const trusted_vault_pb::SecurityDomainDetails details = fetch_details();
    EXPECT_TRUE(details.sync_details().degraded_recoverability());
    EXPECT_EQ(details.domain_status(),
              trusted_vault_pb::SecurityDomainDetails::
                  DOMAIN_STATUS_DEGRADED_RECOVERABILITY);
    EXPECT_EQ(observed_status,
              FakeSecurityDomainsServer::DomainStatus::kEnrolled);
  }

  server_.SetIsRecoverabilityDegradedCallback(SecurityDomainId::kChromeSync,
                                              base::NullCallback());
  {
    const trusted_vault_pb::SecurityDomainDetails details = fetch_details();
    EXPECT_FALSE(details.sync_details().degraded_recoverability());
    EXPECT_EQ(details.domain_status(), trusted_vault_pb::SecurityDomainDetails::
                                           DOMAIN_STATUS_FULL_RECOVERABILITY);
  }
}

TEST_F(FakeSecurityDomainsServerTest,
       UnwrapKeysForMemberReturnsNulloptWhenUnavailable) {
  std::unique_ptr<SecureBoxKeyPair> registered =
      SecureBoxKeyPair::GenerateRandom();

  // Empty domain.
  EXPECT_EQ(
      server_.UnwrapKeysForMember(SecurityDomainId::kChromeSync, *registered),
      std::nullopt);

  // Join with corrupted wrapped key.
  trusted_vault_pb::JoinSecurityDomainsRequest join_request = MakeJoinRequest(
      SecurityDomainId::kChromeSync, registered->public_key(),
      trusted_vault_pb::SecurityDomainMember::MEMBER_TYPE_PHYSICAL_DEVICE,
      {{TrustedVaultKeyAndVersion(GetConstantTrustedVaultKey(),
                                  kUnknownConstantKeyVersion)}});
  join_request.mutable_shared_member_key(0)->set_wrapped_key("not-securebox");
  ASSERT_EQ(JoinDomain(SecurityDomainId::kChromeSync, join_request).status,
            net::HTTP_OK);

  // Unregistered member and member with undecryptable wrapped key both return
  // `std::nullopt`.
  std::unique_ptr<SecureBoxKeyPair> unregistered =
      SecureBoxKeyPair::GenerateRandom();
  EXPECT_EQ(
      server_.UnwrapKeysForMember(SecurityDomainId::kChromeSync, *unregistered),
      std::nullopt);
  EXPECT_EQ(
      server_.UnwrapKeysForMember(SecurityDomainId::kChromeSync, *registered),
      std::nullopt);
}

TEST_F(FakeSecurityDomainsServerTest,
       ServesGaiaPasswordPublicKeyAndClearsOnResetData) {
  const GURL url =
      GetFullDownloadGaiaPasswordPublicKeyURLForTesting(server_url_);

  // Initially empty.
  const ExtractedResponse initial_response =
      SendRequest(url, net::test_server::METHOD_GET);
  ASSERT_EQ(initial_response.status, net::HTTP_OK);
  trusted_vault_pb::GetCurrentGaiaPasswordEncryptionKeyDataResponse initial_pb;
  ASSERT_TRUE(initial_pb.ParseFromString(initial_response.content));
  EXPECT_THAT(
      initial_pb.current_gaia_password_encryption_key_data().public_key(),
      IsEmpty());

  // Returns the configured public key bytes.
  const std::vector<uint8_t> public_key =
      SecureBoxKeyPair::GenerateRandom()->public_key().ExportToBytes();
  server_.SetGaiaPasswordPublicKey(public_key);
  const ExtractedResponse populated_response =
      SendRequest(url, net::test_server::METHOD_GET);
  ASSERT_EQ(populated_response.status, net::HTTP_OK);
  trusted_vault_pb::GetCurrentGaiaPasswordEncryptionKeyDataResponse
      populated_pb;
  ASSERT_TRUE(populated_pb.ParseFromString(populated_response.content));
  EXPECT_EQ(ProtoStringToBytes(
                populated_pb.current_gaia_password_encryption_key_data()
                    .public_key()),
            public_key);

  // `ResetData()` clears the Gaia password public key as well.
  server_.ResetData();
  const ExtractedResponse reset_response =
      SendRequest(url, net::test_server::METHOD_GET);
  ASSERT_EQ(reset_response.status, net::HTTP_OK);
  trusted_vault_pb::GetCurrentGaiaPasswordEncryptionKeyDataResponse reset_pb;
  ASSERT_TRUE(reset_pb.ParseFromString(reset_response.content));
  EXPECT_THAT(reset_pb.current_gaia_password_encryption_key_data().public_key(),
              IsEmpty());
}

}  // namespace
}  // namespace trusted_vault
