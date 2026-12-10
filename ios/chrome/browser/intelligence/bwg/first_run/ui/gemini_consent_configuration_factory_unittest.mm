// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/first_run/ui/gemini_consent_configuration_factory.h"

#import "base/apple/foundation_util.h"
#import "ios/chrome/browser/intelligence/bwg/first_run/ui/gemini_consent_configuration.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/common/string_util.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// ISO alpha-2 country codes.
NSString* const kSouthKoreaCountryCode = @"kr";
NSString* const kUSCountryCode = @"us";

// Helper function to check for a link in an attributed string.
BOOL HasLinkWithAction(NSAttributedString* attributedText, NSString* action) {
  __block BOOL found_link = NO;
  [attributedText enumerateAttribute:NSLinkAttributeName
                             inRange:NSMakeRange(0, attributedText.length)
                             options:0
                          usingBlock:^(id value, NSRange range, BOOL* stop) {
                            if ([base::apple::ObjCCast<NSString>(value)
                                    isEqualToString:action]) {
                              found_link = YES;
                              *stop = YES;
                            }
                          }];
  return found_link;
}

}  // namespace

class GeminiConsentConfigurationFactoryTest : public PlatformTest {
 protected:
  GeminiConsentConfiguration* BuildStandardConfiguration(BOOL is_managed,
                                                         BOOL use_strict,
                                                         NSString* country) {
    return [GeminiConsentConfigurationFactory
        newUserConfigurationForManaged:is_managed
                                strict:use_strict
                               country:country];
  }

  GeminiConsentConfiguration* BuildLiveConfiguration(BOOL is_managed) {
    return [GeminiConsentConfigurationFactory
        liveConfigurationForManaged:is_managed];
  }

  GeminiConsentConfiguration* BuildActorConfiguration() {
    return [GeminiConsentConfigurationFactory actorConfiguration];
  }
};

// Tests that standard configuration rows count is exactly 2.
TEST_F(GeminiConsentConfigurationFactoryTest, StandardRowCount) {
  GeminiConsentConfiguration* config =
      BuildStandardConfiguration(NO, NO, kUSCountryCode);
  ASSERT_NE(nil, config);
  EXPECT_EQ(2U, config.rows.count);
  EXPECT_TRUE(config.collapsible);
  EXPECT_FALSE(config.useStrict);
  EXPECT_EQ(nil, config.header);
}

// Tests properties for non-managed accounts.
TEST_F(GeminiConsentConfigurationFactoryTest, StandardNonManagedAccountRows) {
  GeminiConsentConfiguration* config =
      BuildStandardConfiguration(NO, NO, kUSCountryCode);

  // Row 1: Share Tab
  GeminiConsentRow* row1 = config.rows[0];
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_GEMINI_CONSENT_SHARE_TAB_TITLE),
              row1.title);
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_GEMINI_CONSENT_SHARE_TAB_BODY),
              row1.body.string);

  // Row 2: Normal Governance
  GeminiConsentRow* row2 = config.rows[1];
  EXPECT_NSEQ(l10n_util::GetNSString(
                  IDS_IOS_GEMINI_CONSENT_DATA_GORVERNANCE_NON_MANAGED_TITLE),
              row2.title);
  StringWithTags parsedText2 = ParseStringWithLinks(l10n_util::GetNSString(
      IDS_IOS_GEMINI_CONSENT_DATA_GORVERNANCE_NON_MANAGED_BODY));
  EXPECT_NSEQ(parsedText2.string, row2.body.string);
  EXPECT_TRUE(HasLinkWithAction(row2.body, kGeminiActivityLinkAction));
  EXPECT_TRUE(HasLinkWithAction(row2.body, kGeminiLocationInfoLinkAction));
  EXPECT_TRUE(HasLinkWithAction(row2.body, kGeminiChoicesLinkAction));
}

// Tests properties for managed accounts.
TEST_F(GeminiConsentConfigurationFactoryTest, StandardManagedAccountRows) {
  GeminiConsentConfiguration* config =
      BuildStandardConfiguration(YES, NO, kUSCountryCode);

  // Row 1: Share Tab
  GeminiConsentRow* row1 = config.rows[0];
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_GEMINI_CONSENT_SHARE_TAB_TITLE),
              row1.title);
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_GEMINI_CONSENT_SHARE_TAB_BODY),
              row1.body.string);

  // Row 2: Managed Governance
  GeminiConsentRow* row2 = config.rows[1];
  EXPECT_NSEQ(l10n_util::GetNSString(
                  IDS_IOS_GEMINI_CONSENT_DATA_GORVERNANCE_MANAGED_TITLE),
              row2.title);
  StringWithTags parsedText2 = ParseStringWithLinks(l10n_util::GetNSString(
      IDS_IOS_GEMINI_CONSENT_DATA_GORVERNANCE_MANAGED_BODY));
  EXPECT_NSEQ(parsedText2.string, row2.body.string);
  EXPECT_TRUE(
      HasLinkWithAction(row2.body, kGeminiDataGovernanceManagedLinkAction));
}

