// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/composebox/ui/composebox_tool_item.h"

#import "base/apple/foundation_util.h"
#import "ios/chrome/browser/composebox/shared/ui/composebox_ui_constants.h"

@implementation ComposeboxToolItem

- (instancetype)initWithToolMode:(omnibox::ToolMode)toolMode
                           title:(NSString*)title
                        subtitle:(NSString*)subtitle
                       chipLabel:(NSString*)chipLabel
                        hintText:(NSString*)hintText
        removeAccessibilityLabel:(NSString*)removeAccessibilityLabel
                            icon:(UIImage*)icon
                        selected:(BOOL)selected
                        disabled:(BOOL)disabled
                 primaryMenuTool:(BOOL)primaryMenuTool {
  self = [super init];
  if (self) {
    _toolMode = toolMode;
    _title = [title copy];
    _subtitle = [subtitle copy];
    _chipLabel = chipLabel.length ? [chipLabel copy] : [title copy];
    _hintText = [hintText copy];
    _removeAccessibilityLabel = [removeAccessibilityLabel copy];
    _icon = icon;
    _selected = selected;
    _disabled = disabled;
    _primaryMenuTool = primaryMenuTool;
  }
  return self;
}

- (NSString*)menuAccessibilityIdentifier {
  switch (self.toolMode) {
    case omnibox::ToolMode::TOOL_MODE_AIM:
      return kComposeboxAIMActionAccessibilityIdentifier;
    case omnibox::ToolMode::TOOL_MODE_IMAGE_GEN:
      return kComposeboxImageGenerationActionAccessibilityIdentifier;
    case omnibox::ToolMode::TOOL_MODE_GEMINI_PRO:
      return kComposeboxPTMActionAccessibilityIdentifier;
    default:
      return [NSString
          stringWithFormat:@"%@_%d",
                           kComposeboxToolActionAccessibilityIdentifierPrefix,
                           static_cast<int>(self.toolMode)];
  }
}

- (NSString*)buttonAccessibilityIdentifier {
  switch (self.toolMode) {
    case omnibox::ToolMode::TOOL_MODE_AIM:
      return kComposeboxAIMButtonAccessibilityIdentifier;
    case omnibox::ToolMode::TOOL_MODE_IMAGE_GEN:
      return kComposeboxImageGenerationButtonAccessibilityIdentifier;
    case omnibox::ToolMode::TOOL_MODE_GEMINI_PRO:
      return kComposeboxPTMButtonAccessibilityIdentifier;
    default:
      return [NSString
          stringWithFormat:@"%@_%d",
                           kComposeboxToolButtonAccessibilityIdentifierPrefix,
                           static_cast<int>(self.toolMode)];
  }
}

- (BOOL)isEqual:(id)object {
  if (self == object) {
    return YES;
  }
  ComposeboxToolItem* other = base::apple::ObjCCast<ComposeboxToolItem>(object);
  if (!other) {
    return NO;
  }
  return self.toolMode == other.toolMode && self.selected == other.selected &&
         self.disabled == other.disabled &&
         self.primaryMenuTool == other.primaryMenuTool &&
         (self.title == other.title ||
          [self.title isEqualToString:other.title]) &&
         (self.subtitle == other.subtitle ||
          [self.subtitle isEqualToString:other.subtitle]) &&
         (self.chipLabel == other.chipLabel ||
          [self.chipLabel isEqualToString:other.chipLabel]) &&
         (self.hintText == other.hintText ||
          [self.hintText isEqualToString:other.hintText]) &&
         (self.removeAccessibilityLabel == other.removeAccessibilityLabel ||
          [self.removeAccessibilityLabel
              isEqualToString:other.removeAccessibilityLabel]) &&
         (self.icon == other.icon || [self.icon isEqual:other.icon]);
}

- (NSUInteger)hash {
  NSUInteger stateBits = (self.selected ? (1UL << 0) : 0UL) |
                         (self.disabled ? (1UL << 1) : 0UL) |
                         (self.primaryMenuTool ? (1UL << 2) : 0UL);
  return static_cast<NSUInteger>(self.toolMode) ^ self.title.hash ^
         (self.subtitle.hash << 1) ^ (self.chipLabel.hash << 2) ^
         (self.hintText.hash << 3) ^ (self.removeAccessibilityLabel.hash << 4) ^
         (self.icon.hash << 5) ^ stateBits;
}

@end
