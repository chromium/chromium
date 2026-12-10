// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/composebox/ui/composebox_ui_config.h"

#import "base/strings/sys_string_conversions.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/shared/ui/buildflags.h"
#import "ios/chrome/grit/ios_strings.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/l10n/l10n_util.h"

class ComposeboxUIConfigTest : public PlatformTest {
 protected:
  ComposeboxUIConfigTest() {}
};

// Tests that removeToolAccessibilityLabelForTool returns the correct localized
// string with placeholder replaced for fallback and server-configured tools.
TEST_F(ComposeboxUIConfigTest, TestRemoveToolAccessibilityLabel) {
  ComposeboxUIConfig* uiConfig = [ComposeboxUIConfig localFallbackUIConfig];

  EXPECT_NSEQ(
      [uiConfig removeToolAccessibilityLabelForTool:ComposeboxMode::kCanvas],
      l10n_util::GetNSStringF(
          IDS_IOS_COMPOSEBOX_REMOVE_TOOL_ACCESSIBILITY_LABEL,
          base::SysNSStringToUTF16(
              l10n_util::GetNSString(IDS_IOS_COMPOSEBOX_CANVAS_ACTION))));

  EXPECT_NSEQ(
      [uiConfig
          removeToolAccessibilityLabelForTool:ComposeboxMode::kImageGeneration],
      l10n_util::GetNSStringF(
          IDS_IOS_COMPOSEBOX_REMOVE_TOOL_ACCESSIBILITY_LABEL,
          base::SysNSStringToUTF16(
              l10n_util::GetNSString(IDS_IOS_COMPOSEBOX_CREATE_IMAGE_ACTION))));

  EXPECT_NSEQ(
      [uiConfig
          removeToolAccessibilityLabelForTool:ComposeboxMode::kDeepSearch],
      l10n_util::GetNSStringF(
          IDS_IOS_COMPOSEBOX_REMOVE_TOOL_ACCESSIBILITY_LABEL,
          base::SysNSStringToUTF16(
              l10n_util::GetNSString(IDS_IOS_COMPOSEBOX_DEEP_SEARCH_ACTION))));

  std::unordered_map<ComposeboxMode, ComposeboxItemUIConfig*> tool_mapping;
  tool_mapping[ComposeboxMode::kCanvas] =
      [[ComposeboxItemUIConfig alloc] initWithMenuLabel:@"Server Menu Canvas"
                                              chipLabel:@"Server Canvas"
                                               hintText:@"Server Hint"
                                                   icon:nil];
  ComposeboxUIConfig* serverConfig =
      [[ComposeboxUIConfig alloc] initWithToolMapping:tool_mapping
                                   modelSectionHeader:nil
                                   toolsSectionHeader:nil];

  EXPECT_NSEQ([serverConfig
                  removeToolAccessibilityLabelForTool:ComposeboxMode::kCanvas],
              l10n_util::GetNSStringF(
                  IDS_IOS_COMPOSEBOX_REMOVE_TOOL_ACCESSIBILITY_LABEL,
                  base::SysNSStringToUTF16(@"Server Canvas")));
}