// Tests footnote links and country additions.
TEST_F(GeminiConsentConfigurationFactoryTest, FootnoteForUSAndNonUS) {
  // US Footnote
  GeminiConsentConfiguration* us_config =
      BuildStandardConfiguration(NO, NO, kUSCountryCode);
  EXPECT_TRUE(
      HasLinkWithAction(us_config.footnote, kGeminiFirstFootnoteLinkAction));
  EXPECT_TRUE(
      HasLinkWithAction(us_config.footnote, kGeminiSecondFootnoteLinkAction));
  EXPECT_TRUE([us_config.footnote.string
      containsString:l10n_util::GetNSString(
                         IDS_IOS_GEMINI_CONSENT_FOOTNOTE_US_ONLY_ADDITION)]);

  // Korea Footnote
  GeminiConsentConfiguration* kr_config =
      BuildStandardConfiguration(NO, NO, kSouthKoreaCountryCode);
  EXPECT_TRUE(
      HasLinkWithAction(kr_config.footnote, kGeminiFirstFootnoteLinkAction));
  EXPECT_TRUE(
      HasLinkWithAction(kr_config.footnote, kGeminiKoreanTermsLinkAction));
  EXPECT_TRUE(
      HasLinkWithAction(kr_config.footnote, kGeminiSecondFootnoteLinkAction));
  EXPECT_FALSE([kr_config.footnote.string
      containsString:l10n_util::GetNSString(
                         IDS_IOS_GEMINI_CONSENT_FOOTNOTE_US_ONLY_ADDITION)]);
}

// Tests footnote strict watch link and regional strict strings.
TEST_F(GeminiConsentConfigurationFactoryTest, StrictConsentFootnote) {
  // US / ROW Strict Footnote
  GeminiConsentConfiguration* config =
      BuildStandardConfiguration(NO, YES, kUSCountryCode);
  EXPECT_TRUE(HasLinkWithAction(config.footnote, kGeminiWatchLinkAction));
  EXPECT_TRUE(HasLinkWithAction(config.footnote, kGeminiActivityLinkAction));
  EXPECT_TRUE(
      HasLinkWithAction(config.footnote, kGeminiLocationInfoLinkAction));
  EXPECT_TRUE(HasLinkWithAction(config.footnote, kGeminiChoicesLinkAction));
  EXPECT_TRUE(
      HasLinkWithAction(config.footnote, kGeminiFirstFootnoteLinkAction));
  EXPECT_TRUE(
      HasLinkWithAction(config.footnote, kGeminiSecondFootnoteLinkAction));
  StringWithTags parsedStrictUS = ParseStringWithLinks(
      l10n_util::GetNSString(IDS_IOS_GEMINI_CONSENT_FOOTNOTE_TEXT_STRICT));
  EXPECT_TRUE([config.footnote.string containsString:parsedStrictUS.string]);

  // Korea Strict Footnote
  GeminiConsentConfiguration* kr_config =
      BuildStandardConfiguration(NO, YES, kSouthKoreaCountryCode);
  EXPECT_TRUE(HasLinkWithAction(kr_config.footnote, kGeminiWatchLinkAction));
  EXPECT_TRUE(
      HasLinkWithAction(kr_config.footnote, kGeminiFirstFootnoteLinkAction));
  EXPECT_TRUE(
      HasLinkWithAction(kr_config.footnote, kGeminiKoreanTermsLinkAction));
  EXPECT_TRUE(
      HasLinkWithAction(kr_config.footnote, kGeminiSecondFootnoteLinkAction));
  EXPECT_TRUE(HasLinkWithAction(kr_config.footnote, kGeminiActivityLinkAction));
  EXPECT_TRUE(
      HasLinkWithAction(kr_config.footnote, kGeminiLocationInfoLinkAction));
  EXPECT_TRUE(HasLinkWithAction(kr_config.footnote, kGeminiChoicesLinkAction));
  StringWithTags parsedStrictKR = ParseStringWithLinks(l10n_util::GetNSString(
      IDS_IOS_GEMINI_CONSENT_FOOTNOTE_TEXT_SOUTH_KOREA_STRICT));
  EXPECT_TRUE([kr_config.footnote.string containsString:parsedStrictKR.string]);
}

