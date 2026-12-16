// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CRYPTO_OBSOLETE_SHA1_H_
#define CRYPTO_OBSOLETE_SHA1_H_

#include <stdint.h>

#include <array>
#include <string>
#include <string_view>
#include <vector>

#include "base/component_export.h"
#include "base/containers/span.h"
#include "base/gtest_prod_util.h"
#include "crypto/crypto_export.h"
#include "third_party/boringssl/src/include/openssl/digest.h"

namespace crypto::obsolete {
static constexpr size_t kSha1Size = 20;
class Sha1;
}  // namespace crypto::obsolete

namespace account_manager {
std::string Sha1AsHexForTokenHash(std::string_view data);
}

namespace arc {
std::string GetSha1HashForArcPlayTermsOfService(std::string_view tos_content);
}

namespace ash {
std::string Sha1ForBirchItemRemover(std::string_view identifier);
}  // namespace ash

namespace ash::ambient {
std::string GetCachedImageHash(std::string_view image);
std::string Sha1UrlAsHexEncodeForFilename(std::string_view url);
}  // namespace ash::ambient

namespace ash::login {
std::string GetHashedTosContent(std::string_view tos_content);
std::string Sha1AsHexForRefreshToken(std::string_view data);
}  // namespace ash::login

namespace ash::message_center_utils {
std::string Sha1ForGroupParentNotificationId(std::string_view data);
}  // namespace ash::message_center_utils

namespace ash::parent_access {
std::array<uint8_t, crypto::obsolete::kSha1Size> HmacSha1ForParentAccessCode(
    base::span<const uint8_t> key,
    base::span<const uint8_t> data);
}  // namespace ash::parent_access

namespace ash::quick_start {
std::string GetHashedAuthToken(std::string_view authentication_token);
}  // namespace ash::quick_start

namespace autofill {
uint64_t StrToHash64Bit(std::string_view str);
}  // namespace autofill

namespace bookmarks_api {
std::array<uint8_t, crypto::obsolete::kSha1Size> Sha1ForBookmarkApiUuid(
    std::string_view name);
}  // namespace bookmarks_api

namespace chromecast {
std::array<uint8_t, crypto::obsolete::kSha1Size> Sha1ForHashUtil(
    std::string_view value);
}  // namespace chromecast

namespace chromeos::onc {
[[nodiscard]] bool VerifyHmacSha1ForEncryptedOnc(
    base::span<const uint8_t> key,
    base::span<const uint8_t> data,
    base::span<const uint8_t, crypto::obsolete::kSha1Size> hmac);
}  // namespace chromeos::onc

namespace component_updater {
std::string HashUsername(std::string_view username);
}

namespace content {
COMPONENT_EXPORT(CONTENT)
std::string GetHashedUrlPath(std::string_view url_path_value);
std::string Sha1AsHexForCacheStorage(std::string_view data);
}  // namespace content

namespace crx_file::id_util {
std::string HashedIdInHex(std::string_view id);
}  // namespace crx_file::id_util

namespace device_management_storage {
std::array<uint8_t, crypto::obsolete::kSha1Size> Sha1ForDeviceId(
    std::string_view machine_id);
}  // namespace device_management_storage

namespace disk_cache::simple_util {
std::array<uint8_t, crypto::obsolete::kSha1Size> Sha1ForEntryHashKey(
    std::string_view key);
}  // namespace disk_cache::simple_util

namespace enterprise {
std::string Sha1AsBase64UrlForProfileId(std::string_view data);
}  // namespace enterprise

namespace extensions {
std::string Sha1AsBase64ForExtensionProtocolEtag(std::string_view data);
}  // namespace extensions

namespace gcm {
std::string Sha1AsHexForGServicesSettings(std::string_view data);
}  // namespace gcm

namespace gpu::gles2 {
std::array<uint8_t, crypto::obsolete::kSha1Size> Sha1ForProgramCache(
    base::span<const uint8_t> data);
}  // namespace gpu::gles2

namespace image_fetcher {
std::string HashUrlToKeyForImageCache(std::string_view input);
}  // namespace image_fetcher

