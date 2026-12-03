// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import ActivityKit

// Base protocol for Chrome on iOS `ActivityAttributes` types.
public protocol ChromeActivityAttributes: ActivityAttributes, Sendable
where ContentState: Sendable {
  // Name of the `ProfileIOS` that started this activity, read only by the
  // browser to scope updates and dismissal per profile. A `GaiaID` is not
  // used because an activity can start before or without sign-in, and
  // `ActivityAttributes` cannot be modified after the activity starts.
  var profileName: String { get }
}
