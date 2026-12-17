// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ACCESSIBILITY_SCREEN_AI_TEST_FAKE_LIBRARY_PROVIDER_H_
#define COMPONENTS_ACCESSIBILITY_SCREEN_AI_TEST_FAKE_LIBRARY_PROVIDER_H_

#include "base/callback_list.h"
#include "base/files/file_path.h"
#include "base/functional/callback_forward.h"
#include "base/supports_user_data.h"
#include "components/accessibility/screen_ai/screen_ai_library_provider.h"

namespace content {
class BrowserContext;
}  // namespace content

namespace screen_ai {

// A library provider without a library. It counts the requests for the
// library and never answers them. The browser context that gets it owns it.
class FakeLibraryProvider : public ScreenAILibraryProvider,
                            public base::SupportsUserData::Data {
 public:
  FakeLibraryProvider();
  FakeLibraryProvider(const FakeLibraryProvider&) = delete;
  FakeLibraryProvider& operator=(const FakeLibraryProvider&) = delete;
  ~FakeLibraryProvider() override;

  // ScreenAILibraryProvider:
  base::FilePath GetBinaryPath() const override;
  void RecordUsage() override;
  base::CallbackListSubscription EnsureLibraryAvailable(
      base::OnceCallback<void(bool)> callback) override;

  int library_request_count() const { return library_request_count_; }

 private:
  int library_request_count_ = 0;
};

// Gives `context` a library provider and returns it. `context` must not be
// null, and it owns the provider.
FakeLibraryProvider& AddFakeLibraryProvider(content::BrowserContext* context);

// The getter that the tests register with
// `ScopedLibraryProviderGetterForTesting`. Returns the library provider that
// the test gave to `context`, or null if it gave none. `context` must not be
// null.
ScreenAILibraryProvider* GetFakeLibraryProvider(
    content::BrowserContext* context);

}  // namespace screen_ai

#endif  // COMPONENTS_ACCESSIBILITY_SCREEN_AI_TEST_FAKE_LIBRARY_PROVIDER_H_
