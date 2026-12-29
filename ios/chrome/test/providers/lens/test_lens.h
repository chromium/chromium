// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_TEST_PROVIDERS_LENS_TEST_LENS_H_
#define IOS_CHROME_TEST_PROVIDERS_LENS_TEST_LENS_H_

namespace ios::provider::test {

// Scoped helper that overrides `ios::provider::IsLensSupported()` in unit tests
// and restores the previous value on destruction.
class ScopedLensSupported {
 public:
  explicit ScopedLensSupported(bool supported);
  ScopedLensSupported(const ScopedLensSupported&) = delete;
  ScopedLensSupported& operator=(const ScopedLensSupported&) = delete;
  ~ScopedLensSupported();

 private:
  bool previous_supported_;
};

}  // namespace ios::provider::test

#endif  // IOS_CHROME_TEST_PROVIDERS_LENS_TEST_LENS_H_
