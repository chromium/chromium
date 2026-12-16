// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/colocation/test_support/fake_colocation_proof_signer.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/functional/callback.h"

namespace browser_actuator {

FakeColocationProofSigner::FakeColocationProofSigner() = default;

FakeColocationProofSigner::~FakeColocationProofSigner() = default;

void FakeColocationProofSigner::EnsureKeyPublished() {
  ++ensure_key_published_call_count_;
  if (on_ensure_key_published_) {
    on_ensure_key_published_.Run();
  }
}

void FakeColocationProofSigner::Sign(base::span<const uint8_t> payload,
                                     SignCallback callback) {
  ++sign_call_count_;
  last_signed_payload_ = base::ToVector(payload);

  if (defer_sign_) {
    deferred_callbacks_.push_back(std::move(callback));
    return;
  }

  if (return_nullopt_ || signing_keyset_.empty()) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  std::move(callback).Run(ColocationSignature(signing_keyset_, signature_));
}

void FakeColocationProofSigner::DeleteKey() {
  ++delete_key_call_count_;
  signing_keyset_.clear();
  signature_.clear();
  if (on_delete_key_) {
    on_delete_key_.Run();
  }
}

void FakeColocationProofSigner::SetOnEnsureKeyPublished(
    base::RepeatingClosure callback) {
  on_ensure_key_published_ = std::move(callback);
}

void FakeColocationProofSigner::SetOnDeleteKey(
    base::RepeatingClosure callback) {
  on_delete_key_ = std::move(callback);
}

void FakeColocationProofSigner::SetSigningKey(
    base::span<const uint8_t> keyset,
    base::span<const uint8_t> der_signature) {
  signing_keyset_ = base::ToVector(keyset);
  signature_ = base::ToVector(der_signature);
  return_nullopt_ = false;
}

void FakeColocationProofSigner::SetReturnNullopt(bool return_nullopt) {
  return_nullopt_ = return_nullopt;
}

void FakeColocationProofSigner::SetDeferSign(bool defer_sign) {
  defer_sign_ = defer_sign;
}

void FakeColocationProofSigner::ResolvePendingSign(
    size_t index,
    std::optional<ColocationSignature> result) {
  CHECK_LT(index, deferred_callbacks_.size());
  CHECK(deferred_callbacks_[index]);
  std::move(deferred_callbacks_[index]).Run(std::move(result));
}

}  // namespace browser_actuator
