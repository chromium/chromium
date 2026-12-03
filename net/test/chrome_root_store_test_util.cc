// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/test/chrome_root_store_test_util.h"

#include "base/strings/string_view_util.h"
#include "crypto/keypair.h"
#include "net/cert/root_store_proto_lite/signer_set.pb.h"
#include "net/cert/x509_util.h"

namespace net::test {

namespace {

chrome_root_store::Signer* FillSignerSetSigner(
    chrome_root_store::Signer* signer,
    base::span<const uint8_t> log_id,
    std::string_view operator_name) {
  signer->set_friendly_name(x509_util::RelativeOidToString(log_id));
  signer->set_base_id(x509_util::RelativeOidToString(log_id));
  // Signer will be returned with a well-formed key that tests do not have the
  // private key for, which is good enough for most tests. Tests that actually
  // need to test signature verification can set the key field on the returned
  // object to their chosen key.
  signer->set_key(base::as_string_view(MakeTestMtcCaKey()));
  signer->set_realm(chrome_root_store::REALM_PUBLICLY_TRUSTED);
  signer->set_signature_algorithm(
      chrome_root_store::SIGNATURE_ALGORITHM_ML_DSA44);

  auto* state = signer->add_state_history();
  state->set_state(chrome_root_store::STATE_USABLE);
  state->mutable_state_start()->set_seconds(1);

  auto* operator_entry = signer->add_operator_history();
  operator_entry->set_name(operator_name);
  operator_entry->mutable_operator_start()->set_seconds(1);

  return signer;
}

}  // namespace

chrome_root_store::Signer* AddSignerSetIssuer(
    chrome_root_store::SignerSet& signer_set,
    base::span<const uint8_t> log_id,
    std::string_view operator_name,
    std::optional<int32_t> crs_root_id) {
  auto* issuer =
      FillSignerSetSigner(signer_set.add_issuers(), log_id, operator_name);
  issuer->set_type(chrome_root_store::SIGNER_TYPE_ISSUER);
  issuer->set_spec_version(chrome_root_store::SPEC_VERSION_DRAFT07);
  if (crs_root_id) {
    issuer->set_crs_root_id(*crs_root_id);
  }

  return issuer;
}

chrome_root_store::Signer* AddSignerSetMirror(
    chrome_root_store::SignerSet& signer_set,
    base::span<const uint8_t> log_id,
    std::string_view operator_name) {
  auto* mirror =
      FillSignerSetSigner(signer_set.add_mirrors(), log_id, operator_name);
  mirror->set_type(chrome_root_store::SIGNER_TYPE_MIRROR);
  return mirror;
}

std::vector<uint8_t> MakeTestMtcCaKey() {
  // The fixed seed consists of 32 increasing bytes.
  static constexpr uint8_t kSeed[32] = {
      0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
      0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15,
      0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f};
  return crypto::keypair::PrivateKey::FromMldsa44PrivateKey(kSeed)
      .ToSubjectPublicKeyInfo();
}

}  // namespace net::test
