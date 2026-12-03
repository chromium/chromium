// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_CONNECTORS_DEVICE_TRUST_ATTESTATION_ANDROID_TEST_SCOPED_FAKE_ATTESTATION_TOKEN_GENERATOR_H_
#define CHROME_BROWSER_ENTERPRISE_CONNECTORS_DEVICE_TRUST_ATTESTATION_ANDROID_TEST_SCOPED_FAKE_ATTESTATION_TOKEN_GENERATOR_H_

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/android/scoped_java_ref.h"

namespace enterprise_connectors {

// Installs a fake Java `AttestationTokenGeneratorDelegate` that returns the
// given result, or a null result object if `return_null_result` is true. The
// previously installed delegate is restored on destruction, similar to
// `base::AutoReset`.
class ScopedFakeAttestationTokenGenerator {
 public:
  ScopedFakeAttestationTokenGenerator(std::optional<std::vector<uint8_t>> token,
                                      std::optional<std::string> error_message,
                                      bool return_null_result = false);

  ScopedFakeAttestationTokenGenerator(
      const ScopedFakeAttestationTokenGenerator&) = delete;
  ScopedFakeAttestationTokenGenerator& operator=(
      const ScopedFakeAttestationTokenGenerator&) = delete;

  ~ScopedFakeAttestationTokenGenerator();

 private:
  base::android::ScopedJavaGlobalRef<jobject> previous_delegate_;
};

}  // namespace enterprise_connectors

#endif  // CHROME_BROWSER_ENTERPRISE_CONNECTORS_DEVICE_TRUST_ATTESTATION_ANDROID_TEST_SCOPED_FAKE_ATTESTATION_TOKEN_GENERATOR_H_
