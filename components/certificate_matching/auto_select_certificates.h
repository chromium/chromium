// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_CERTIFICATE_MATCHING_AUTO_SELECT_CERTIFICATES_H_
#define COMPONENTS_CERTIFICATE_MATCHING_AUTO_SELECT_CERTIFICATES_H_

#include "base/component_export.h"
#include "base/values.h"
#include "net/ssl/client_cert_identity.h"

namespace certificate_matching {

// Result of partitioning client certificates against auto-selection filters.
struct COMPONENT_EXPORT(CERTIFICATE_MATCHING) SelectCertificatesResult {
  SelectCertificatesResult();
  SelectCertificatesResult(const SelectCertificatesResult&) = delete;
  SelectCertificatesResult& operator=(const SelectCertificatesResult&) = delete;
  SelectCertificatesResult(SelectCertificatesResult&&) noexcept;
  SelectCertificatesResult& operator=(SelectCertificatesResult&&) noexcept;
  ~SelectCertificatesResult();

  net::ClientCertIdentityList matching_client_certs;
  net::ClientCertIdentityList nonmatching_client_certs;
};

// Partitions `client_certs` according to `auto_selection_filters` (where each
// item corresponds to the "filter" dictionary of an
// AutoSelectCertificateForUrls rule). Returns a `SelectCertificatesResult`
// with certificates matching any filter in `matching_client_certs`, and the
// rest in `nonmatching_client_certs`.
COMPONENT_EXPORT(CERTIFICATE_MATCHING)
SelectCertificatesResult AutoSelectCertificates(
    const base::ListValue& auto_selection_filters,
    net::ClientCertIdentityList client_certs);

}  // namespace certificate_matching

#endif  // COMPONENTS_CERTIFICATE_MATCHING_AUTO_SELECT_CERTIFICATES_H_
