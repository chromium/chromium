// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/first_run/ui/gemini_consent_configuration_factory.h"

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/intelligence/bwg/first_run/ui/gemini_consent_configuration.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/shared/ui/buildflags.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/common/string_util.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// Spacing and icon size attributes.
const CGFloat kIconSize = 16.0;
const CGFloat kHeaderIconPointSize = 24.0;

// ISO alpha-2 country codes. Lowercased to match `base::ToLowerASCII`.
NSString* const kSouthKoreaCountryCode = @"kr";
NSString* const kUSCountryCode = @"us";

}  // namespace

@implementation GeminiConsentConfigurationFactory

+ (GeminiConsentConfiguration*)newUserConfigurationForManaged:(BOOL)isManaged
                                                       strict:(BOOL)useStrict
                                                      country:
                                                          (NSString*)country {
  NSArray<GeminiConsentRow*>* rows = [self standardRowsForManaged:isManaged
                                                        useStrict:useStrict];
  NSAttributedString* footnote = [self footnoteForCountry:country
                                                useStrict:useStrict];
  return [[GeminiConsentConfiguration alloc] initWithRows:rows
                                                 footnote:footnote
                                                   header:nil
                                              collapsible:YES
                                                useStrict:useStrict];
}

+ (GeminiConsentConfiguration*)liveConfigurationForManaged:(BOOL)isManaged {
  NSArray<GeminiConsentRow*>* rows = @[
    [self plainRowWithSymbol:SymbolMicrophone
               bodyMessageID:IDS_IOS_GEMINI_LIVE_CONSENT_FIRST_BOX_BODY],
    [self liveSecondRowForManaged:isManaged],
    [self liveThirdRow],
  ];
  return [[GeminiConsentConfiguration alloc] initWithRows:rows
                                                 footnote:nil
                                                   header:[self liveHeader]
                                              collapsible:NO
                                                useStrict:NO];
}

+ (GeminiConsentConfiguration*)actorConfiguration {
  NSArray<GeminiConsentRow*>* rows = @[
    [self plainRowWithSymbol:SymbolCheckmarkSeal
               bodyMessageID:IDS_IOS_GEMINI_ACTOR_CONSENT_FIRST_BOX_BODY],
    [self plainRowWithSymbol:SymbolPhoneSparkle
               bodyMessageID:IDS_IOS_GEMINI_ACTOR_CONSENT_SECOND_BOX_BODY],
    [self actorThirdRow],
  ];
  return [[GeminiConsentConfiguration alloc] initWithRows:rows
                                                 footnote:nil
                                                   header:[self actorHeader]
                                              collapsible:NO
                                                useStrict:NO];
}

#pragma mark - Private helpers

// Returns the default `UIImageSymbolConfiguration`.
+ (UIImageSymbolConfiguration*)defaultSymbolConfiguration {
  return [UIImageSymbolConfiguration
      configurationWithPointSize:kIconSize
                          weight:UIImageSymbolWeightMedium];
}

// Returns the default text attributes for consent body text.
+ (NSDictionary*)defaultTextAttributes {
  return @{
    NSFontAttributeName : PreferredFontForTextStyle(UIFontTextStyleBody),
    NSForegroundColorAttributeName : [UIColor colorNamed:kTextSecondaryColor]
  };
}

// Returns the footnote text attributes.
+ (NSDictionary*)footnoteTextAttributes {
  NSMutableParagraphStyle* paragraphStyle =
      [[NSMutableParagraphStyle alloc] init];
  paragraphStyle.alignment = NSTextAlignmentCenter;
  return @{
    NSFontAttributeName :
        [UIFont preferredFontForTextStyle:UIFontTextStyleFootnote],
    NSForegroundColorAttributeName : [UIColor colorNamed:kTextSecondaryColor],
    NSParagraphStyleAttributeName : paragraphStyle,
  };
}

// Returns an array of link attribute dictionaries for the given actions.
+ (NSArray<NSDictionary*>*)linkAttributesForActions:(NSArray<NSString*>*)actions
                                              style:(UIFontTextStyle)style {
  NSMutableArray* attributes = [NSMutableArray arrayWithCapacity:actions.count];
  for (NSString* action in actions) {
    NSDictionary* linkAttributes = @{
      NSLinkAttributeName : action,
      NSForegroundColorAttributeName : [UIColor colorNamed:kBlue600Color],
      NSUnderlineStyleAttributeName : @(NSUnderlineStyleNone),
      NSFontAttributeName :
          PreferredFontForTextStyle(style, UIFontWeightSemibold)
    };
    [attributes addObject:linkAttributes];
  }
  return attributes;
}