TEST_F(ComposeboxUIConfigTest, TestLocalFallbackForTool) {
  ComposeboxUIConfig* uiConfig = [ComposeboxUIConfig localFallbackUIConfig];

  // AIM
  EXPECT_NSEQ([uiConfig menuLabelForTool:ComposeboxMode::kAIM],
              l10n_util::GetNSString(IDS_IOS_COMPOSEBOX_AIM_ACTION));
  EXPECT_NSEQ(
      [uiConfig hintTextForTool:ComposeboxMode::kAIM],
      l10n_util::GetNSString(IDS_IOS_COMPOSEBOX_AIM_ENABLED_PLACEHOLDER));
  EXPECT_NE([uiConfig iconForTool:ComposeboxMode::kAIM], nil);

  // Image Gen
  EXPECT_NSEQ([uiConfig menuLabelForTool:ComposeboxMode::kImageGeneration],
              l10n_util::GetNSString(IDS_IOS_COMPOSEBOX_CREATE_IMAGE_ACTION));
  EXPECT_NSEQ([uiConfig hintTextForTool:ComposeboxMode::kImageGeneration],
              l10n_util::GetNSString(IDS_IOS_COMPOSEBOX_IMAGE_GEN_PLACEHOLDER));
  EXPECT_NE([uiConfig iconForTool:ComposeboxMode::kImageGeneration], nil);

  // Canvas
  EXPECT_NSEQ([uiConfig menuLabelForTool:ComposeboxMode::kCanvas],
              l10n_util::GetNSString(IDS_IOS_COMPOSEBOX_CANVAS_ACTION));
  EXPECT_NSEQ(
      [uiConfig hintTextForTool:ComposeboxMode::kCanvas],
      l10n_util::GetNSString(IDS_IOS_COMPOSEBOX_CANVAS_ENABLED_PLACEHOLDER));
  EXPECT_NE([uiConfig iconForTool:ComposeboxMode::kCanvas], nil);

  // Deep Search
  EXPECT_NSEQ([uiConfig menuLabelForTool:ComposeboxMode::kDeepSearch],
              l10n_util::GetNSString(IDS_IOS_COMPOSEBOX_DEEP_SEARCH_ACTION));
  EXPECT_NSEQ([uiConfig hintTextForTool:ComposeboxMode::kDeepSearch],
              l10n_util::GetNSString(
                  IDS_IOS_COMPOSEBOX_DEEP_SEARCH_ENABLED_PLACEHOLDER));
  EXPECT_NE([uiConfig iconForTool:ComposeboxMode::kDeepSearch], nil);

  // Regular Search
  EXPECT_EQ([uiConfig iconForTool:ComposeboxMode::kRegularSearch], nil);
}

TEST_F(ComposeboxUIConfigTest, TestLocalFallbackForAttachment) {
  ComposeboxUIConfig* uiConfig = [ComposeboxUIConfig localFallbackUIConfig];

  EXPECT_NSEQ(
      [uiConfig
          stringForAttachmentOption:ComposeboxAttachmentOption::kCurrentTab],
      l10n_util::GetNSString(IDS_IOS_COMPOSEBOX_ADD_CURRENT_TAB_ACTION));
  EXPECT_NSEQ(
      [uiConfig stringForAttachmentOption:ComposeboxAttachmentOption::kFile],
      l10n_util::GetNSString(IDS_IOS_COMPOSEBOX_FILES_ACTION));

  EXPECT_NSEQ(
      [uiConfig stringForAttachmentOption:ComposeboxAttachmentOption::kDrive],
      l10n_util::GetNSString(IDS_IOS_COMPOSEBOX_DRIVE_ACTION));
}

TEST_F(ComposeboxUIConfigTest, TestServerConfigMapping) {
  UIImage* toolIcon = [[UIImage alloc] init];
  std::unordered_map<ComposeboxMode, ComposeboxItemUIConfig*> tool_mapping;
  tool_mapping[ComposeboxMode::kImageGeneration] =
      [[ComposeboxItemUIConfig alloc] initWithMenuLabel:@"Server Menu Image"
                                              chipLabel:@"Server Chip Image"
                                               hintText:@"Server Hint Image"
                                                   icon:toolIcon];

  ComposeboxUIConfig* uiConfig =
      [[ComposeboxUIConfig alloc] initWithToolMapping:tool_mapping
                                   modelSectionHeader:@"Server Model Header"
                                   toolsSectionHeader:@"Server Tools Header"];

  EXPECT_NSEQ([uiConfig menuLabelForTool:ComposeboxMode::kImageGeneration],
              @"Server Menu Image");
  EXPECT_NSEQ([uiConfig chipLabelForTool:ComposeboxMode::kImageGeneration],
              @"Server Chip Image");
  EXPECT_NSEQ([uiConfig hintTextForTool:ComposeboxMode::kImageGeneration],
              @"Server Hint Image");
  EXPECT_EQ([uiConfig iconForTool:ComposeboxMode::kImageGeneration], toolIcon);

  // Fallback for tools without server icon
  EXPECT_NE([uiConfig iconForTool:ComposeboxMode::kAIM], nil);

  EXPECT_NSEQ([uiConfig toolsSectionHeader], @"Server Tools Header");
  EXPECT_NSEQ([uiConfig modelSectionHeader], @"Server Model Header");
}

