// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/cert/strong_key_requirements_test_util.h"

#include <string>
#include <string_view>
#include <vector>

#include "base/check.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/strcat.h"
#include "net/cert/preloaded_strong_keys_source.h"
#include "net/cert/strong_key_requirements.h"
#include "net/cert/x509_certificate.h"
#include "net/test/cert_builder.h"
#include "net/test/test_data_directory.h"

namespace net {

namespace {

namespace test_default {
#include "net/cert/preloaded_strong_keys_static_unittest_default.h"
}  // namespace test_default

scoped_refptr<X509Certificate> CreateCertChainWithKeys(
    const std::vector<std::string>& dns_names,
    std::string_view key_prefix) {
  auto [leaf, intermediate, root] = CertBuilder::CreateSimpleChain3();
  leaf->SetSubjectAltNames(dns_names, /*ip_addresses=*/{});
  CHECK(leaf->UseKeyFromFile(GetTestCertsDirectory().AppendASCII(
      base::StrCat({key_prefix, "-1.key"}))));
  CHECK(intermediate->UseKeyFromFile(GetTestCertsDirectory().AppendASCII(
      base::StrCat({key_prefix, "-2.key"}))));
  CHECK(root->UseKeyFromFile(GetTestCertsDirectory().AppendASCII(
      base::StrCat({key_prefix, "-3.key"}))));
  return leaf->GetX509CertificateFullChain();
}

}  // namespace

ScopedPreloadedStrongKeysSource::ScopedPreloadedStrongKeysSource(
    bool always_timely_for_testing) {
  SetPreloadedStrongKeysSourceForTesting(
      &test_default::kPreloadedStrongKeysSource, always_timely_for_testing);
}

ScopedPreloadedStrongKeysSource::~ScopedPreloadedStrongKeysSource() {
  SetPreloadedStrongKeysSourceForTesting(nullptr,
                                         /*always_timely_for_testing=*/false);
}

scoped_refptr<X509Certificate> CreateStrongKeyCertChainForTesting(
    const std::vector<std::string>& dns_names) {
  return CreateCertChainWithKeys(dns_names, "ec-secp384r1");
}

scoped_refptr<X509Certificate> CreateWeakKeyCertChainForTesting(
    const std::vector<std::string>& dns_names) {
  return CreateCertChainWithKeys(dns_names, "ec-prime256v1");
}

}  // namespace net