// Returns a constructed body text using embedded link delimiters.
+ (NSAttributedString*)attributedTextForBody:(NSString*)text
                                     actions:(NSArray<NSString*>*)actions {
  NSDictionary* attributes = [self defaultTextAttributes];
  NSArray<NSDictionary*>* linkAttributes =
      [self linkAttributesForActions:actions style:UIFontTextStyleBody];
  return AttributedStringFromStringWithLinks(text, attributes, linkAttributes);
}

// Helper to construct footnote text using embedded link delimiters.
+ (NSAttributedString*)attributedTextForFooter:(NSString*)text
                                       actions:(NSArray<NSString*>*)actions {
  NSDictionary* attributes = [self footnoteTextAttributes];
  NSArray<NSDictionary*>* linkAttributes =
      [self linkAttributesForActions:actions style:UIFontTextStyleFootnote];
  return AttributedStringFromStringWithLinks(text, attributes, linkAttributes);
}

// Builds a titleless consent row with a default-styled `symbol` icon and
// plain localized body text for `messageID`.
+ (GeminiConsentRow*)plainRowWithSymbol:(Symbol)symbol
                          bodyMessageID:(int)messageID {
  UIImage* icon =
      SymbolWithConfiguration(symbol, [self defaultSymbolConfiguration]);
  NSString* bodyText = l10n_util::GetNSString(messageID);
  NSAttributedString* body =
      [[NSAttributedString alloc] initWithString:bodyText
                                      attributes:[self defaultTextAttributes]];
  return [[GeminiConsentRow alloc] initWithIcon:icon title:nil body:body];
}

#pragma mark - New User FRE Helpers

// Builds, formats and orders the FRE consent rows.
//
// Layout structure:
// - Managed: [Tabs Sharing] -> [Enterprise Governance]
// - Normal:  [Tabs Sharing] -> [Standard Governance]
// - Strict:  [Tabs Sharing] -> [Connected Services] -> [Strict Governance]
+ (NSArray<GeminiConsentRow*>*)standardRowsForManaged:(BOOL)isManaged
                                            useStrict:(BOOL)useStrict {
  GeminiConsentRow* shareTabsRow = [self shareTabRowWithStrict:useStrict];
  GeminiConsentRow* governanceRow = [self dataGovernanceRowForStrict:useStrict
                                                             managed:isManaged];
  // Managed account layout is prioritized over the `useStrict` parameter.
  if (isManaged) {
    return @[ shareTabsRow, governanceRow ];
  }

  return useStrict
             ? @[ shareTabsRow, [self connectedServicesRow], governanceRow ]
             : @[ shareTabsRow, governanceRow ];
}

// Builds the share tab row, expanded by default.
+ (GeminiConsentRow*)shareTabRowWithStrict:(BOOL)useStrict {
  NSString* title = l10n_util::GetNSString(
      useStrict ? IDS_IOS_GEMINI_CONSENT_SHARE_TAB_TITLE_STRICT
                : IDS_IOS_GEMINI_CONSENT_SHARE_TAB_TITLE);
  NSString* text = l10n_util::GetNSString(
      useStrict ? IDS_IOS_GEMINI_CONSENT_SHARE_TAB_BODY_STRICT
                : IDS_IOS_GEMINI_CONSENT_SHARE_TAB_BODY);
  NSAttributedString* body =
      [[NSAttributedString alloc] initWithString:text
                                      attributes:[self defaultTextAttributes]];
  GeminiConsentRow* row = [[GeminiConsentRow alloc] initWithIcon:nil
                                                           title:title
                                                            body:body];
  row.collapsed = NO;
  return row;
}

// Returns the appropriate Data Governance row based on strict and managed
// parameters.
+ (GeminiConsentRow*)dataGovernanceRowForStrict:(BOOL)useStrict
                                        managed:(BOOL)isManaged {
  // Managed account layout is prioritized over the `useStrict` parameter.
  if (isManaged) {
    return [self dataGovernanceRowForManaged];
  }

  return useStrict ? [self dataGovernanceRowForStrict]
                   : [self dataGovernanceRowForNormal];
}

