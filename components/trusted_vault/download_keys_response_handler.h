// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_DOWNLOAD_KEYS_RESPONSE_HANDLER_H_
#define COMPONENTS_TRUSTED_VAULT_DOWNLOAD_KEYS_RESPONSE_HANDLER_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/types/expected.h"
#include "components/trusted_vault/trusted_vault_connection.h"
#include "components/trusted_vault/trusted_vault_request.h"

namespace trusted_vault_pb {
class SecurityDomainMember;
}  // namespace trusted_vault_pb

namespace trusted_vault {

enum class SecurityDomainId;
class SecureBoxKeyPair;
struct TrustedVaultKeyAndVersion;

// Helper class to extract and validate trusted vault keys for a specific
// security domain from a GetSecurityDomainMember response.
class DownloadKeysResponseHandler {
 public:
  struct ProcessedResponse {
    explicit ProcessedResponse(TrustedVaultDownloadKeysStatus status);
    ProcessedResponse(TrustedVaultDownloadKeysStatus status,
                      std::vector<std::vector<uint8_t>> new_keys,
                      int last_key_version);
    ProcessedResponse(const ProcessedResponse& other);
    ProcessedResponse& operator=(const ProcessedResponse& other);
    ~ProcessedResponse();

    TrustedVaultDownloadKeysStatus status;

    // Contains all keys returned by the server.
    std::vector<std::vector<uint8_t>> downloaded_keys;
    int last_key_version;
  };

  // Returns error cases that can be directly determined from the HTTP status,
  // or nullopt if successful. Exposed publicly for membership-verification
  // purposes.
  static std::optional<TrustedVaultDownloadKeysStatus> GetErrorFromHttpStatus(
      TrustedVaultRequest::HttpStatus http_status);

  // `known_trusted_vault_keys` must be non-empty and have strictly ascending,
  // contiguous versions. `device_key_pair` must not be null. Returned keys
  // must have contiguous versions starting at or above
  // `known_trusted_vault_keys.front().version`, match
  // `known_trusted_vault_keys` byte-for-byte within the known version range,
  // and rotate forward from `known_trusted_vault_keys.back()`.
  DownloadKeysResponseHandler(
      SecurityDomainId security_domain,
      std::vector<TrustedVaultKeyAndVersion> known_trusted_vault_keys,
      std::unique_ptr<SecureBoxKeyPair> device_key_pair);
  DownloadKeysResponseHandler(const DownloadKeysResponseHandler& other) =
      delete;
  DownloadKeysResponseHandler& operator=(
      const DownloadKeysResponseHandler& other) = delete;
  ~DownloadKeysResponseHandler();

  // Extracts and validates trusted vault keys from `response`. When
  // `!response.has_value()`, `response.error()` must not be
  // `TrustedVaultRequest::HttpStatus::kSuccess`.
  ProcessedResponse ProcessResponse(
      const base::expected<trusted_vault_pb::SecurityDomainMember,
                           TrustedVaultRequest::HttpStatus>& response) const;
  ProcessedResponse ProcessResponse(TrustedVaultRequest::HttpStatus http_status,
                                    const std::string& response_body) const;

 private:
  const SecurityDomainId security_domain_;
  const std::vector<TrustedVaultKeyAndVersion> known_trusted_vault_keys_;
  const std::unique_ptr<SecureBoxKeyPair> device_key_pair_;
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_DOWNLOAD_KEYS_RESPONSE_HANDLER_H_
