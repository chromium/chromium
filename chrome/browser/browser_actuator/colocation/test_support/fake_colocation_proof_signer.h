// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_BROWSER_ACTUATOR_COLOCATION_TEST_SUPPORT_FAKE_COLOCATION_PROOF_SIGNER_H_
#define CHROME_BROWSER_BROWSER_ACTUATOR_COLOCATION_TEST_SUPPORT_FAKE_COLOCATION_PROOF_SIGNER_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "chrome/browser/browser_actuator/colocation/colocation_proof_signer.h"

namespace browser_actuator {

// `ColocationProofSigner` for tests. Returns the keysets and signatures it is
// given.
class FakeColocationProofSigner : public ColocationProofSigner {
 public:
  using SignCallback =
      base::OnceCallback<void(std::optional<ColocationSignature>)>;

  FakeColocationProofSigner();
  FakeColocationProofSigner(const FakeColocationProofSigner&) = delete;
  FakeColocationProofSigner& operator=(const FakeColocationProofSigner&) =
      delete;
  ~FakeColocationProofSigner() override;

  // ColocationProofSigner:
  void EnsureKeyPublished() override;
  void Sign(base::span<const uint8_t> payload, SignCallback callback) override;
  void DeleteKey() override;

  // Runs `callback` on each `EnsureKeyPublished()` call.
  void SetOnEnsureKeyPublished(base::RepeatingClosure callback);

  // Runs `callback` on each `DeleteKey()` call.
  void SetOnDeleteKey(base::RepeatingClosure callback);

  // Sets the keyset and signature `Sign()` returns. Undoes
  // `SetReturnNullopt(true)`.
  void SetSigningKey(base::span<const uint8_t> keyset,
                     base::span<const uint8_t> der_signature);

  // If true, `Sign()` runs its callback with `std::nullopt`. `Sign()` also does
  // so while no signing key is set.
  void SetReturnNullopt(bool return_nullopt);

  // If true, `Sign()` holds its callback until `ResolvePendingSign()`. Takes
  // precedence over `SetReturnNullopt()`.
  void SetDeferSign(bool defer_sign);

  // Runs the held callback at `index`, in `Sign()` call order, with `result`.
  // Each held callback can be run once.
  void ResolvePendingSign(size_t index,
                          std::optional<ColocationSignature> result);

  int ensure_key_published_call_count() const {
    return ensure_key_published_call_count_;
  }
  int delete_key_call_count() const { return delete_key_call_count_; }
  // Returns how many `Sign()` calls were held, including those already run.
  size_t deferred_sign_count() const { return deferred_callbacks_.size(); }
  int sign_call_count() const { return sign_call_count_; }
  const std::vector<uint8_t>& last_signed_payload() const {
    return last_signed_payload_;
  }

 private:
  base::RepeatingClosure on_ensure_key_published_;
  base::RepeatingClosure on_delete_key_;
  std::vector<uint8_t> signing_keyset_;
  std::vector<uint8_t> signature_;
  bool return_nullopt_ = false;
  bool defer_sign_ = false;
  std::vector<SignCallback> deferred_callbacks_;
  int ensure_key_published_call_count_ = 0;
  int delete_key_call_count_ = 0;
  int sign_call_count_ = 0;
  std::vector<uint8_t> last_signed_payload_;
};

}  // namespace browser_actuator

#endif  // CHROME_BROWSER_BROWSER_ACTUATOR_COLOCATION_TEST_SUPPORT_FAKE_COLOCATION_PROOF_SIGNER_H_