namespace ios::provider {
std::string Sha1AsHexForLensSapisidHash(std::string_view payload);
}  // namespace ios::provider

namespace kcer::internal {
std::vector<uint8_t> Sha1ForPkcs11Id(base::span<const uint8_t> data);
}  // namespace kcer::internal

namespace lookalikes {
std::array<uint8_t, crypto::obsolete::kSha1Size> Sha1ForHeuristicCohort(
    std::string_view hostname);
}  // namespace lookalikes

namespace media {
std::array<uint8_t, crypto::obsolete::kSha1Size> Sha1ForCodecName(
    std::string_view codec_name);
}  // namespace media

namespace metrics {
std::string Sha1AsHexForSystemProfile(std::string_view data);
std::string Sha1ForUnsentLogStore(std::string_view data);
}  // namespace metrics

namespace net {
std::string ComputeSecWebSocketAccept(std::string_view key);
std::array<uint8_t, crypto::obsolete::kSha1Size> Sha1ForWinTrust(
    base::span<const uint8_t> data);
}  // namespace net

namespace policy {
std::array<uint8_t, crypto::obsolete::kSha1Size> Sha1ForDmTokenFilePath(
    std::string_view input);
std::array<uint8_t, crypto::obsolete::kSha1Size> Sha1ForMachineId(
    std::string_view input);
}  // namespace policy

namespace request_header_integrity {
std::string Sha1AsBase64ForRequestHeaderIntegrity(std::string_view data);
}  // namespace request_header_integrity

namespace rlz_lib {
std::array<uint8_t, crypto::obsolete::kSha1Size> Sha1ForMachineId(
    base::span<const uint8_t> data);
}  // namespace rlz_lib

namespace safe_browsing {
std::string Sha1ForExtensionJSCallStacks(std::string_view data);
}  // namespace safe_browsing

namespace sandbox::policy {
std::array<uint8_t, crypto::obsolete::kSha1Size> Sha1ForAppContainerProfileName(
    std::string_view appcontainer_id);
}  // namespace sandbox::policy

namespace signin {
std::string Sha1AsBase64ForAccountInvestigator(std::string_view data);
}  // namespace signin

namespace syncer {
std::string InferGuidForLegacyBookmark(
    std::string_view originator_cache_guid,
    std::string_view originator_client_item_id);
std::string Sha1AsBase64ForClientTagHash(std::string_view data);
std::string Sha1AsBase64ForEntitySpecificsHash(std::string_view data);
std::string Sha1AsBase64ForUniquePositionSuffix(std::string_view data);
}  // namespace syncer

namespace variations {
uint64_t Sha1ForEntropyProvider(std::string_view input);
}  // namespace variations

namespace viz {
std::array<uint8_t, crypto::obsolete::kSha1Size> Sha1ForPersistentCacheVersion(
    std::string_view product);
}  // namespace viz

namespace wallpaper {
std::string GetHexForWallpaperFilesId(
    const base::span<const uint8_t> files_id_unhashed);
}  // namespace wallpaper

namespace crypto::obsolete {

// This class is used for computing SHA-1 hashes and HMAC-SHA1 MACs, either
// one-shot via Sha1::Hash(), Sha1::SignHmac(), or Sha1::VerifyHmac(), or
// streaming via constructing a Sha1 instance, calling Update(), then calling
// Finish(). It cannot be constructed, nor can its one-shot methods be called,
// except by friends; to become a friend you must talk to a member of
// //CRYPTO_OWNERS. You should not use SHA-1 in new production code.
class CRYPTO_EXPORT Sha1 {
 public:
  static constexpr size_t kSize = kSha1Size;

  Sha1(const Sha1& other);
  Sha1(Sha1&& other);
  Sha1& operator=(const Sha1& other);
  Sha1& operator=(Sha1&& other);
  ~Sha1();

  void Update(std::string_view data);
  void Update(base::span<const uint8_t> data);

  void Finish(base::span<uint8_t, kSize> result);
  std::array<uint8_t, kSize> Finish();

  static Sha1 MakeSha1HasherForTesting();
  static std::array<uint8_t, kSize> HashForTesting(
      base::span<const uint8_t> data);

