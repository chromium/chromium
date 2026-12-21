// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_METRICS_VARIATIONS_SESSION_H_
#define CHROME_BROWSER_ANDROID_METRICS_VARIATIONS_SESSION_H_

#include "base/callback_list.h"
#include "base/functional/callback_forward.h"

namespace chrome::android {

// Returns true once `JNI_VariationsSession_StartVariationsSession()` has
// completed (after any Android restrict mode has been applied to
// `VariationsService`).
bool IsVariationsSessionStarted();

// Registers `callback` to be run when
// `JNI_VariationsSession_StartVariationsSession()` completes. Not invoked if
// the session has already started.
base::CallbackListSubscription RegisterVariationsSessionStartedCallback(
    base::RepeatingClosure callback);

// Overrides the started state or fires callbacks in unit tests.
void SetVariationsSessionStartedForTesting(bool started);
void NotifyVariationsSessionStartedForTesting();

}  // namespace chrome::android

#endif  // CHROME_BROWSER_ANDROID_METRICS_VARIATIONS_SESSION_H_