TEST_F(ComposeboxUIConfigTest, TestHeaderFallbacks) {
  ComposeboxUIConfig* uiConfig = [ComposeboxUIConfig localFallbackUIConfig];

  EXPECT_NSEQ(
      [uiConfig toolsSectionHeader],
      l10n_util::GetNSString(IDS_IOS_COMPOSEBOX_MENU_TOOLS_SECTION_TITLE));
  EXPECT_NSEQ(
      [uiConfig modelSectionHeader],
      l10n_util::GetNSStringF(IDS_IOS_COMPOSEBOX_MODEL_SELECTOR_TITLE, u"3"));
}

TEST_F(ComposeboxUIConfigTest, TestUnknownToolFallback) {
  ComposeboxUIConfig* uiConfig = [ComposeboxUIConfig localFallbackUIConfig];

  // Unknown tool fallback returns a sensible icon and does not crash.
  ComposeboxMode unknownTool = static_cast<ComposeboxMode>(999);
  EXPECT_NE([uiConfig iconForTool:unknownTool], nil);
}

// Tests that a server-only tool (`ComposeboxMode::kPTM`) returns empty local
// fallback labels without crashing in `removeToolAccessibilityLabelForTool:`,
// while providing a placeholder hint and fallback icon.
TEST_F(ComposeboxUIConfigTest,
       PtmLocalFallbackReturnsEmptyLabelsWithoutCrashing) {
  ComposeboxUIConfig* ui_config = [ComposeboxUIConfig localFallbackUIConfig];

  EXPECT_NSEQ([ui_config menuLabelForTool:ComposeboxMode::kPTM], @"");
  EXPECT_NSEQ([ui_config chipLabelForTool:ComposeboxMode::kPTM], @"");
  EXPECT_NSEQ(
      [ui_config removeToolAccessibilityLabelForTool:ComposeboxMode::kPTM],
      @"");
  EXPECT_NSEQ(
      [ui_config hintTextForTool:ComposeboxMode::kPTM],
      l10n_util::GetNSString(IDS_IOS_COMPOSEBOX_AIM_ENABLED_PLACEHOLDER));
  EXPECT_NE([ui_config iconForTool:ComposeboxMode::kPTM], nil);
}

// Tests that regular search with attachments shows the "Ask <DSE>" hint.
TEST_F(ComposeboxUIConfigTest, HintTextUsesDSENameForRegularSearchAttachments) {
  ComposeboxUIConfig* ui_config = [ComposeboxUIConfig localFallbackUIConfig];
  ui_config.hasAttachments = YES;
  ui_config.defaultSearchEngineName = @"TestEngine";

  EXPECT_NSEQ(
      [ui_config hintTextForTool:ComposeboxMode::kRegularSearch],
      l10n_util::GetNSStringF(IDS_OMNIBOX_EMPTY_ASK_HINT_SHORT_WITH_DSE_NAME,
                              u"TestEngine"));
  // Tools going to AI Mode still use their own hint.
  ui_config.willFulfillInAIM = YES;
  EXPECT_NSEQ([ui_config hintTextForTool:ComposeboxMode::kImageGeneration],
              l10n_util::GetNSString(IDS_IOS_COMPOSEBOX_IMAGE_GEN_PLACEHOLDER));
}

// Tests that a tool going to the Search results page shows the "Ask <DSE>"
// hint instead of its own hint.
TEST_F(ComposeboxUIConfigTest, HintTextUsesDSENameForToolInSearchResultsPage) {
  ComposeboxUIConfig* ui_config = [ComposeboxUIConfig localFallbackUIConfig];
  ui_config.willFulfillInAIM = NO;
  ui_config.defaultSearchEngineName = @"TestEngine";

  EXPECT_NSEQ(
      [ui_config hintTextForTool:ComposeboxMode::kImageGeneration],
      l10n_util::GetNSStringF(IDS_OMNIBOX_EMPTY_ASK_HINT_SHORT_WITH_DSE_NAME,
                              u"TestEngine"));
}

