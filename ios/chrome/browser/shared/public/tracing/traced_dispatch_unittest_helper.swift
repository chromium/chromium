// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import Dispatch
import Foundation
internal import ios_chrome_browser_shared_public_tracing_traced_dispatch_swift

/// Error type used to verify typed and untyped throws propagation in
/// `tracedSync` and `tracedMainSync`.
private enum TestSyncError: Error, Equatable {
  case expected
}

/// Throws `TestSyncError.expected` using untyped `throws` to verify untyped
/// throwing closures with `tracedSync`.
private func throwUntypedError() throws {
  throw TestSyncError.expected
}

/// Objective-C-visible helper used by `traced_dispatch_unittest.mm` to verify
/// Swift `DispatchQueue` and `DispatchGroup` tracing extensions end-to-end.
///
/// Methods return `nil` on success, or a descriptive error string pinpointing
/// the failing check.
@objcMembers
public final class TracedDispatchUnittestHelper: NSObject {
  /// Runs `tracedSync` on a serial queue with `queueLabel` for `Void`,
  /// `Optional<Int>` (`nil`), typed `throws`, untyped `throws`, and a returned
  /// `Int` value (5 total slices).
  public class func runTracedSyncVariants(
    queueLabel: String,
    expectedValue: Int
  ) -> String? {
    let queue = DispatchQueue(label: queueLabel)
    var voidRan = false
    queue.tracedSync {
      voidRan = true
    }
    if !voidRan {
      return "tracedSync Void closure did not run"
    }

    let nilResult: Int? = queue.tracedSync {
      nil
    }
    if nilResult != nil {
      return "tracedSync Optional<Int> closure returned non-nil"
    }

    var caughtTypedError = false
    do throws(TestSyncError) {
      try queue.tracedSync { () throws(TestSyncError) -> Void in
        throw TestSyncError.expected
      }
    } catch {
      caughtTypedError = (error == .expected)
    }
    if !caughtTypedError {
      return "tracedSync did not propagate typed TestSyncError"
    }

    var caughtUntypedError = false
    do {
      try queue.tracedSync {
        try throwUntypedError()
      }
    } catch let error as TestSyncError {
      caughtUntypedError = (error == .expected)
    } catch {
      caughtUntypedError = false
    }
    if !caughtUntypedError {
      return "tracedSync did not propagate untyped Error"
    }

    let returnedValue = queue.tracedSync {
      expectedValue
    }
    if returnedValue != expectedValue {
      return "tracedSync returned \(returnedValue), expected \(expectedValue)"
    }
    return nil
  }

  /// Exercises `tracedSync`, `tracedSync(flags: .barrier)`, `tracedAsync`,
  /// `tracedAsyncAfter`, `tracedAsync(flags: .barrier)`,
  /// `tracedAsync(group:flags: .barrier)`, and `tracedNotify(queue:)` on a
  /// concurrent queue labeled `queueLabel` (7 total slices), including
  /// verifying that `tracedNotify` waits until the group work completes.
  public class func runAllTracedPrimitives(queueLabel: String) -> String? {
    let queue = DispatchQueue(label: queueLabel, attributes: .concurrent)
    let group = DispatchGroup()
    let asyncDone = DispatchSemaphore(value: 0)
    let afterDone = DispatchSemaphore(value: 0)
    let barrierDone = DispatchSemaphore(value: 0)
    let groupWorkStarted = DispatchSemaphore(value: 0)
    let releaseGroupWork = DispatchSemaphore(value: 0)
    let notifyDone = DispatchSemaphore(value: 0)

    let syncResult = queue.tracedSync {
      3
    }
    if syncResult != 3 {
      return "tracedSync returned \(syncResult), expected 3"
    }
    let barrierSyncResult = queue.tracedSync(flags: .barrier) {
      4
    }
    if barrierSyncResult != 4 {
      return "tracedSync(flags: .barrier) returned \(barrierSyncResult), expected 4"
    }

    queue.tracedAsync(qos: .userInitiated) {
      asyncDone.signal()
    }
    queue.tracedAsyncAfter(deadline: .now()) {
      afterDone.signal()
    }
    queue.tracedAsync(flags: .barrier) {
      barrierDone.signal()
    }
    queue.tracedAsync(group: group, flags: .barrier) {
      groupWorkStarted.signal()
      _ = releaseGroupWork.wait(timeout: .now() + .seconds(5))
    }
    group.tracedNotify(queue: queue) {
      notifyDone.signal()
    }

    let timeout: DispatchTime = .now() + .seconds(5)
    if groupWorkStarted.wait(timeout: timeout) != .success {
      releaseGroupWork.signal()
      return "tracedAsync(group:flags: .barrier) did not start"
    }
    // `tracedNotify` must wait until the active group item finishes.
    if notifyDone.wait(timeout: .now() + .milliseconds(50)) == .success {
      releaseGroupWork.signal()
      return "tracedNotify fired before DispatchGroup work completed"
    }
    releaseGroupWork.signal()

    if asyncDone.wait(timeout: timeout) != .success {
      return "tracedAsync(qos:) timed out"
    }
    if afterDone.wait(timeout: timeout) != .success {
      return "tracedAsyncAfter timed out"
    }
    if barrierDone.wait(timeout: timeout) != .success {
      return "tracedAsync(flags: .barrier) timed out"
    }
    if notifyDone.wait(timeout: timeout) != .success {
      return "tracedNotify timed out"
    }

    // Drain `queue` so every `RunTracedBlock` scope closes before returning.
    queue.sync(flags: .barrier) {}
    return nil
  }

  /// Exercises `tracedMainAsync(group:)`, `tracedMainAsyncAfter`, non-throwing
  /// `tracedMainSync`, and throwing `tracedMainSync` (4 main-thread slices),
  /// invoking `completion` on the main queue with `nil` on success or an error
  /// string on failure.
  public class func runTracedMainPrimitives(
    queueLabel: String,
    completion: @escaping @Sendable (String?) -> Void
  ) {
    final class State: @unchecked Sendable {
      var remaining = 3
      var errorMessage: String?

      @MainActor func finishOne(
        error: String?,
        completion: @escaping @Sendable (String?) -> Void
      ) {
        if let error, errorMessage == nil {
          errorMessage = error
        }
        remaining -= 1
        if remaining == 0 {
          let finalError = errorMessage
          // Schedule `completion` after the current `RunTracedBlock` scope closes.
          DispatchQueue.main.async {
            completion(finalError)
          }
        }
      }
    }
    let state = State()
    let group = DispatchGroup()

    DispatchQueue.tracedMainAsync(group: group) {
      state.finishOne(error: nil, completion: completion)
    }
    DispatchQueue.tracedMainAsyncAfter(deadline: .now()) {
      state.finishOne(error: nil, completion: completion)
    }
    let backgroundQueue = DispatchQueue(label: queueLabel)
    backgroundQueue.async {
      var error: String?
      let syncValue = DispatchQueue.tracedMainSync {
        4
      }
      if syncValue != 4 {
        error = "tracedMainSync returned \(syncValue), expected 4"
      }
      var caughtExpectedError = false
      do throws(TestSyncError) {
        try DispatchQueue.tracedMainSync { () throws(TestSyncError) -> Void in
          throw TestSyncError.expected
        }
      } catch {
        caughtExpectedError = (error == .expected)
      }
      if !caughtExpectedError && error == nil {
        error = "tracedMainSync did not propagate typed TestSyncError"
      }
      let reportedError = error
      DispatchQueue.main.async {
        MainActor.assumeIsolated {
          state.finishOne(error: reportedError, completion: completion)
        }
      }
    }
  }
}