  // Computes an HMAC-SHA1 tag over `data` using `key`. Only for use in tests.
  static std::array<uint8_t, kSize> SignHmacForTesting(
      base::span<const uint8_t> key,
      base::span<const uint8_t> data);

  // Verifies that `hmac` is a valid HMAC-SHA1 tag over `data` using `key` in
  // constant time. Only for use in tests.
  [[nodiscard]] static bool VerifyHmacForTesting(
      base::span<const uint8_t> key,
      base::span<const uint8_t> data,
      base::span<const uint8_t, kSize> hmac);

 private:
  FRIEND_TEST_ALL_PREFIXES(Sha1Test, KnownAnswer);
  FRIEND_TEST_ALL_PREFIXES(Sha1Test, HmacKnownAnswer);
  FRIEND_TEST_ALL_PREFIXES(Sha1Test, HmacVerifyFailures);
  FRIEND_TEST_ALL_PREFIXES(Sha1Test, HmacEmptyInputs);

  // The friends listed here are the areas required to continue using SHA-1 for
  // compatibility with existing specs, on-disk data, or similar.
  friend std::string account_manager::Sha1AsHexForTokenHash(
      std::string_view data);
  friend std::string ash::Sha1ForBirchItemRemover(std::string_view identifier);
  friend std::string ash::ambient::GetCachedImageHash(std::string_view image);
  friend std::string ash::ambient::Sha1UrlAsHexEncodeForFilename(
      std::string_view url);
  friend std::string ash::login::GetHashedTosContent(
      std::string_view tos_content);
  friend std::string ash::login::Sha1AsHexForRefreshToken(
      std::string_view data);
  friend std::string
  ash::message_center_utils::Sha1ForGroupParentNotificationId(
      std::string_view data);
  friend std::array<uint8_t, crypto::obsolete::kSha1Size>
  ash::parent_access::HmacSha1ForParentAccessCode(
      base::span<const uint8_t> key,
      base::span<const uint8_t> data);
  friend std::string ash::quick_start::GetHashedAuthToken(
      std::string_view authentication_token);
  friend uint64_t autofill::StrToHash64Bit(std::string_view str);
  friend std::array<uint8_t, crypto::obsolete::kSha1Size>
  bookmarks_api::Sha1ForBookmarkApiUuid(std::string_view name);
  friend std::array<uint8_t, crypto::obsolete::kSha1Size>
  chromecast::Sha1ForHashUtil(std::string_view value);
  friend bool chromeos::onc::VerifyHmacSha1ForEncryptedOnc(
      base::span<const uint8_t> key,
      base::span<const uint8_t> data,
      base::span<const uint8_t, crypto::obsolete::kSha1Size> hmac);
  friend std::string component_updater::HashUsername(std::string_view username);
  friend std::string content::Sha1AsHexForCacheStorage(std::string_view data);
  friend std::string crx_file::id_util::HashedIdInHex(std::string_view id);
  friend std::array<uint8_t, crypto::obsolete::kSha1Size>
  device_management_storage::Sha1ForDeviceId(std::string_view machine_id);
  friend std::array<uint8_t, crypto::obsolete::kSha1Size>
  disk_cache::simple_util::Sha1ForEntryHashKey(std::string_view key);
  friend std::string enterprise::Sha1AsBase64UrlForProfileId(
      std::string_view data);
  friend std::string extensions::Sha1AsBase64ForExtensionProtocolEtag(
      std::string_view data);
  friend std::string gcm::Sha1AsHexForGServicesSettings(std::string_view data);
  friend std::array<uint8_t, crypto::obsolete::kSha1Size>
  gpu::gles2::Sha1ForProgramCache(base::span<const uint8_t> data);
  friend std::string image_fetcher::HashUrlToKeyForImageCache(
      std::string_view input);
  friend std::string ios::provider::Sha1AsHexForLensSapisidHash(
      std::string_view payload);
  friend std::array<uint8_t, crypto::obsolete::kSha1Size>
  lookalikes::Sha1ForHeuristicCohort(std::string_view hostname);
  friend std::array<uint8_t, crypto::obsolete::kSha1Size>
  media::Sha1ForCodecName(std::string_view codec_name);
  friend std::string net::ComputeSecWebSocketAccept(std::string_view key);
  friend std::array<uint8_t, crypto::obsolete::kSha1Size> net::Sha1ForWinTrust(
      base::span<const uint8_t> data);
  friend std::string
  request_header_integrity::Sha1AsBase64ForRequestHeaderIntegrity(
      std::string_view data);
  friend std::array<uint8_t, crypto::obsolete::kSha1Size>
  rlz_lib::Sha1ForMachineId(base::span<const uint8_t> data);
  friend std::string safe_browsing::Sha1ForExtensionJSCallStacks(
      std::string_view data);
  friend std::array<uint8_t, crypto::obsolete::kSha1Size>
  sandbox::policy::Sha1ForAppContainerProfileName(
      std::string_view appcontainer_id);
  friend std::string signin::Sha1AsBase64ForAccountInvestigator(
      std::string_view data);
  friend std::string syncer::InferGuidForLegacyBookmark(
      std::string_view originator_cache_guid,
      std::string_view originator_client_item_id);
  friend std::string syncer::Sha1AsBase64ForClientTagHash(
      std::string_view data);
  friend std::string syncer::Sha1AsBase64ForUniquePositionSuffix(
      std::string_view data);
  friend uint64_t variations::Sha1ForEntropyProvider(std::string_view input);
  friend std::array<uint8_t, crypto::obsolete::kSha1Size>
  viz::Sha1ForPersistentCacheVersion(std::string_view product);

