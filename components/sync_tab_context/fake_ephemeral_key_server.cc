// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync_tab_context/fake_ephemeral_key_server.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/containers/map_util.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "components/sync/protocol/encrypted_tab_context_item_specifics.pb.h"
#include "components/sync/protocol/tab_context_container_access_token.pb.h"
#include "components/sync_tab_context/container_id.h"
#include "components/sync_tab_context/proto/ephemeral_key_service.pb.h"
#include "google_apis/gaia/gaia_id.h"
#include "net/http/http_request_headers.h"
#include "third_party/tink/src/tink/aead.h"
#include "third_party/tink/src/tink/aead/aead_key_templates.h"
#include "third_party/tink/src/tink/aead/config_2026.h"
#include "third_party/tink/src/tink/aead/key_gen_config_2026.h"
#include "third_party/tink/src/tink/insecure_secret_key_access.h"
#include "third_party/tink/src/tink/keyset_handle.h"
#include "third_party/tink/src/tink/proto_keyset_format.h"
#include "third_party/tink/src/tink/secret_data.h"
#include "third_party/zlib/google/compression_utils.h"

namespace sync_tab_context {

namespace {

constexpr std::string_view kServerPath = "v1/ephemeralKeys";
constexpr std::string_view kBearerPrefix = "Bearer ";

std::unique_ptr<net::test_server::HttpResponse> CreateErrorResponse(
    net::HttpStatusCode response_code) {
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(response_code);
  return response;
}

}  // namespace

// static
GURL FakeEphemeralKeyServer::GetServerURL(const GURL& base_url) {
  return base_url.Resolve(kServerPath);
}

// static
std::string
FakeEphemeralKeyServer::GenerateSerializedContainerKeysetForTesting() {
  std::unique_ptr<crypto::tink::KeysetHandle> keyset_handle =
      crypto::tink::KeysetHandle::GenerateNew(
          crypto::tink::AeadKeyTemplates::Aes256Gcm(),
          crypto::tink::KeyGenConfigAead2026())
          .value();
  const crypto::tink::SecretData serialized_keyset =
      crypto::tink::SerializeKeysetToProtoKeysetFormat(
          *keyset_handle, crypto::tink::InsecureSecretKeyAccess::Get())
          .value();
  return std::string(serialized_keyset.AsStringView());
}

FakeEphemeralKeyServer::FakeEphemeralKeyServer(const GURL& base_url)
    : server_url_(GetServerURL(base_url)) {}

FakeEphemeralKeyServer::~FakeEphemeralKeyServer() = default;

std::unique_ptr<net::test_server::HttpResponse>
FakeEphemeralKeyServer::HandleRequest(
    const net::test_server::HttpRequest& http_request) {
  if (http_request.GetURL() != server_url_) {
    return nullptr;
  }

  if (http_request.method != net::test_server::METHOD_POST) {
    return CreateErrorResponse(net::HTTP_BAD_REQUEST);
  }

  const std::string* const auth_header = base::FindOrNull(
      http_request.headers, net::HttpRequestHeaders::kAuthorization);
  if (!auth_header || !base::StartsWith(*auth_header, kBearerPrefix) ||
      auth_header->size() <= kBearerPrefix.size()) {
    return CreateErrorResponse(net::HTTP_UNAUTHORIZED);
  }

  GenerateEphemeralKeyRequest request_proto;
  if (!request_proto.ParseFromString(http_request.content)) {
    return CreateErrorResponse(net::HTTP_BAD_REQUEST);
  }

  const std::optional<net::HttpStatusCode> http_error =
      http_error_to_return_.load();
  if (http_error.has_value()) {
    return CreateErrorResponse(*http_error);
  }

  std::unique_ptr<crypto::tink::KeysetHandle> keyset_handle =
      crypto::tink::KeysetHandle::GenerateNew(
          crypto::tink::AeadKeyTemplates::Aes256GcmNoPrefix(),
          crypto::tink::KeyGenConfigAead2026())
          .value();
  const crypto::tink::SecretData serialized_keyset =
      crypto::tink::SerializeKeysetToProtoKeysetFormat(
          *keyset_handle, crypto::tink::InsecureSecretKeyAccess::Get())
          .value();
  std::unique_ptr<crypto::tink::Aead> aead =
      keyset_handle
          ->GetPrimitive<crypto::tink::Aead>(crypto::tink::ConfigAead2026())
          .value();

  std::string name;
  {
    base::AutoLock auto_lock(lock_);
    name = base::StrCat(
        {"ephemeralKeys/", base::NumberToString(++next_server_token_id_)});
    issued_aeads_[name] = std::move(aead);
  }

  GenerateEphemeralKeyResponse response_proto;
  response_proto.set_name(name);
  response_proto.set_tink_key_set(
      std::string(serialized_keyset.AsStringView()));
  response_proto.mutable_expire_time()->set_seconds(
      (base::Time::Now() + base::Hours(1) - base::Time::UnixEpoch())
          .InSeconds());

  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content(response_proto.SerializeAsString());
  response->set_content_type("application/x-protobuf");
  return response;
}

void FakeEphemeralKeyServer::SetHttpErrorToReturn(
    std::optional<net::HttpStatusCode> http_error) {
  http_error_to_return_.store(http_error);
}

std::optional<std::string> FakeEphemeralKeyServer::DecryptContent(
    std::string_view serialized_access_token,
    std::string_view item_id,
    std::string_view encrypted_content) const {
  const std::optional<sync_pb::TabContextContainerAccessToken::Payload>
      payload = DecryptTokenPayload(serialized_access_token);
  if (!payload.has_value()) {
    return std::nullopt;
  }

  if (payload->container_id().empty() || payload->container_key().empty() ||
      item_id.empty() || encrypted_content.empty()) {
    return std::nullopt;
  }

  // `auto` avoids naming StatusOr, which is banned by Chromium presubmit.
  auto container_key_set = crypto::tink::ParseKeysetFromProtoKeysetFormat(
      payload->container_key(), crypto::tink::InsecureSecretKeyAccess::Get());
  if (!container_key_set.ok()) {
    return std::nullopt;
  }

  std::unique_ptr<crypto::tink::Aead> aead =
      container_key_set
          ->GetPrimitive<crypto::tink::Aead>(crypto::tink::ConfigAead2026())
          .value_or(nullptr);
  if (!aead) {
    return std::nullopt;
  }

  const std::string associated_data =
      base::StrCat({payload->container_id(), ":", item_id});
  // `auto` avoids naming StatusOr, which is banned by Chromium presubmit.
  auto decrypted_content_bytes =
      aead->Decrypt(encrypted_content, associated_data);
  if (!decrypted_content_bytes.ok()) {
    return std::nullopt;
  }

  sync_pb::TabContextItemContent item_content;
  if (!item_content.ParseFromString(*decrypted_content_bytes)) {
    return std::nullopt;
  }

  switch (item_content.content_case()) {
    case sync_pb::TabContextItemContent::kRawData:
      return item_content.raw_data();
    case sync_pb::TabContextItemContent::kGzipCompressedData: {
      std::string uncompressed_data;
      if (!compression::GzipUncompress(item_content.gzip_compressed_data(),
                                       &uncompressed_data)) {
        return std::nullopt;
      }
      return uncompressed_data;
    }
    case sync_pb::TabContextItemContent::CONTENT_NOT_SET:
      return std::nullopt;
  }
  return std::nullopt;
}

bool FakeEphemeralKeyServer::VerifyAssociatedContainer(
    std::string_view serialized_access_token,
    const GaiaId& expected_gaia_id,
    const ContainerId& expected_container_id) const {
  const std::optional<sync_pb::TabContextContainerAccessToken::Payload>
      payload = DecryptTokenPayload(serialized_access_token);
  return payload.has_value() &&
         GaiaId(payload->obfuscated_gaia_id()) == expected_gaia_id &&
         payload->container_id() ==
             expected_container_id.value().AsLowercaseString();
}

std::optional<sync_pb::TabContextContainerAccessToken::Payload>
FakeEphemeralKeyServer::DecryptTokenPayload(
    std::string_view serialized_access_token) const {
  sync_pb::TabContextContainerAccessToken token_proto;
  if (!token_proto.ParseFromString(serialized_access_token)) {
    return std::nullopt;
  }

  std::string decrypted_payload_bytes;
  {
    base::AutoLock auto_lock(lock_);
    const crypto::tink::Aead* const issued_aead =
        base::FindPtrOrNull(issued_aeads_, token_proto.name());
    if (!issued_aead) {
      return std::nullopt;
    }
    // `auto` avoids naming StatusOr, which is banned by Chromium presubmit.
    auto decrypted = issued_aead->Decrypt(token_proto.encrypted_payload(),
                                          /*associated_data=*/"");
    if (!decrypted.ok()) {
      return std::nullopt;
    }
    decrypted_payload_bytes = *std::move(decrypted);
  }

  sync_pb::TabContextContainerAccessToken::Payload payload;
  if (!payload.ParseFromString(decrypted_payload_bytes)) {
    return std::nullopt;
  }
  return payload;
}

}  // namespace sync_tab_context
