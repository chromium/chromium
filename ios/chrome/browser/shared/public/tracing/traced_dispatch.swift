// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import Dispatch
internal import TracedDispatchBridge

/// Returns a pointer to the static NUL-terminated UTF-8 buffer backing `value`,
/// or `nil` when `value` does not have a pointer representation.
private func staticUTF8Pointer(_ value: StaticString) -> UnsafePointer<UInt8>? {
  guard value.hasPointerRepresentation else {
    return nil
  }
  return value.utf8Start
}

/// Wraps `work` for execution on `queue` assuming `"toplevel"` tracing is
/// enabled, capturing compile-time caller metadata.
private func wrapBlockForTracing(
  _ work: @escaping @Sendable () -> Void,
  on queue: DispatchQueue,
  function: StaticString,
  file: StaticString,
  line: Int
) -> () -> Void {
  guard
    let wrapped = TracedDispatchBridge.wrapBlockAssumingTracingEnabled(
      work,
      on: queue,
      functionName: staticUTF8Pointer(function),
      fileName: staticUTF8Pointer(file),
      lineNumber: Int32(clamping: line))
  else {
    preconditionFailure("TracedDispatchBridge returned a nil block")
  }
  return wrapped
}

/// Perfetto-traced wrappers around `DispatchQueue` primitives.
///
/// When the `"toplevel"` trace category is disabled, these forward directly to
/// the underlying `DispatchQueue` APIs with no extra wrapper allocation. When
/// `"toplevel"` is enabled, they record `"RunGCDTask"` slices with compile-time
/// caller location metadata (`#function`, `#fileID`, `#line`), and when both
/// `"toplevel"` and `"toplevel.flow"` are enabled, they link `"PostGCDTask"` to
/// `"RunGCDTask"` with a flow arrow.
public extension DispatchQueue {
  /// Dispatches `work` asynchronously on this queue with Perfetto tracing.
  func tracedAsync(
    group: DispatchGroup? = nil,
    qos: DispatchQoS = .unspecified,
    flags: DispatchWorkItemFlags = [],
    function: StaticString = #function,
    file: StaticString = #fileID,
    line: Int = #line,
    execute work: @escaping @Sendable () -> Void
  ) {
    guard TracedDispatchBridge.isTracingEnabled() else {
      self.async(group: group, qos: qos, flags: flags, execute: work)
      return
    }
    let wrapped = wrapBlockForTracing(
      work, on: self, function: function, file: file, line: line)
    // The ObjC bridge returns an unannotated `dispatch_block_t`, which Swift 6
    // imports as non-`@Sendable`. Sending `wrapped` across queues is sound
    // because `work` is `@Sendable` and the wrapper only captures `work`,
    // thread-safe `self`, immutable static caller metadata, and `flow_id`.
    // `asyncUnsafe` avoids allocating a `DispatchWorkItem`.
    self.asyncUnsafe(group: group, qos: qos, flags: flags, execute: wrapped)
  }

  /// Dispatches `work` asynchronously on this queue after `deadline` with
  /// Perfetto tracing.
  func tracedAsyncAfter(
    deadline: DispatchTime,
    qos: DispatchQoS = .unspecified,
    flags: DispatchWorkItemFlags = [],
    function: StaticString = #function,
    file: StaticString = #fileID,
    line: Int = #line,
    execute work: @escaping @Sendable () -> Void
  ) {
    guard TracedDispatchBridge.isTracingEnabled() else {
      self.asyncAfter(deadline: deadline, qos: qos, flags: flags, execute: work)
      return
    }
    let wrapped = wrapBlockForTracing(
      work, on: self, function: function, file: file, line: line)
    // See `tracedAsync` for why `asyncAfterUnsafe` is sound and avoids a
    // `DispatchWorkItem` allocation.
    self.asyncAfterUnsafe(
      deadline: deadline, qos: qos, flags: flags, execute: wrapped)
  }

