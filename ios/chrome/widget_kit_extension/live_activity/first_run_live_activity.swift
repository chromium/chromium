// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import ActivityKit
import Foundation
import SwiftUI
import WidgetKit
import ios_chrome_common_live_activity

public struct FirstRunLiveActivity: Widget {
  private static let deepLinkURL = URL(
    string: "\(kWidgetKitSchemeChrome)://\(kWidgetKitHostFirstRunActivity)"
  )!

  public init() {}

  public var body: some WidgetConfiguration {
    ActivityConfiguration(for: FirstRunActivityAttributes.self) { _ in
      // TODO(crbug.com/466213758): Render the Lock Screen banner view.
      EmptyView()
        .widgetURL(Self.deepLinkURL)
    } dynamicIsland: { _ in
      DynamicIsland {
        DynamicIslandExpandedRegion(.bottom) {
          // TODO(crbug.com/466213758): Render the Dynamic Island views.
          EmptyView()
        }
      } compactLeading: {
        // TODO(crbug.com/466213758): Render the Dynamic Island views.
        EmptyView()
      } compactTrailing: {
        EmptyView()
      } minimal: {
        // TODO(crbug.com/466213758): Render the Dynamic Island views.
        EmptyView()
      }
      .widgetURL(Self.deepLinkURL)
    }
  }
}
