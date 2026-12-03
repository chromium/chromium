// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import ActivityKit
import Foundation
import SwiftUI
import WidgetKit
import ios_chrome_common_live_activity

extension FirstRunActivityStep {
  private static let percentagePlaceholder = "$1"

  var subtitle: String {
    switch self {
    case .signIn:
      return NSLocalizedString(
        "IDS_IOS_WIDGET_KIT_EXTENSION_FRE_LIVE_ACTIVITY_SIGN_IN_SUBTITLE",
        comment: ""
      )
    case .historySync:
      return NSLocalizedString(
        "IDS_IOS_WIDGET_KIT_EXTENSION_FRE_LIVE_ACTIVITY_HISTORY_SYNC_SUBTITLE",
        comment: ""
      )
    case .defaultBrowserPromo:
      return NSLocalizedString(
        "IDS_IOS_WIDGET_KIT_EXTENSION_FRE_LIVE_ACTIVITY_DEFAULT_BROWSER_SUBTITLE",
        comment: ""
      )
    case .lensInteractivePromo:
      return NSLocalizedString(
        "IDS_IOS_WIDGET_KIT_EXTENSION_FRE_LIVE_ACTIVITY_LENS_PROMO_SUBTITLE",
        comment: ""
      )
    }
  }

  var title: String {
    switch self {
    case .signIn:
      return NSLocalizedString(
        "IDS_IOS_WIDGET_KIT_EXTENSION_FRE_LIVE_ACTIVITY_SIGN_IN_TITLE",
        comment: ""
      )
    case .historySync:
      return NSLocalizedString(
        "IDS_IOS_WIDGET_KIT_EXTENSION_FRE_LIVE_ACTIVITY_HISTORY_SYNC_TITLE",
        comment: ""
      )
    case .defaultBrowserPromo:
      return NSLocalizedString(
        "IDS_IOS_WIDGET_KIT_EXTENSION_FRE_LIVE_ACTIVITY_DEFAULT_BROWSER_TITLE",
        comment: ""
      )
    case .lensInteractivePromo:
      return NSLocalizedString(
        "IDS_IOS_WIDGET_KIT_EXTENSION_FRE_LIVE_ACTIVITY_LENS_PROMO_TITLE",
        comment: ""
      )
    }
  }

  var progress: Double {
    switch self {
    case .signIn:
      return 0.2
    case .historySync:
      return 0.4
    case .defaultBrowserPromo:
      return 0.6
    case .lensInteractivePromo:
      return 0.8
    }
  }

  var accessibilityLabel: String {
    let prefix = NSLocalizedString(
      "IDS_IOS_WIDGET_KIT_EXTENSION_FRE_LIVE_ACTIVITY_ACCESSIBILITY_LABEL",
      comment: ""
    )
    return "\(prefix), \(subtitle), \(title)"
  }

  var accessibilityValue: String {
    let formattedPercent = progress.formatted(
      .percent.precision(.fractionLength(0))
    )
    return NSLocalizedString(
      "IDS_IOS_WIDGET_KIT_EXTENSION_FRE_LIVE_ACTIVITY_ACCESSIBILITY_VALUE",
      comment: ""
    ).replacingOccurrences(
      of: Self.percentagePlaceholder,
      with: formattedPercent
    )
  }
}

// Shared full-width header + capsule progress view used by both the Lock Screen
// banner and the expanded Dynamic Island.
struct FirstRunLiveActivityContentView: View {
  private static let activeOpacity: Double = 1.0
  private static let staleOpacity: Double = 0.5
  private static let titleLineLimit = 2
  private static let subtitleLineLimit = 1
  private static let textMinimumScaleFactor: CGFloat = 0.85
  private static let defaultTitleFontSize: CGFloat = 20
  private static let defaultSubtitleFontSize: CGFloat = 15
  private static let titleTracking: CGFloat = -0.4
  private static let subtitleTracking: CGFloat = -0.33
  private static let bannerVerticalSpacing: CGFloat = 19
  private static let headerHorizontalSpacing: CGFloat = 16
  private static let copyVerticalSpacing: CGFloat = 8
  private static let bannerArtworkSlotSize: CGFloat = 56
  private static let bannerArtworkBleedSize: CGFloat = 100
  private static let progressBarHeight: CGFloat = 10
  private static let titleColor = Color("text_primary_color")
  private static let subtitleColor = Color("grey_700_color")
  private static let progressFillColor = Color("blue_color")
  private static let progressTrackColor = Color("grouped_primary_background_color")
  private static let bannerLogoImageName = "first_run_live_activity_chrome_logo"

