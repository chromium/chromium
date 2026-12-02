// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/certificate_matching/auto_select_certificates.h"

#include <utility>

#include "components/certificate_matching/certificate_principal_pattern.h"
#include "net/cert/x509_certificate.h"

namespace certificate_matching {

namespace {

// Returns whether the client certificate matches any of the auto-selection
// filters. Returns false when there's no valid filter.
bool CertMatchesSelectionFilters(
    const net::ClientCertIdentity& client_cert,
    const base::ListValue& auto_selection_filters) {
  for (const auto& filter : auto_selection_filters) {
    if (!filter.is_dict()) {
      // The filter has a wrong format, so ignore it. Note that reporting of
      // schema violations, like this, to UI is already implemented in the
      // policy handler - see configuration_policy_handler_list_factory.cc.
      continue;
    }
    auto issuer_pattern = CertificatePrincipalPattern::ParseFromOptionalDict(
        filter.GetDict().FindDict("ISSUER"), "CN", "L", "O", "OU");
    auto subject_pattern = CertificatePrincipalPattern::ParseFromOptionalDict(
        filter.GetDict().FindDict("SUBJECT"), "CN", "L", "O", "OU");

    if (issuer_pattern.Matches(client_cert.certificate()->issuer()) &&
        subject_pattern.Matches(client_cert.certificate()->subject())) {
      return true;
    }
  }
  return false;
}

}  // namespace

SelectCertificatesResult::SelectCertificatesResult() = default;
SelectCertificatesResult::SelectCertificatesResult(
    SelectCertificatesResult&&) noexcept = default;
SelectCertificatesResult& SelectCertificatesResult::operator=(
    SelectCertificatesResult&&) noexcept = default;
SelectCertificatesResult::~SelectCertificatesResult() = default;

SelectCertificatesResult AutoSelectCertificates(
    const base::ListValue& auto_selection_filters,
    net::ClientCertIdentityList client_certs) {
  SelectCertificatesResult result;
  for (auto& client_cert : client_certs) {
    if (CertMatchesSelectionFilters(*client_cert, auto_selection_filters)) {
      result.matching_client_certs.push_back(std::move(client_cert));
    } else {
      result.nonmatching_client_certs.push_back(std::move(client_cert));
    }
  }
  return result;
}

}  // namespace certificate_matching