// Tests that regular search without attachments keeps the regular search hint.
TEST_F(ComposeboxUIConfigTest,
       HintTextKeepsRegularSearchHintWithoutAttachments) {
  ComposeboxUIConfig* ui_config = [ComposeboxUIConfig localFallbackUIConfig];
  ui_config.hasAttachments = NO;
  ui_config.willFulfillInAIM = NO;
  ui_config.defaultSearchEngineName = @"TestEngine";

  EXPECT_NSEQ([ui_config hintTextForTool:ComposeboxMode::kRegularSearch], nil);
}

// Tests that `chipIconForTool:` returns the dedicated server chip icon when
// both menu and chip icons are supplied.
TEST_F(ComposeboxUIConfigTest, ChipIconForToolReturnsDedicatedServerChipIcon) {
  UIImage* menu_icon = [[UIImage alloc] init];
  UIImage* chip_icon = [[UIImage alloc] init];
  std::unordered_map<ComposeboxMode, ComposeboxItemUIConfig*> tool_mapping;
  tool_mapping[ComposeboxMode::kPTM] =
      [[ComposeboxItemUIConfig alloc] initWithMenuLabel:@"Menu"
                                              chipLabel:@"Chip"
                                               hintText:@"Hint"
                                                   icon:menu_icon
                                               chipIcon:chip_icon];
  ComposeboxUIConfig* ui_config =
      [[ComposeboxUIConfig alloc] initWithToolMapping:tool_mapping
                                   modelSectionHeader:nil
                                   toolsSectionHeader:nil];

  UIImage* resolved_menu_icon = [ui_config iconForTool:ComposeboxMode::kPTM];
  UIImage* resolved_chip_icon =
      [ui_config chipIconForTool:ComposeboxMode::kPTM];

  EXPECT_EQ(resolved_menu_icon, menu_icon);
  EXPECT_EQ(resolved_chip_icon, chip_icon);
}

// Tests that `chipIconForTool:` falls back to the server menu icon when no
// separate chip icon is provided.
TEST_F(ComposeboxUIConfigTest,
       ChipIconForToolFallsBackToServerMenuIconWhenChipIconIsNil) {
  UIImage* menu_icon = [[UIImage alloc] init];
  std::unordered_map<ComposeboxMode, ComposeboxItemUIConfig*> tool_mapping;
  tool_mapping[ComposeboxMode::kPTM] =
      [[ComposeboxItemUIConfig alloc] initWithMenuLabel:@"Menu"
                                              chipLabel:@"Chip"
                                               hintText:@"Hint"
                                                   icon:menu_icon];
  ComposeboxUIConfig* ui_config =
      [[ComposeboxUIConfig alloc] initWithToolMapping:tool_mapping
                                   modelSectionHeader:nil
                                   toolsSectionHeader:nil];

  UIImage* resolved_chip_icon =
      [ui_config chipIconForTool:ComposeboxMode::kPTM];

  EXPECT_EQ(resolved_chip_icon, menu_icon);
}

// Tests that local fallback icons for `ComposeboxMode::kPTM` use untinted 20pt
// menu and 16pt chip assets in branded builds, and remain non-nil otherwise.
TEST_F(ComposeboxUIConfigTest, PtmFallbackIconsMatchMenuAndChipSizing) {
  ComposeboxUIConfig* ui_config = [ComposeboxUIConfig localFallbackUIConfig];

  UIImage* menu_icon = [ui_config iconForTool:ComposeboxMode::kPTM];
  UIImage* chip_icon = [ui_config chipIconForTool:ComposeboxMode::kPTM];

  ASSERT_NE(menu_icon, nil);
  ASSERT_NE(chip_icon, nil);
#if BUILDFLAG(IOS_USE_BRANDED_ASSETS)
  EXPECT_EQ(menu_icon.size.width, 20.0);
  EXPECT_EQ(menu_icon.size.height, 20.0);
  EXPECT_EQ(menu_icon.renderingMode, UIImageRenderingModeAlwaysOriginal);
  EXPECT_EQ(chip_icon.size.width, 16.0);
  EXPECT_EQ(chip_icon.size.height, 16.0);
  EXPECT_EQ(chip_icon.renderingMode, UIImageRenderingModeAlwaysOriginal);
#endif  // BUILDFLAG(IOS_USE_BRANDED_ASSETS)
}
