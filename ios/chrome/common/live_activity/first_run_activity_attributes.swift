// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import ActivityKit

// `ActivityAttributes` schema for the First Run Experience (FRE) Onboarding
// Live Activity shared between the browser process and
// `widget_kit_extension.appex`.
public struct FirstRunActivityAttributes: ChromeActivityAttributes {
  public struct ContentState: Codable, Hashable, Sendable {
    // TODO(crbug.com/466213758): Add step and stale timestamp fields.
  }

  public let profileName: String
}