  let context: ActivityViewContext<FirstRunActivityAttributes>

  @ScaledMetric(relativeTo: .subheadline) private var subtitleFontSize: CGFloat =
    Self.defaultSubtitleFontSize
  @ScaledMetric(relativeTo: .title3) private var titleFontSize: CGFloat =
    Self.defaultTitleFontSize

  private var step: FirstRunActivityStep { context.state.currentStep }

  var body: some View {
    VStack(
      alignment: .leading,
      spacing: Self.bannerVerticalSpacing
    ) {
      headerView
      progressBar(progress: step.progress)
    }
    .opacity(
      context.isStale ? Self.staleOpacity : Self.activeOpacity
    )
    .accessibilityElement()
    .accessibilityLabel(step.accessibilityLabel)
    .accessibilityValue(step.accessibilityValue)
  }

  private var headerView: some View {
    HStack(
      alignment: .center,
      spacing: Self.headerHorizontalSpacing
    ) {
      VStack(
        alignment: .leading,
        spacing: Self.copyVerticalSpacing
      ) {
        Text(step.subtitle)
          .font(.system(size: subtitleFontSize, weight: .regular))
          .tracking(Self.subtitleTracking)
          .foregroundStyle(Self.subtitleColor)
          .lineLimit(Self.subtitleLineLimit)
          .minimumScaleFactor(Self.textMinimumScaleFactor)
        Text(step.title)
          .font(.system(size: titleFontSize, weight: .bold))
          .tracking(Self.titleTracking)
          .foregroundStyle(Self.titleColor)
          .lineLimit(Self.titleLineLimit)
          .minimumScaleFactor(Self.textMinimumScaleFactor)
          .fixedSize(horizontal: false, vertical: true)
      }
      Spacer(minLength: 0)
      // Reserve a 56pt slot for the Chrome squircle (preserving text width
      // and staying under iOS's 160pt Lock Screen cap vs. 179pt at 100pt)
      // while the 100pt overlay lets decorative confetti bleed into padding.
      Color.clear
        .frame(
          width: Self.bannerArtworkSlotSize,
          height: Self.bannerArtworkSlotSize
        )
        .overlay {
          Image(Self.bannerLogoImageName)
            .resizable()
            .scaledToFit()
            .frame(
              width: Self.bannerArtworkBleedSize,
              height: Self.bannerArtworkBleedSize
            )
            .allowsHitTesting(false)
        }
        .accessibilityHidden(true)
    }
  }

  private func progressBar(progress: Double) -> some View {
    GeometryReader { proxy in
      ZStack(alignment: .leading) {
        Capsule()
          .fill(Self.progressTrackColor)
        Capsule()
          .fill(Self.progressFillColor)
          // Ensures the capsule stays at least circular (`progressBarHeight`)
          // without overflowing `proxy.size.width`.
          .frame(
            width: min(
              proxy.size.width,
              max(
                Self.progressBarHeight,
                proxy.size.width * progress
              )
            )
          )
      }
    }
    .frame(height: Self.progressBarHeight)
  }
}

// Lock Screen presentation wrapper applying card insets, Dynamic Type upper
// bound, and adaptive `solid_white_color` surfaces: `.background` keeps the
// card in sync during Always-On Display crossfades, while
// `.activityBackgroundTint` lets `SpringBoard` tint the outer platter.
struct FirstRunLiveActivityLockScreenView: View {
  private static let horizontalPadding: CGFloat = 24
  private static let topPadding: CGFloat = 24
  private static let bottomPadding: CGFloat = 26
  private static let backgroundColor = Color("solid_white_color")

  let context: ActivityViewContext<FirstRunActivityAttributes>

  var body: some View {
    FirstRunLiveActivityContentView(context: context)
      .dynamicTypeSize(...DynamicTypeSize.xLarge)
      .padding(.horizontal, Self.horizontalPadding)
      .padding(.top, Self.topPadding)
      .padding(.bottom, Self.bottomPadding)
      .background(Self.backgroundColor)
      .activityBackgroundTint(Self.backgroundColor)
  }
}
