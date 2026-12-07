// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import ActivityKit
import Foundation
import SwiftUI
import WidgetKit
import ios_chrome_common_live_activity

public struct FirstRunLiveActivity: Widget {
  private static let expandedIslandHorizontalPadding: CGFloat = 10
  private static let expandedIslandBottomPadding: CGFloat = 18
  private static let compactExpandedIslandBottomPadding: CGFloat = 10

  private static let deepLinkURL = URL(
    string: "\(kWidgetKitSchemeChrome)://\(kWidgetKitHostFirstRunActivity)"
  )!

  public init() {}

  public var body: some WidgetConfiguration {
    ActivityConfiguration(for: FirstRunActivityAttributes.self) { context in
      FirstRunLiveActivityLockScreenView(context: context)
        .widgetURL(Self.deepLinkURL)
    } dynamicIsland: { context in
      makeDynamicIsland(context: context)
    }
  }

  private func makeDynamicIsland(
    context: ActivityViewContext<FirstRunActivityAttributes>
  ) -> DynamicIsland {
    let step = context.state.currentStep
    let opacity =
      context.isStale
      ? FirstRunLiveActivityContentView.staleOpacity
      : FirstRunLiveActivityContentView.activeOpacity
    let compactRing = FirstRunCircularProgressLogoView(progress: step.progress)
      .opacity(opacity)
      .accessibilityElement()
      .accessibilityLabel(step.accessibilityLabel)
      .accessibilityValue(step.accessibilityValue)

    return DynamicIsland {
      DynamicIslandExpandedRegion(.bottom) {
        ViewThatFits(in: .vertical) {
          FirstRunLiveActivityContentView(
            context: context,
            presentation: .expandedDynamicIsland
          )
          .padding(.bottom, Self.expandedIslandBottomPadding)

          FirstRunLiveActivityContentView(
            context: context,
            presentation: .compactExpandedDynamicIsland
          )
          .padding(.bottom, Self.compactExpandedIslandBottomPadding)
        }
        .padding(.horizontal, Self.expandedIslandHorizontalPadding)
        .dynamicTypeSize(...DynamicTypeSize.large)
      }
    } compactLeading: {
      compactRing
    } compactTrailing: {
      EmptyView()
    } minimal: {
      compactRing
    }
    .widgetURL(Self.deepLinkURL)
  }
}
