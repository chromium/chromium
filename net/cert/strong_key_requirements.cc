// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/cert/strong_key_requirements.h"

#include <atomic>
#include <string>
#include <string_view>

#include "base/strings/string_util.h"
#include "base/time/time.h"
#include "net/base/url_util.h"
#include "net/cert/asn1_util.h"
#include "net/cert/preloaded_strong_keys_data.h"
#include "net/cert/preloaded_strong_keys_source.h"
#include "net/cert/x509_certificate.h"
#include "net/cert/x509_util.h"
#include "third_party/boringssl/src/include/openssl/evp.h"
#include "third_party/boringssl/src/include/openssl/nid.h"
#include "third_party/boringssl/src/pki/input.h"
#include "third_party/boringssl/src/pki/verify_signed_data.h"

namespace net {

namespace {

// Atomic overrides for testing. CertVerifyProcBuiltin may query these from
// worker threads.
constinit std::atomic<const PreloadedStrongKeysSource*>
    g_strong_keys_source_override{nullptr};
constinit std::atomic<bool> g_always_timely_for_testing{false};

bool IsBuildTimely(base::Time current_time) {
  if (g_always_timely_for_testing.load(std::memory_order_acquire)) {
    return true;
  }
  const base::Time build_time = GetPreloadedStrongKeysBuildTime();
  // Match HSTS, CT, and static key pinning timeliness (10 weeks).
  return (current_time - build_time).InDays() < 70;
}

std::string NormalizeHost(std::string_view host) {
  std::string lowered_host = base::ToLowerASCII(host);
  if (!IsCanonicalizedHostCompliant(lowered_host)) {
    return std::string();
  }

  size_t trailing_dot_found = lowered_host.find_last_not_of('.');
  if (trailing_dot_found == std::string::npos) {
    return std::string();
  }
  lowered_host.resize(trailing_dot_found + 1);
  return lowered_host;
}

bool HasStrongPublicKey(const CRYPTO_BUFFER* cert_buffer) {
  std::string_view spki;
  if (!asn1::ExtractSPKIFromDERCert(
          x509_util::CryptoBufferAsStringPiece(cert_buffer), &spki)) {
    return false;
  }

  bssl::UniquePtr<EVP_PKEY> public_key;
  if (!bssl::ParsePublicKey(bssl::der::Input(spki), &public_key)) {
    return false;
  }

  return IsStrongPublicKey(public_key.get());
}

}  // namespace

bool IsStrongPublicKey(const EVP_PKEY* public_key) {
  if (!public_key) {
    return false;
  }

  switch (EVP_PKEY_id(public_key)) {
    case EVP_PKEY_RSA: {
      static constexpr int kMinStrongRsaModulusBits = 3072;
      return EVP_PKEY_bits(public_key) >= kMinStrongRsaModulusBits;
    }
    case EVP_PKEY_EC: {
      int curve_nid = EVP_PKEY_get_ec_curve_nid(public_key);
      return curve_nid == NID_secp384r1 || curve_nid == NID_secp521r1;
    }
    case EVP_PKEY_ML_DSA_44:
    case EVP_PKEY_ML_DSA_65:
    case EVP_PKEY_ML_DSA_87:
      return true;
    default:
      return false;
  }
}

bool HasOnlyStrongPublicKeys(const X509Certificate& chain) {
  for (const auto& cert_buffer : chain.cert_buffers()) {
    if (!HasStrongPublicKey(cert_buffer.get())) {
      return false;
    }
  }
  return true;
}

bool RequiresStrongKey(std::string_view host, base::Time current_time) {
  if (!IsBuildTimely(current_time)) {
    return false;
  }

  const PreloadedStrongKeysSource* source =
      g_strong_keys_source_override.load(std::memory_order_acquire);
  if (!source) {
    source = GetCompiledPreloadedStrongKeysSource();
  }
  if (!source) {
    return false;
  }

  std::string normalized_host = NormalizeHost(host);
  if (normalized_host.empty()) {
    return false;
  }

  std::string_view search_hostname = normalized_host;
  while (true) {
    const PreloadedStrongKeysSource::Entry* entry =
        source->find_host(search_hostname);
    if (entry &&
        (entry->include_subdomains || search_hostname == normalized_host)) {
      return true;
    }
    size_t dot_pos = search_hostname.find('.');
    if (dot_pos == std::string_view::npos) {
      return false;
    }
    search_hostname = search_hostname.substr(dot_pos + 1);
  }
}

bool CheckStrongKeyRequirement(std::string_view host,
                               const X509Certificate* cert_chain,
                               base::Time current_time) {
  if (!RequiresStrongKey(host, current_time)) {
    return true;
  }
  return cert_chain && HasOnlyStrongPublicKeys(*cert_chain);
}

void SetPreloadedStrongKeysSourceForTesting(
    const PreloadedStrongKeysSource* source,
    bool always_timely_for_testing) {
  g_always_timely_for_testing.store(always_timely_for_testing,
                                    std::memory_order_release);
  g_strong_keys_source_override.store(source, std::memory_order_release);
}

}  // namespace net
