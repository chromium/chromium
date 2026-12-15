// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import Foundation

@objc(BaseAppleSwiftTestHelper)
public final class SwiftTestHelper: NSObject {
  private let prefix: String

  @objc public init(prefix: String) {
    self.prefix = prefix
    super.init()
  }

  @objc public func formatValue(_ value: Int) -> String {
    return "\(prefix): \(value)"
  }

  @objc public static func add(_ lhs: Int, to rhs: Int) -> Int {
    return lhs + rhs
  }

  @objc public static func doubleValue(
    from provider: BaseAppleSwiftTestValueProvider
  ) -> Int {
    return provider.providedValue() * 2
  }
}
