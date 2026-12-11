// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SYNC_NIGORI_REQUIRED_PASSPHRASE_VERIFIER_IMPL_H_
#define COMPONENTS_SYNC_NIGORI_REQUIRED_PASSPHRASE_VERIFIER_IMPL_H_

#include <memory>
#include <string>

#include "components/sync/engine/required_passphrase_verifier.h"
#include "components/sync/model/crypto/key_derivation_params.h"
#include "components/sync/protocol/encryption.pb.h"

namespace syncer {

class CustomPassphraseBootstrapToken;

class RequiredPassphraseVerifierImpl : public RequiredPassphraseVerifier {
 public:
  // If `allow_bootstrap_token` is false, `IsValidDecryptionBootstrapToken()`
  // always returns false (used for passphrase types that only permit
  // interactive passphrase entry, such as `IMPLICIT_PASSPHRASE`).
  //
  // TODO(crbug.com/595919201): Remove `allow_bootstrap_token` once
  // `IMPLICIT_PASSPHRASE` support is removed.
  RequiredPassphraseVerifierImpl(KeyDerivationParams derivation_params,
                                 sync_pb::EncryptedData pending_keys,
                                 bool allow_bootstrap_token);

  RequiredPassphraseVerifierImpl(const RequiredPassphraseVerifierImpl&) =
      delete;
  RequiredPassphraseVerifierImpl& operator=(
      const RequiredPassphraseVerifierImpl&) = delete;

  ~RequiredPassphraseVerifierImpl() override;

  // RequiredPassphraseVerifier:
  bool IsValidDecryptionPassphrase(const std::string& passphrase) override;
  bool IsValidDecryptionBootstrapToken(
      const CustomPassphraseBootstrapToken& bootstrap_token) override;
  std::unique_ptr<RequiredPassphraseVerifier> Clone() const override;

 private:
  const KeyDerivationParams derivation_params_;
  const sync_pb::EncryptedData pending_keys_;
  const bool allow_bootstrap_token_;
};

}  // namespace syncer

#endif  // COMPONENTS_SYNC_NIGORI_REQUIRED_PASSPHRASE_VERIFIER_IMPL_H_