// Builds the enterprise row for managed accounts.
+ (GeminiConsentRow*)dataGovernanceRowForManaged {
  NSString* title = l10n_util::GetNSString(
      IDS_IOS_GEMINI_CONSENT_DATA_GORVERNANCE_MANAGED_TITLE);
  NSString* text = l10n_util::GetNSString(
      IDS_IOS_GEMINI_CONSENT_DATA_GORVERNANCE_MANAGED_BODY);
  NSAttributedString* body =
      [self attributedTextForBody:text
                          actions:@[ kGeminiDataGovernanceManagedLinkAction ]];
  GeminiConsentRow* row = [[GeminiConsentRow alloc] initWithIcon:nil
                                                           title:title
                                                            body:body];
  row.collapsed = YES;
  return row;
}

// Builds the data governance row for non managed layout.
+ (GeminiConsentRow*)dataGovernanceRowForNormal {
  NSString* title = l10n_util::GetNSString(
      IDS_IOS_GEMINI_CONSENT_DATA_GORVERNANCE_NON_MANAGED_TITLE);
  NSString* text = l10n_util::GetNSString(
      IDS_IOS_GEMINI_CONSENT_DATA_GORVERNANCE_NON_MANAGED_BODY);
  NSAttributedString* body = [self
      attributedTextForBody:text
                    actions:@[
                      kGeminiActivityLinkAction, kGeminiLocationInfoLinkAction,
                      kGeminiChoicesLinkAction
                    ]];
  GeminiConsentRow* row = [[GeminiConsentRow alloc] initWithIcon:nil
                                                           title:title
                                                            body:body];
  row.collapsed = YES;
  return row;
}

// Builds the data governance row for non managed strict layout.
+ (GeminiConsentRow*)dataGovernanceRowForStrict {
  NSString* title = l10n_util::GetNSString(
      IDS_IOS_GEMINI_CONSENT_STRICT_DATA_GOVERNANCE_TITLE);

  NSMutableAttributedString* body = [[NSMutableAttributedString alloc] init];

  NSDictionary* defaultAttributes = [self defaultTextAttributes];
  NSMutableDictionary* boldAttributes = [defaultAttributes mutableCopy];
  boldAttributes[NSFontAttributeName] =
      PreferredFontForTextStyle(UIFontTextStyleBody, UIFontWeightBold);

  // Subsection 1
  NSString* subtitle1 = l10n_util::GetNSString(
      IDS_IOS_GEMINI_CONSENT_STRICT_DATA_GOVERNANCE_SUBTITLE_1);
  [body appendAttributedString:[[NSAttributedString alloc]
                                   initWithString:subtitle1
                                       attributes:boldAttributes]];
  [body.mutableString appendString:@"\n"];

  NSString* text1 = l10n_util::GetNSString(
      IDS_IOS_GEMINI_CONSENT_STRICT_DATA_GOVERNANCE_BODY_1);
  NSAttributedString* paragraph1 =
      [self attributedTextForBody:text1
                          actions:@[
                            kGeminiUploadsLinkAction, kGeminiScreensLinkAction
                          ]];
  [body appendAttributedString:paragraph1];
  [body.mutableString appendString:@"\n\n"];

  // Subsection 2
  NSString* text2 = l10n_util::GetNSString(
      IDS_IOS_GEMINI_CONSENT_STRICT_DATA_GOVERNANCE_BODY_2);
  NSAttributedString* paragraph2 =
      [self attributedTextForBody:text2
                          actions:@[ kGeminiPauseActivityLinkAction ]];
  [body appendAttributedString:paragraph2];
  [body.mutableString appendString:@"\n\n"];

  // Subsection 3
  NSString* subtitle2 = l10n_util::GetNSString(
      IDS_IOS_GEMINI_CONSENT_STRICT_DATA_GOVERNANCE_SUBTITLE_2);
  [body appendAttributedString:[[NSAttributedString alloc]
                                   initWithString:subtitle2
                                       attributes:boldAttributes]];
  [body.mutableString appendString:@"\n"];

  NSString* text3 = l10n_util::GetNSString(
      IDS_IOS_GEMINI_CONSENT_STRICT_DATA_GOVERNANCE_BODY_3);
  [body appendAttributedString:[[NSAttributedString alloc]
                                   initWithString:text3
                                       attributes:defaultAttributes]];
  [body.mutableString appendString:@"\n\n"];

  // Subsection 4
  NSString* text4 = l10n_util::GetNSString(
      IDS_IOS_GEMINI_CONSENT_STRICT_DATA_GOVERNANCE_BODY_4);
  NSAttributedString* paragraph4 =
      [self attributedTextForBody:text4
                          actions:@[
                            kGeminiImproveSettingLinkAction,
                            kGeminiTrainingSettingLinkAction
                          ]];
  [body appendAttributedString:paragraph4];

  GeminiConsentRow* row = [[GeminiConsentRow alloc] initWithIcon:nil
                                                           title:title
                                                            body:body];
  row.collapsed = YES;
  return row;
}

