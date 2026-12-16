// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_BROWSER_ACTUATOR_LOCAL_ACTUATION_ENSURE_PROFILE_WINDOW_HANDLER_H_
#define CHROME_BROWSER_BROWSER_ACTUATOR_LOCAL_ACTUATION_ENSURE_PROFILE_WINDOW_HANDLER_H_

#include <memory>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"

namespace base {
class FilePath;
}  // namespace base

class Profile;

namespace browser_actuator {

class EnsureProfileWindowRequest;
class LocalActuationResponse;

// Handles `EnsureProfileWindow` requests on the UI sequence. Destroying the
// handler cancels any in-flight profile load callback so it skips opening or
// activating a window and drops its reply when the load completes or
// `ProfileManager` shuts down.
class EnsureProfileWindowHandler {
 public:
  using ReplyCallback = base::OnceCallback<void(LocalActuationResponse)>;
  using NewWindowCallback = base::RepeatingCallback<bool(Profile*)>;

  EnsureProfileWindowHandler();
  EnsureProfileWindowHandler(const EnsureProfileWindowHandler&) = delete;
  EnsureProfileWindowHandler& operator=(const EnsureProfileWindowHandler&) =
      delete;
  ~EnsureProfileWindowHandler();

  // Creates a handler using `new_window_callback` (returning true if a window
  // opened).
  static std::unique_ptr<EnsureProfileWindowHandler> CreateForTesting(
      NewWindowCallback new_window_callback);

  // Validates `request`, loads the requested regular profile if needed, and
  // either activates an existing normal browser window or opens a new empty
  // window before invoking `reply`.
  void Handle(const EnsureProfileWindowRequest& request, ReplyCallback reply);

 private:
  explicit EnsureProfileWindowHandler(NewWindowCallback new_window_callback);

  // Completes `Handle()` after `profile_path` finishes loading, invoking
  // `reply` with the outcome. `profile` may be null if loading failed.
  void OnProfileLoaded(base::FilePath profile_path,
                       ReplyCallback reply,
                       Profile* profile);

  SEQUENCE_CHECKER(sequence_checker_);

  const NewWindowCallback new_window_callback_;

  base::WeakPtrFactory<EnsureProfileWindowHandler> weak_ptr_factory_{this};
};

}  // namespace browser_actuator

#endif  // CHROME_BROWSER_BROWSER_ACTUATOR_LOCAL_ACTUATION_ENSURE_PROFILE_WINDOW_HANDLER_H_