// Tests that Live configuration has exactly 3 rows and a custom header.
TEST_F(GeminiConsentConfigurationFactoryTest, LiveConfigurationStructure) {
  GeminiConsentConfiguration* config = BuildLiveConfiguration(NO);
  ASSERT_NE(nil, config);
  EXPECT_EQ(3U, config.rows.count);
  EXPECT_FALSE(config.collapsible);
  EXPECT_FALSE(config.useStrict);

  // Header
  ASSERT_NE(nil, config.header);
  EXPECT_NE(nil, config.header.icon);
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_GEMINI_LIVE_CONSENT_TITLE),
              config.header.title.string);
}

// Tests properties of Live rows and links.
TEST_F(GeminiConsentConfigurationFactoryTest, LiveRowPropertiesAndLinks) {
  GeminiConsentConfiguration* config = BuildLiveConfiguration(NO);

  // Row 1
  GeminiConsentRow* row1 = config.rows[0];
  EXPECT_EQ(nil, row1.title);
  EXPECT_NSEQ(
      l10n_util::GetNSString(IDS_IOS_GEMINI_LIVE_CONSENT_FIRST_BOX_BODY),
      row1.body.string);

  // Row 2
  GeminiConsentRow* row2 = config.rows[1];
  EXPECT_EQ(nil, row2.title);
  StringWithTags parsedText2 = ParseStringWithLinks(
      l10n_util::GetNSString(IDS_IOS_GEMINI_LIVE_CONSENT_SECOND_BOX_BODY));
  EXPECT_NSEQ(parsedText2.string, row2.body.string);
  EXPECT_TRUE(HasLinkWithAction(row2.body, kGeminiLivePrivacyNoticeLinkAction));
  EXPECT_TRUE(HasLinkWithAction(row2.body, kGeminiLiveLearnMoreLinkAction));

  // Row 3
  GeminiConsentRow* row3 = config.rows[2];
  EXPECT_EQ(nil, row3.title);
  StringWithTags parsedText3 = ParseStringWithLinks(
      l10n_util::GetNSString(IDS_IOS_GEMINI_LIVE_CONSENT_THIRD_BOX_BODY));
  EXPECT_NSEQ(parsedText3.string, row3.body.string);
  EXPECT_TRUE(HasLinkWithAction(row3.body, kGeminiLivePrivacyPolicyLinkAction));
}

// Tests properties of Live rows and links for managed accounts.
TEST_F(GeminiConsentConfigurationFactoryTest,
       LiveRowPropertiesAndLinksForManaged) {
  GeminiConsentConfiguration* config = BuildLiveConfiguration(YES);
  GeminiConsentRow* row = config.rows[1];
  EXPECT_EQ(nil, row.title);
  StringWithTags parsedText = ParseStringWithLinks(l10n_util::GetNSString(
      IDS_IOS_GEMINI_LIVE_CONSENT_MANAGED_SECOND_BOX_BODY));
  EXPECT_NSEQ(parsedText.string, row.body.string);
  EXPECT_TRUE(
      HasLinkWithAction(row.body, kGeminiLivePrivacyHubManagedLinkAction));
}

