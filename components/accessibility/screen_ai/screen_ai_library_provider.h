// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ACCESSIBILITY_SCREEN_AI_SCREEN_AI_LIBRARY_PROVIDER_H_
#define COMPONENTS_ACCESSIBILITY_SCREEN_AI_SCREEN_AI_LIBRARY_PROVIDER_H_

#include "base/callback_list.h"
#include "base/files/file_path.h"
#include "base/functional/callback_forward.h"

namespace content {
class BrowserContext;
}

namespace screen_ai {

// Gives the Screen AI service handlers access to the Screen AI library,
// without them knowing how the library is downloaded and installed.
class ScreenAILibraryProvider {
 public:
  // Returns the path of the library binary, or an empty path if the library is
  // not available on the device yet.
  virtual base::FilePath GetBinaryPath() const = 0;

  // Records that the library is used now, so that it stays installed.
  virtual void RecordUsage() = 0;

  // Makes sure that the library is on the device. Downloads it if needed, also
  // when an earlier download has failed. Runs `callback` with true when the
  // library is available, or with false when it could not be downloaded. This
  // can happen before this function returns.
  //
  // `callback` can call this function again, for example to try once more
  // after a failure. That request waits for a new download.
  //
  // `callback` does not run after the returned subscription is destroyed. The
  // download continues in that case.
  virtual base::CallbackListSubscription EnsureLibraryAvailable(
      base::OnceCallback<void(bool)> callback) = 0;

 protected:
  // The users of a provider do not own it.
  virtual ~ScreenAILibraryProvider() = default;
};

// Returns the library provider of the service handlers of `context`, or null
// if `context` has no service handlers, like the System profile. `context`
// must not be null. The service handler factories use this, so that they do
// not depend on how the library is provided.
ScreenAILibraryProvider* GetLibraryProviderForBrowserContext(
    content::BrowserContext* context);

// Sets how `GetLibraryProviderForBrowserContext()` finds the provider.
// `getter` must not be null. The code that provides the library sets it at
// startup, before any service handler is created. The getter cannot be
// changed later: another call must give the same function.
using LibraryProviderGetter =
    ScreenAILibraryProvider* (*)(content::BrowserContext*);
void SetLibraryProviderGetter(LibraryProviderGetter getter);

// Replaces the getter while it exists, also when none is set. Only for tests.
// `getter` must not be null, so this cannot clear the getter. While it exists,
// `SetLibraryProviderGetter()` accepts only `getter`.
//
// Creating a `TestingProfile` sets the getter of the browser. This is also
// true for an off-the-record profile, like the one that
// `GetPrimaryOTRProfile(true)` creates. With a fake getter in place, that
// fails the check in `SetLibraryProviderGetter()`. So a test must create its
// profiles before it replaces the getter with a fake one.
//
// Objects of this class must be destroyed in the reverse order of their
// creation.
class ScopedLibraryProviderGetterForTesting {
 public:
  explicit ScopedLibraryProviderGetterForTesting(LibraryProviderGetter getter);
  ScopedLibraryProviderGetterForTesting(
      const ScopedLibraryProviderGetterForTesting&) = delete;
  ScopedLibraryProviderGetterForTesting& operator=(
      const ScopedLibraryProviderGetterForTesting&) = delete;
  ~ScopedLibraryProviderGetterForTesting();

 private:
  const LibraryProviderGetter getter_;
  const LibraryProviderGetter previous_getter_;
};

}  // namespace screen_ai

#endif  // COMPONENTS_ACCESSIBILITY_SCREEN_AI_SCREEN_AI_LIBRARY_PROVIDER_H_
