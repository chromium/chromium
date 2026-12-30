// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_MEDIA_ROUTER_COMMON_PROVIDERS_CAST_CERTIFICATE_NET_TRUST_STORE_H_
#define COMPONENTS_MEDIA_ROUTER_COMMON_PROVIDERS_CAST_CERTIFICATE_NET_TRUST_STORE_H_

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "base/check.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "net/cert/x509_util.h"
#include "third_party/boringssl/src/pki/cert_errors.h"
#include "third_party/boringssl/src/pki/trust_store.h"
#include "third_party/boringssl/src/pki/trust_store_in_memory.h"
#include "third_party/openscreen/src/cast/common/public/trust_store.h"

namespace cast_certificate {

class NetTrustStore final : public openscreen::cast::TrustStore {
 public:
  using openscreen::cast::TrustStore::CertificatePathResult;

  NetTrustStore();
  // Wraps an existing trust store without taking ownership. NetTrustStore
  // does no locking: the caller must ensure `borrowed_store` outlives this
  // NetTrustStore and is not concurrently modified during lookups (for
  // cast_certificate::CastTrustStore, keep usage scoped to AccessInstance()).
  explicit NetTrustStore(bssl::TrustStore* borrowed_store);

  NetTrustStore(const NetTrustStore&) = delete;
  NetTrustStore& operator=(const NetTrustStore&) = delete;

  ~NetTrustStore() override;

  // Adds a trust anchor given a DER-encoded certificate from static storage.
  // Only valid when this instance owns its backing trust store.
  template <size_t N>
  void AddAnchor(const uint8_t (&data)[N]) {
    AddAnchor(UNSAFE_TODO(base::span<const uint8_t>(data, N)));
  }

  void AddAnchor(base::span<const uint8_t> data);

  openscreen::ErrorOr<CertificatePathResult> FindCertificatePath(
      const std::vector<std::string>& der_certs,
      const openscreen::cast::DateTime& time) override;

  openscreen::ErrorOr<CertificatePathResult> FindCrlSignerPath(
      const std::vector<std::string>& der_certs,
      const openscreen::cast::DateTime& time) override;

 private:
  // `store_` may point to `owned_store_`, so keep it declared afterwards to
  // avoid dangling pointers during destruction.
  std::unique_ptr<bssl::TrustStoreInMemory> owned_store_;
  raw_ptr<bssl::TrustStore> store_;
};

}  // namespace cast_certificate

#endif  // COMPONENTS_MEDIA_ROUTER_COMMON_PROVIDERS_CAST_CERTIFICATE_NET_TRUST_STORE_H_
