// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/accessibility/screen_ai/screen_ai_library_provider.h"

#include "base/check.h"
#include "base/check_is_test.h"
#include "base/check_op.h"

namespace screen_ai {

namespace {

LibraryProviderGetter g_library_provider_getter = nullptr;

}  // namespace

ScreenAILibraryProvider* GetLibraryProviderForBrowserContext(
    content::BrowserContext* context) {
  CHECK(context);
  CHECK(g_library_provider_getter)
      << "SetLibraryProviderGetter() was not called.";
  return g_library_provider_getter(context);
}

void SetLibraryProviderGetter(LibraryProviderGetter getter) {
  CHECK(getter);
  if (g_library_provider_getter) {
    // The getter decides which library the service loads, so nothing can
    // replace it once it is set.
    CHECK_EQ(g_library_provider_getter, getter);
    return;
  }
  g_library_provider_getter = getter;
}

ScopedLibraryProviderGetterForTesting::ScopedLibraryProviderGetterForTesting(
    LibraryProviderGetter getter)
    : getter_(getter), previous_getter_(g_library_provider_getter) {
  CHECK_IS_TEST();
  CHECK(getter_);
  g_library_provider_getter = getter_;
}

ScopedLibraryProviderGetterForTesting::
    ~ScopedLibraryProviderGetterForTesting() {
  // Fails if another scoped getter was created later and still exists.
  CHECK_EQ(g_library_provider_getter, getter_);
  g_library_provider_getter = previous_getter_;
}

}  // namespace screen_ai