  /// Dispatches `work` synchronously on this queue with Perfetto tracing and
  /// returns its result.
  func tracedSync<T, E: Error>(
    flags: DispatchWorkItemFlags = [],
    function: StaticString = #function,
    file: StaticString = #fileID,
    line: Int = #line,
    execute work: () throws(E) -> T
  ) throws(E) -> T {
    guard TracedDispatchBridge.isTracingEnabled() else {
      let result: Result<T, E> = self.sync(flags: flags) {
        Result(catching: work)
      }
      return try result.get()
    }
    let functionPointer = staticUTF8Pointer(function)
    let filePointer = staticUTF8Pointer(file)
    let lineNumber = Int32(clamping: line)
    let flowID = TracedDispatchBridge.maybeEmitPostFlow()
    let result: Result<T, E> = self.sync(flags: flags) {
      var innerResult: Result<T, E>!
      TracedDispatchBridge.runTracedBlock(
        on: self,
        flowID: flowID,
        functionName: functionPointer,
        fileName: filePointer,
        lineNumber: lineNumber
      ) {
        innerResult = Result(catching: work)
      }
      return innerResult
    }
    return try result.get()
  }

  /// Dispatches `@MainActor` `work` asynchronously on `DispatchQueue.main` with
  /// Perfetto tracing.
  static func tracedMainAsync(
    group: DispatchGroup? = nil,
    qos: DispatchQoS = .unspecified,
    flags: DispatchWorkItemFlags = [],
    function: StaticString = #function,
    file: StaticString = #fileID,
    line: Int = #line,
    execute work: @escaping @MainActor () -> Void
  ) {
    DispatchQueue.main.tracedAsync(
      group: group, qos: qos, flags: flags,
      function: function, file: file, line: line
    ) {
      MainActor.assumeIsolated {
        work()
      }
    }
  }

  /// Dispatches `@MainActor` `work` asynchronously on `DispatchQueue.main`
  /// after `deadline` with Perfetto tracing.
  static func tracedMainAsyncAfter(
    deadline: DispatchTime,
    qos: DispatchQoS = .unspecified,
    flags: DispatchWorkItemFlags = [],
    function: StaticString = #function,
    file: StaticString = #fileID,
    line: Int = #line,
    execute work: @escaping @MainActor () -> Void
  ) {
    DispatchQueue.main.tracedAsyncAfter(
      deadline: deadline, qos: qos, flags: flags,
      function: function, file: file, line: line
    ) {
      MainActor.assumeIsolated {
        work()
      }
    }
  }

  /// Dispatches `@MainActor` `work` synchronously on `DispatchQueue.main` with
  /// Perfetto tracing and returns its result. Calling from the main queue
  /// deadlocks, matching `DispatchQueue.main.sync`.
  static func tracedMainSync<T: Sendable, E: Error>(
    flags: DispatchWorkItemFlags = [],
    function: StaticString = #function,
    file: StaticString = #fileID,
    line: Int = #line,
    execute work: @MainActor () throws(E) -> T
  ) throws(E) -> T {
    let result: Result<T, E> = DispatchQueue.main.tracedSync(
      flags: flags, function: function, file: file, line: line
    ) {
      MainActor.assumeIsolated {
        Result(catching: work)
      }
    }
    return try result.get()
  }
}

/// Perfetto-traced wrappers around `DispatchGroup` primitives.
public extension DispatchGroup {
  /// Schedules `work` on `queue` when all work in this group finishes, with
  /// Perfetto tracing.
  func tracedNotify(
    qos: DispatchQoS = .unspecified,
    flags: DispatchWorkItemFlags = [],
    queue: DispatchQueue,
    function: StaticString = #function,
    file: StaticString = #fileID,
    line: Int = #line,
    execute work: @escaping @Sendable () -> Void
  ) {
    guard TracedDispatchBridge.isTracingEnabled() else {
      self.notify(qos: qos, flags: flags, queue: queue, execute: work)
      return
    }
    let wrapped = wrapBlockForTracing(
      work, on: queue, function: function, file: file, line: line)
    self.notify(qos: qos, flags: flags, queue: queue, execute: wrapped)
  }
}
