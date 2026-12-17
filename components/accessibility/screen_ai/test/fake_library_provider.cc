// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/accessibility/screen_ai/test/fake_library_provider.h"

#include <memory>
#include <utility>

#include "base/callback_list.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "components/accessibility/screen_ai/screen_ai_library_provider.h"
#include "content/public/browser/browser_context.h"

namespace screen_ai {

namespace {

// The key of the library provider that a test gives to a browser context.
constexpr const void* kLibraryProviderKey = &kLibraryProviderKey;

}  // namespace

FakeLibraryProvider::FakeLibraryProvider() = default;

FakeLibraryProvider::~FakeLibraryProvider() = default;

base::FilePath FakeLibraryProvider::GetBinaryPath() const {
  return base::FilePath();
}

void FakeLibraryProvider::RecordUsage() {}

base::CallbackListSubscription FakeLibraryProvider::EnsureLibraryAvailable(
    base::OnceCallback<void(bool)> callback) {
  ++library_request_count_;
  return {};
}

FakeLibraryProvider& AddFakeLibraryProvider(content::BrowserContext* context) {
  auto provider = std::make_unique<FakeLibraryProvider>();
  FakeLibraryProvider& provider_ref = *provider;
  context->SetUserData(kLibraryProviderKey, std::move(provider));
  return provider_ref;
}

ScreenAILibraryProvider* GetFakeLibraryProvider(
    content::BrowserContext* context) {
  return static_cast<FakeLibraryProvider*>(
      context->GetUserData(kLibraryProviderKey));
}

}  // namespace screen_ai