// Tests properties of the strict consent layout.
TEST_F(GeminiConsentConfigurationFactoryTest, StrictConsentLayout) {
  GeminiConsentConfiguration* config =
      BuildStandardConfiguration(NO, YES, kUSCountryCode);
  ASSERT_NE(nil, config);
  ASSERT_EQ(3U, config.rows.count);
  EXPECT_TRUE(config.collapsible);
  EXPECT_TRUE(config.useStrict);

  // Row 1: Share Tab (Strict)
  GeminiConsentRow* row1 = config.rows[0];
  EXPECT_NSEQ(
      l10n_util::GetNSString(IDS_IOS_GEMINI_CONSENT_SHARE_TAB_TITLE_STRICT),
      row1.title);
  EXPECT_NSEQ(
      l10n_util::GetNSString(IDS_IOS_GEMINI_CONSENT_SHARE_TAB_BODY_STRICT),
      row1.body.string);

  // Row 2: Connected Services
  GeminiConsentRow* row2 = config.rows[1];
  EXPECT_NSEQ(
      l10n_util::GetNSString(IDS_IOS_GEMINI_CONSENT_CONNECTED_SERVICES_TITLE),
      row2.title);
  StringWithTags parsedText2 = ParseStringWithLinks(
      l10n_util::GetNSString(IDS_IOS_GEMINI_CONSENT_CONNECTED_SERVICES_BODY));
  EXPECT_NSEQ(parsedText2.string, row2.body.string);
  EXPECT_TRUE(HasLinkWithAction(row2.body, kGeminiConnectedServicesLinkAction));

  // Row 3: Strict Governance
  GeminiConsentRow* row3 = config.rows[2];
  EXPECT_NSEQ(l10n_util::GetNSString(
                  IDS_IOS_GEMINI_CONSENT_STRICT_DATA_GOVERNANCE_TITLE),
              row3.title);
  EXPECT_TRUE([row3.body.string
      containsString:
          l10n_util::GetNSString(
              IDS_IOS_GEMINI_CONSENT_STRICT_DATA_GOVERNANCE_SUBTITLE_1)]);
  StringWithTags parsedStrictBody1 =
      ParseStringWithLinks(l10n_util::GetNSString(
          IDS_IOS_GEMINI_CONSENT_STRICT_DATA_GOVERNANCE_BODY_1));
  EXPECT_TRUE([row3.body.string containsString:parsedStrictBody1.string]);
  EXPECT_TRUE(HasLinkWithAction(row3.body, kGeminiUploadsLinkAction));
  EXPECT_TRUE(HasLinkWithAction(row3.body, kGeminiScreensLinkAction));
  StringWithTags parsedStrictBody2 =
      ParseStringWithLinks(l10n_util::GetNSString(
          IDS_IOS_GEMINI_CONSENT_STRICT_DATA_GOVERNANCE_BODY_2));
  EXPECT_TRUE([row3.body.string containsString:parsedStrictBody2.string]);
  EXPECT_TRUE(HasLinkWithAction(row3.body, kGeminiPauseActivityLinkAction));
  EXPECT_TRUE([row3.body.string
      containsString:
          l10n_util::GetNSString(
              IDS_IOS_GEMINI_CONSENT_STRICT_DATA_GOVERNANCE_SUBTITLE_2)]);
  EXPECT_TRUE([row3.body.string
      containsString:
          l10n_util::GetNSString(
              IDS_IOS_GEMINI_CONSENT_STRICT_DATA_GOVERNANCE_BODY_3)]);
  StringWithTags parsedStrictBody4 =
      ParseStringWithLinks(l10n_util::GetNSString(
          IDS_IOS_GEMINI_CONSENT_STRICT_DATA_GOVERNANCE_BODY_4));
  EXPECT_TRUE([row3.body.string containsString:parsedStrictBody4.string]);
  EXPECT_TRUE(HasLinkWithAction(row3.body, kGeminiImproveSettingLinkAction));
  EXPECT_TRUE(HasLinkWithAction(row3.body, kGeminiTrainingSettingLinkAction));
}

// Tests that the standard configuration omits row icons and expands only the
// first row.
TEST_F(GeminiConsentConfigurationFactoryTest,
       LightweightFirstRunOmitsIconsAndExpandsFirstRow) {
  GeminiConsentConfiguration* config =
      BuildStandardConfiguration(/*is_managed=*/NO,
                                 /*use_strict=*/NO, kUSCountryCode);

  EXPECT_TRUE(config.collapsible);
  ASSERT_EQ(2u, config.rows.count);
  EXPECT_EQ(nil, config.rows[0].icon);
  EXPECT_FALSE(config.rows[0].collapsed);
  EXPECT_EQ(nil, config.rows[1].icon);
  EXPECT_TRUE(config.rows[1].collapsed);
}

// Tests properties for the Actor (Chrome auto browse) consent configuration.
TEST_F(GeminiConsentConfigurationFactoryTest, ActorConfiguration) {
  GeminiConsentConfiguration* config = BuildActorConfiguration();
  ASSERT_NE(nil, config);
  ASSERT_EQ(3U, config.rows.count);
  EXPECT_FALSE(config.collapsible);
  EXPECT_FALSE(config.useStrict);
  EXPECT_EQ(nil, config.footnote);
  ASSERT_NE(nil, config.header);
  EXPECT_NE(nil, config.header.icon);
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_GEMINI_ACTOR_CONSENT_TITLE),
              config.header.title.string);

  // Row 1.
  EXPECT_NE(nil, config.rows[0].icon);
  EXPECT_NSEQ(
      l10n_util::GetNSString(IDS_IOS_GEMINI_ACTOR_CONSENT_FIRST_BOX_BODY),
      config.rows[0].body.string);

  // Row 2.
  EXPECT_NE(nil, config.rows[1].icon);
  EXPECT_NSEQ(
      l10n_util::GetNSString(IDS_IOS_GEMINI_ACTOR_CONSENT_SECOND_BOX_BODY),
      config.rows[1].body.string);

  // Row 3 with "safely" and "unexpected results" links.
  EXPECT_NE(nil, config.rows[2].icon);
  StringWithTags parsed_text3 = ParseStringWithLinks(
      l10n_util::GetNSString(IDS_IOS_GEMINI_ACTOR_CONSENT_THIRD_BOX_BODY));
  EXPECT_NSEQ(parsed_text3.string, config.rows[2].body.string);
  EXPECT_TRUE(
      HasLinkWithAction(config.rows[2].body, kGeminiActorSafelyLinkAction));
  EXPECT_TRUE(HasLinkWithAction(config.rows[2].body,
                                kGeminiActorUnexpectedResultsLinkAction));
}
