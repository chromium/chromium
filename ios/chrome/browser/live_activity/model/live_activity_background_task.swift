// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import UIKit

// Keeps Chrome running in the background until `end()` is called or iOS runs
// out of background time.
@MainActor
final class LiveActivityBackgroundTask {
  private var identifier: UIBackgroundTaskIdentifier = .invalid

  // Starts the background task immediately.
  init(name: String) {
    identifier = UIApplication.shared.beginBackgroundTask(withName: name) { [weak self] in
      self?.end()
    }
  }

  // Ends the background task. Does nothing if it has already ended.
  func end() {
    if identifier != .invalid {
      UIApplication.shared.endBackgroundTask(identifier)
      identifier = .invalid
    }
  }
}
