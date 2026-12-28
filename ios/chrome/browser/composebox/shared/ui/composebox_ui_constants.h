// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_COMPOSEBOX_SHARED_UI_COMPOSEBOX_UI_CONSTANTS_H_
#define IOS_CHROME_BROWSER_COMPOSEBOX_SHARED_UI_COMPOSEBOX_UI_CONSTANTS_H_

#import <Foundation/Foundation.h>

/// The minimum height of the omnibox.
extern const CGFloat kOmniboxMinHeight;
extern const CGFloat kOmniboxCobrowseMinHeight;
extern const CGFloat kOmniboxIPadMinHeight;
/// The minimum width as percentage of the containing window.
extern const CGFloat kOmniboxIPadMinWidthPercentage;
/// The  margin  for the input plate container with its parent view.
extern const CGFloat kInputPlateMargin;
extern const CGFloat kInputPlateIpadMargin;
/// The corner radius for the input plate container.
extern const CGFloat kInputPlateCornerRadius;
extern const CGFloat kInputPlateIpadCornerRadius;
/// The additional horizontal margin to ensure the composebox covers the top
/// omnibox.
extern const CGFloat kComposeboxOmniboxLayoutGuideHorizontalMargin;

// Accessibility identifier for the composebox.
extern NSString* const kComposeboxAccessibilityIdentifier;

// ==== Buttons in the composebox.
// Accessibility identifier for the plus button in the composebox.
extern NSString* const kComposeboxPlusButtonAccessibilityIdentifier;
// Accessibility identifier for the microphone button in the composebox.
extern NSString* const kComposeboxMicButtonAccessibilityIdentifier;
// Accessibility identifier for the Lens button in the composebox.
extern NSString* const kComposeboxLensButtonAccessibilityIdentifier;
// Accessibility identifier for the QR code button in the composebox.
extern NSString* const kComposeboxQRCodeButtonAccessibilityIdentifier;
// Accessibility identifier for the send button in the composebox.
extern NSString* const kComposeboxSendButtonAccessibilityIdentifier;
// Accessibility identifier for the AI mode button in the composebox.
extern NSString* const kComposeboxAIMButtonAccessibilityIdentifier;
// Accessibility identifier for the image generation button in the composebox.
extern NSString* const kComposeboxImageGenerationButtonAccessibilityIdentifier;
// Accessibility identifier for the PTM button in the composebox.
extern NSString* const kComposeboxPTMButtonAccessibilityIdentifier;
// Accessibility identifier prefix for server-driven tool buttons in the
// composebox.
// TODO(crbug.com/584254458): Used by the unified input plate pill button.
extern NSString* const kComposeboxToolButtonAccessibilityIdentifierPrefix;

// ==== Actions in the plus menu.
// Accessibility identifier for the AI mode action in the plus menu.
extern NSString* const kComposeboxAIMActionAccessibilityIdentifier;
// Accessibility identifier for the create image action in the plus menu.
extern NSString* const kComposeboxImageGenerationActionAccessibilityIdentifier;
// Accessibility identifier for the PTM action in the plus menu.
extern NSString* const kComposeboxPTMActionAccessibilityIdentifier;
// Accessibility identifier prefix for server-driven tool actions in the plus
// menu.
// TODO(crbug.com/584254458): Used by composebox menu tool actions.
extern NSString* const kComposeboxToolActionAccessibilityIdentifierPrefix;
// Accessibility identifier for the Attach File button in the plus menu.
extern NSString* const kComposeboxAttachFileActionAccessibilityIdentifier;
// Accessibility identifier for the Gallery button in the plus menu.
extern NSString* const kComposeboxGalleryActionAccessibilityIdentifier;
// Accessibility identifier for the Camera button in the plus menu.
extern NSString* const kComposeboxCameraActionAccessibilityIdentifier;
// Accessibility identifier for the Attach Current Tab button in the plus menu.
extern NSString* const kComposeboxAttachCurrentTabActionAccessibilityIdentifier;
// Accessibility identifier for the Select Tabs button in the plus menu.
extern NSString* const kComposeboxSelectTabsActionAccessibilityIdentifier;
// Accessibility identifier for the Attach Drive button in the plus menu.
extern NSString* const kComposeboxAttachDriveActionAccessibilityIdentifier;

// Accessibility identifier for the carousel in the composebox.
extern NSString* const kComposeboxCarouselAccessibilityIdentifier;
// Accessibility identifier for an item in the carousel.
extern NSString* const kComposeboxCarouselItemAccessibilityIdentifier;
// Accessibility identifier for the close button of an item in the carousel.
extern NSString* const
    kComposeboxInputItemCellCloseButtonAccessibilityIdentifier;
// Accessibility identifier for the tabs accordion in cobrowse mode.
extern NSString* const kComposeboxTabsAccordionAccessibilityIdentifier;

// Accessibility identifier for the disclaimer in the Shared Tabs sheet.
extern NSString* const kComposeboxSharedTabsDisclaimerAccessibilityIdentifier;

// Accessibility identifier for the close button in the Shared Tabs sheet.
extern NSString* const kComposeboxSharedTabsCloseButtonAccessibilityIdentifier;

#endif  // IOS_CHROME_BROWSER_COMPOSEBOX_SHARED_UI_COMPOSEBOX_UI_CONSTANTS_H_