// Builds the connected services row used for the strict layout.
+ (GeminiConsentRow*)connectedServicesRow {
  NSString* title =
      l10n_util::GetNSString(IDS_IOS_GEMINI_CONSENT_CONNECTED_SERVICES_TITLE);
  NSString* text =
      l10n_util::GetNSString(IDS_IOS_GEMINI_CONSENT_CONNECTED_SERVICES_BODY);
  NSAttributedString* body =
      [self attributedTextForBody:text
                          actions:@[ kGeminiConnectedServicesLinkAction ]];
  GeminiConsentRow* row = [[GeminiConsentRow alloc] initWithIcon:nil
                                                           title:title
                                                            body:body];
  row.collapsed = YES;
  return row;
}

// Builds the footnote attributed string.
+ (NSAttributedString*)footnoteForCountry:(NSString*)country
                                useStrict:(BOOL)useStrict {
  BOOL isKorea =
      country &&
      [country caseInsensitiveCompare:kSouthKoreaCountryCode] == NSOrderedSame;
  int baseTextID =
      isKorea
          ? (useStrict ? IDS_IOS_GEMINI_CONSENT_FOOTNOTE_TEXT_SOUTH_KOREA_STRICT
                       : IDS_IOS_GEMINI_CONSENT_FOOTNOTE_TEXT_SOUTH_KOREA)
          : (useStrict ? IDS_IOS_GEMINI_CONSENT_FOOTNOTE_TEXT_STRICT
                       : IDS_IOS_GEMINI_CONSENT_FOOTNOTE_TEXT);
  NSString* baseText = l10n_util::GetNSString(baseTextID);

  NSArray<NSString*>* actions;
  if (isKorea && useStrict) {
    actions = @[
      kGeminiFirstFootnoteLinkAction,
      kGeminiKoreanTermsLinkAction,
      kGeminiSecondFootnoteLinkAction,
      kGeminiActivityLinkAction,
      kGeminiLocationInfoLinkAction,
      kGeminiChoicesLinkAction,
    ];
  } else if (isKorea) {
    actions = @[
      kGeminiFirstFootnoteLinkAction,
      kGeminiKoreanTermsLinkAction,
      kGeminiSecondFootnoteLinkAction,
    ];
  } else if (useStrict) {
    actions = @[
      kGeminiActivityLinkAction,
      kGeminiLocationInfoLinkAction,
      kGeminiChoicesLinkAction,
      kGeminiFirstFootnoteLinkAction,
      kGeminiSecondFootnoteLinkAction,
    ];
  } else {
    actions = @[
      kGeminiFirstFootnoteLinkAction,
      kGeminiSecondFootnoteLinkAction,
    ];
  }

  NSMutableAttributedString* footnote =
      [[self attributedTextForFooter:baseText actions:actions] mutableCopy];

  BOOL isUS = country &&
              [country caseInsensitiveCompare:kUSCountryCode] == NSOrderedSame;
  if (isUS && !useStrict) {
    NSString* addition = l10n_util::GetNSString(
        IDS_IOS_GEMINI_CONSENT_FOOTNOTE_US_ONLY_ADDITION);
    [footnote.mutableString appendString:@" "];
    [footnote.mutableString appendString:addition];
  }

  if (useStrict) {
    NSMutableAttributedString* strictFootnote = [[self
        attributedTextForFooter:l10n_util::GetNSString(
                                    IDS_IOS_GEMINI_CONSENT_FOOTNOTE_WATCH_LABEL)
                        actions:@[ kGeminiWatchLinkAction ]] mutableCopy];
    [strictFootnote.mutableString appendString:@"\n\n"];
    [strictFootnote appendAttributedString:footnote];
    footnote = strictFootnote;
  }

  return footnote;
}

#pragma mark - Live FRE