  // TODO(crbug.com/457771366): Remove once play_terms_of_service_hash is
  // migrated to use SHA-256.
  friend std::string arc::GetSha1HashForArcPlayTermsOfService(
      std::string_view tos_content);

  // TODO(crbug.com/459863801): get rid of this.
  friend std::vector<uint8_t> kcer::internal::Sha1ForPkcs11Id(
      base::span<const uint8_t> data);

  // TODO(crbug.com/462463432): get rid of this once SHA-1 isn't used anymore
  // here.
  friend std::string metrics::Sha1AsHexForSystemProfile(std::string_view data);
  friend std::string metrics::Sha1ForUnsentLogStore(std::string_view data);

  // TODO(crbug.com/462463432): Remove once SHA-1 isn't used anymore for url
  // hashing.
  friend std::string content::GetHashedUrlPath(std::string_view url_path_value);

  // TODO(b/460489502): remove once SHA-1 is no longer used for hashing client
  // IDs.
  friend std::array<uint8_t, crypto::obsolete::kSha1Size>
  policy::Sha1ForDmTokenFilePath(std::string_view input);
  friend std::array<uint8_t, crypto::obsolete::kSha1Size>
  policy::Sha1ForMachineId(std::string_view input);

  // TODO(crbug.com/430344933): Remove once EntityMetadata::specifics_hash is
  // migrated off SHA-1.
  friend std::string syncer::Sha1AsBase64ForEntitySpecificsHash(
      std::string_view data);

  // TODO(crbug.com/458084930): get rid of this.
  friend std::string wallpaper::GetHexForWallpaperFilesId(
      const base::span<const uint8_t> files_id_unhashed);

  Sha1();
  static std::array<uint8_t, kSize> Hash(std::string_view data);
  static std::array<uint8_t, kSize> Hash(base::span<const uint8_t> data);

  // Computes an HMAC-SHA1 tag over `data` using `key`.
  static std::array<uint8_t, kSize> SignHmac(base::span<const uint8_t> key,
                                             base::span<const uint8_t> data);

  // Verifies that `hmac` is a valid HMAC-SHA1 tag over `data` using `key` in
  // constant time.
  [[nodiscard]] static bool VerifyHmac(base::span<const uint8_t> key,
                                       base::span<const uint8_t> data,
                                       base::span<const uint8_t, kSize> hmac);

  bssl::ScopedEVP_MD_CTX ctx_;
};

}  // namespace crypto::obsolete

#endif  // CRYPTO_OBSOLETE_SHA1_H_
