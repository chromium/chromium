// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/accessibility/screen_ai/screen_ai_library_provider.h"

#include <memory>

#include "base/notreached.h"
#include "base/test/gtest_util.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace screen_ai {

namespace {

// Two getters. The tests only set them and never call them. Their bodies
// differ, so that the linker cannot merge them into one function.
ScreenAILibraryProvider* GetNoLibraryProvider(content::BrowserContext*) {
  return nullptr;
}

ScreenAILibraryProvider* GetOtherLibraryProvider(content::BrowserContext*) {
  NOTREACHED();
}

}  // namespace

// The code that provides the library sets the getter at startup. A second call
// with the same getter changes nothing.
TEST(ScreenAILibraryProviderTest, SameGetterCanBeSetAgain) {
  ScopedLibraryProviderGetterForTesting getter(&GetNoLibraryProvider);
  SetLibraryProviderGetter(&GetNoLibraryProvider);
}

// The getter decides which library the service loads, so other code cannot
// replace it once it is set.
TEST(ScreenAILibraryProviderTest, AnotherGetterCannotReplaceTheGetter) {
  ScopedLibraryProviderGetterForTesting getter(&GetNoLibraryProvider);
  EXPECT_CHECK_DEATH(SetLibraryProviderGetter(&GetOtherLibraryProvider));
}

// A scoped getter puts back the getter that it replaced. So the scoped getter
// that was created last has to be destroyed first.
TEST(ScreenAILibraryProviderTest, ScopedGettersAreDestroyedInReverseOrder) {
  auto first = std::make_unique<ScopedLibraryProviderGetterForTesting>(
      &GetNoLibraryProvider);
  ScopedLibraryProviderGetterForTesting second(&GetOtherLibraryProvider);
  EXPECT_CHECK_DEATH(first.reset());
}

}  // namespace screen_ai