// Builds the custom header for the Live consent FRE.
+ (GeminiConsentHeader*)liveHeader {
  UIImageSymbolConfiguration* config = [UIImageSymbolConfiguration
      configurationWithPointSize:kHeaderIconPointSize
                          weight:UIImageSymbolWeightMedium];
  UIImage* icon;
#if BUILDFLAG(IOS_USE_BRANDED_ASSETS)
  icon = SymbolWithConfiguration(SymbolGeminiLiveLogo, config);
#else
  icon = SymbolWithConfiguration(SymbolGeminiNonBrandedLogo, config);
#endif

  NSMutableAttributedString* attributedTitle =
      [[NSMutableAttributedString alloc]
          initWithString:l10n_util::GetNSString(
                             IDS_IOS_GEMINI_LIVE_CONSENT_TITLE)
              attributes:@{
                NSFontAttributeName : PreferredFontForTextStyle(
                    UIFontTextStyleTitle2, UIFontWeightRegular),
                NSForegroundColorAttributeName :
                    [UIColor colorNamed:kTextPrimaryColor]
              }];
  NSRange geminiRange = [attributedTitle.string rangeOfString:@"Gemini"];
  if (geminiRange.location != NSNotFound) {
    [attributedTitle addAttribute:NSForegroundColorAttributeName
                            value:[UIColor colorNamed:kBlue600Color]
                            range:geminiRange];
  }

  return [[GeminiConsentHeader alloc] initWithIcon:icon title:attributedTitle];
}

// Builds the second live FRE consent row.
+ (GeminiConsentRow*)liveSecondRowForManaged:(BOOL)isManaged {
  UIImage* icon = SymbolWithConfiguration(SymbolInfoCircle,
                                          [self defaultSymbolConfiguration]);
  NSString* text =
      isManaged
          ? l10n_util::GetNSString(
                IDS_IOS_GEMINI_LIVE_CONSENT_MANAGED_SECOND_BOX_BODY)
          : l10n_util::GetNSString(IDS_IOS_GEMINI_LIVE_CONSENT_SECOND_BOX_BODY);
  NSArray<NSString*>* actions =
      isManaged ? @[ kGeminiLivePrivacyHubManagedLinkAction ] : @[
        kGeminiLivePrivacyNoticeLinkAction, kGeminiLiveLearnMoreLinkAction
      ];
  NSAttributedString* body = [self attributedTextForBody:text actions:actions];
  return [[GeminiConsentRow alloc] initWithIcon:icon title:nil body:body];
}

// Builds the third live FRE consent row.
+ (GeminiConsentRow*)liveThirdRow {
  UIImage* icon = SymbolWithConfiguration(SymbolWarningShield,
                                          [self defaultSymbolConfiguration]);
  NSString* text =
      l10n_util::GetNSString(IDS_IOS_GEMINI_LIVE_CONSENT_THIRD_BOX_BODY);
  NSAttributedString* body =
      [self attributedTextForBody:text
                          actions:@[ kGeminiLivePrivacyPolicyLinkAction ]];
  return [[GeminiConsentRow alloc] initWithIcon:icon title:nil body:body];
}

#pragma mark - Actor FRE

// Builds the custom header for the Actor (Chrome auto browse) consent FRE.
+ (GeminiConsentHeader*)actorHeader {
  UIImageSymbolConfiguration* config = [UIImageSymbolConfiguration
      configurationWithPointSize:kHeaderIconPointSize
                          weight:UIImageSymbolWeightMedium];
  UIImage* icon = SymbolWithConfiguration(SymbolCursorArrowRays, config);
  NSAttributedString* attributedTitle = [[NSAttributedString alloc]
      initWithString:l10n_util::GetNSString(IDS_IOS_GEMINI_ACTOR_CONSENT_TITLE)
          attributes:@{
            NSFontAttributeName : PreferredFontForTextStyle(
                UIFontTextStyleTitle2, UIFontWeightBold),
            NSForegroundColorAttributeName :
                [UIColor colorNamed:kTextPrimaryColor],
          }];
  return [[GeminiConsentHeader alloc] initWithIcon:icon title:attributedTitle];
}

// Builds the third actor FRE consent row.
+ (GeminiConsentRow*)actorThirdRow {
  UIImage* icon =
      SymbolWithConfiguration(SymbolShield, [self defaultSymbolConfiguration]);
  NSString* text =
      l10n_util::GetNSString(IDS_IOS_GEMINI_ACTOR_CONSENT_THIRD_BOX_BODY);
  NSAttributedString* body =
      [self attributedTextForBody:text
                          actions:@[
                            kGeminiActorSafelyLinkAction,
                            kGeminiActorUnexpectedResultsLinkAction,
                          ]];
  return [[GeminiConsentRow alloc] initWithIcon:icon title:nil body:body];
}

@end
