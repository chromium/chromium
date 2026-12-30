// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import UIKit

// Keeps Chrome running in the background until `run(_:)` returns or iOS runs
// out of background time.
@MainActor
final class LiveActivityBackgroundTask {
  // Called on the main actor when iOS runs out of background time, just before
  // the background task ends. `end()` clears it.
  var onExpiration: (() -> Void)?

  // Whether iOS ran out of background time before the work was done.
  private(set) var isExpired = false

  // The UIKit background task, or `.invalid` after it has ended.
  private var identifier: UIBackgroundTaskIdentifier = .invalid

  // The background time left, or zero if there is no background task.
  var timeRemaining: TimeInterval {
    identifier == .invalid ? 0 : UIApplication.shared.backgroundTimeRemaining
  }

  // Starts the background task immediately.
  init(name: String) {
    identifier = UIApplication.shared.beginBackgroundTask(withName: name) { [weak self] in
      guard let self else {
        return
      }
      self.isExpired = true
      self.onExpiration?()
      self.end()
    }
  }

  // Runs `work`, then ends the background task.
  func run(_ work: @MainActor () async -> Void) async {
    await work()
    end()
  }

  // Ends the background task. Does nothing if it has already ended.
  private func end() {
    onExpiration = nil
    if identifier != .invalid {
      UIApplication.shared.endBackgroundTask(identifier)
      identifier = .invalid
    }
  }
}
