// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/app/startup/chrome_app_startup_parameters.h"

#import <Foundation/Foundation.h>

#import <optional>

#import "base/command_line.h"
#import "base/strings/stringprintf.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "components/password_manager/core/browser/manage_passwords_referrer.h"
#import "components/password_manager/core/common/remote_actor/remote_actor_features.h"
#import "ios/chrome/app/app_startup_parameters.h"
#import "ios/chrome/app/startup/app_launch_metrics.h"
#import "ios/chrome/app/startup/app_startup_utils.h"
#import "ios/chrome/app/startup/remote_actor_startup_test_util.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/browser/default_browser/model/utils_test_support.h"
#import "ios/chrome/browser/flags/chrome_switches.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/passwords/model/remote_actor/remote_actor_constants.h"
#import "ios/chrome/browser/passwords/model/remote_actor/remote_actor_metrics.h"
#import "ios/chrome/browser/passwords/model/remote_actor/test/scoped_keychain_access_group_override.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/common/app_group/app_group_constants.h"
#import "ios/components/webui/web_ui_url_constants.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

namespace {
void CheckLaunchSourceForURL(first_run::ExternalLaunch expectedSource,
                             NSString* urlString) {
  NSURL* url = [NSURL URLWithString:urlString];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:@"com.apple.mobilesafari"
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];
  EXPECT_EQ(expectedSource, [params launchSource]);
}

// Test fixture for testing `ChromeAppStartupParameters` with the legacy startup
// flow.
class AppStartupParametersTest : public PlatformTest {
 protected:
  AppStartupParametersTest() {
    ResetEnableNewStartupFlowEnabledForTesting();
    scoped_feature_list_.InitAndDisableFeature(kEnableNewStartupFlow);
    SaveEnableNewStartupFlowForNextStart();
  }

  ~AppStartupParametersTest() override {
    ResetEnableNewStartupFlowEnabledForTesting();
    CleanupRemoteActorTestData();
    [app_group::GetCommonGroupUserDefaults()
        removeObjectForKey:app_group::kChromeCapabilitiesPreference];
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  ScopedRemoteActorKeychainAccessGroupOverrideForTesting keychain_override_{
      nil};
};

// Tests that parsing an empty URL returns nil.
TEST_F(AppStartupParametersTest, ParseURLWithEmptyURL) {
  NSURL* url = [NSURL URLWithString:@""];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  EXPECT_FALSE(params);
}

TEST_F(AppStartupParametersTest, ParseURLWithOneProtocol) {
  NSURL* url = [NSURL URLWithString:@"protocol://www.google.com"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];
  // Here "protocol" opens the app and no protocol is given for the parsed URL,
  // which defaults to be "http".
  EXPECT_EQ("http://www.google.com/", [params externalURL].spec());
}

TEST_F(AppStartupParametersTest, ParseURLWithEmptyParsedURL) {
  // Test chromium://
  NSURL* url = [NSURL URLWithString:@"chromium://"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  EXPECT_FALSE(params);
}

TEST_F(AppStartupParametersTest, ParseURLWithParsedURLDefaultToHttp) {
  NSURL* url = [NSURL URLWithString:@"chromium://www.google.com"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  EXPECT_EQ("http://www.google.com/", [params externalURL].spec());
}

TEST_F(AppStartupParametersTest, ParseURLWithInvalidParsedURL) {
  NSURL* url = [NSURL URLWithString:@"http:google.com:foo"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  EXPECT_FALSE(params);
}

TEST_F(AppStartupParametersTest, ParseURLWithHttpsParsedURL) {
  NSURL* url = [NSURL URLWithString:@"chromiums://www.google.com"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  EXPECT_EQ("https://www.google.com/", [params externalURL].spec());
}

// Tests that http url remains unchanged.
TEST_F(AppStartupParametersTest, ParseURLWithHttpURL) {
  NSURL* url = [NSURL URLWithString:@"http://www.google.com"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  EXPECT_EQ("http://www.google.com/", [params externalURL]);
}

// Tests that https url remains unchanged.
TEST_F(AppStartupParametersTest, ParseURLWithHttpsURL) {
  NSURL* url = [NSURL URLWithString:@"https://www.google.com"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  EXPECT_EQ("https://www.google.com/", [params externalURL]);
}

TEST_F(AppStartupParametersTest, ParseURLWithXCallbackURL) {
  NSURL* url =
      [NSURL URLWithString:@"chromium-x-callback://x-callback-url/open?"
                            "url=https://www.google.com"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];
  EXPECT_EQ("https://www.google.com/", [params externalURL].spec());
}

TEST_F(AppStartupParametersTest, ParseURLWithXCallbackURLAndExtraParams) {
  NSURL* url =
      [NSURL URLWithString:@"chromium-x-callback://x-callback-url/open?"
                            "url=https://www.google.com&"
                            "x-success=http://success"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];
  EXPECT_EQ("https://www.google.com/", [params externalURL].spec());
}

TEST_F(AppStartupParametersTest, ParseURLWithMalformedXCallbackURL) {
  NSURL* url = [NSURL
      URLWithString:@"chromium-x-callback://x-callback-url/open?url=foobar&"
                     "x-source=myapp&x-success=http://success"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:@"com.myapp"
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];
  EXPECT_FALSE(params);
}

TEST_F(AppStartupParametersTest, ParseURLWithJavascriptURLInXCallbackURL) {
  NSURL* url = [NSURL
      URLWithString:
          @"chromium-x-callback://x-callback-url/open?url="
           "javascript:window.open()&x-source=myapp&x-success=http://success"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:@"com.myapp"
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];
  EXPECT_FALSE(params);
}

TEST_F(AppStartupParametersTest, ParseURLWithChromeURLInXCallbackURL) {
  NSURL* url =
      [NSURL URLWithString:@"chromium-x-callback://x-callback-url/open?url="
                            "chrome:passwords"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:@"com.myapp"
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];
  EXPECT_FALSE(params);
}

TEST_F(AppStartupParametersTest, ParseURLWithFileParsedURL) {
  NSURL* url = [NSURL URLWithString:@"file://localhost/path/to/file.pdf"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  std::string expected_url_string = base::StringPrintf(
      "%s://%s/file.pdf", kChromeUIScheme, kChromeUIExternalFileHost);

  EXPECT_EQ(expected_url_string, [params externalURL].spec());
}

TEST_F(AppStartupParametersTest, ParseURLWithAppGroupVoiceSearch) {
  ChromeAppStartupParameters* params =
      [ChromeAppStartupParameters startupParametersForCommand:@"voicesearch"
                                             withExternalText:nil
                                                 externalData:nil
                                                        index:0
                                                          URL:nil
                                            sourceApplication:nil
                                      secureSourceApplication:nil
                                         forceApplicationMode:NO];

  std::string expected_url_string =
      base::StringPrintf("%s://%s/", kChromeUIScheme, kChromeUINewTabHost);

  EXPECT_EQ(expected_url_string, [params externalURL].spec());
  EXPECT_EQ([params postOpeningAction], START_VOICE_SEARCH);
}

TEST_F(AppStartupParametersTest, ParseURLWithAppGroupQRCode) {
  ChromeAppStartupParameters* params =
      [ChromeAppStartupParameters startupParametersForCommand:@"qrscanner"
                                             withExternalText:nil
                                                 externalData:nil
                                                        index:0
                                                          URL:nil
                                            sourceApplication:nil
                                      secureSourceApplication:nil
                                         forceApplicationMode:NO];

  std::string expected_url_string =
      base::StringPrintf("%s://%s/", kChromeUIScheme, kChromeUINewTabHost);

  EXPECT_EQ(expected_url_string, [params externalURL].spec());
  EXPECT_EQ([params postOpeningAction], START_QR_CODE_SCANNER);
}

TEST_F(AppStartupParametersTest, ParseURLWithAppGroupFocusOmbnibox) {
  ChromeAppStartupParameters* params =
      [ChromeAppStartupParameters startupParametersForCommand:@"focusomnibox"
                                             withExternalText:nil
                                                 externalData:nil
                                                        index:0
                                                          URL:nil
                                            sourceApplication:nil
                                      secureSourceApplication:nil
                                         forceApplicationMode:NO];

  std::string expected_url_string =
      base::StringPrintf("%s://%s/", kChromeUIScheme, kChromeUINewTabHost);

  EXPECT_EQ(expected_url_string, [params externalURL].spec());
  EXPECT_EQ([params postOpeningAction], FOCUS_OMNIBOX);
}

TEST_F(AppStartupParametersTest, ParseURLWithAppGroupNewTab) {
  ChromeAppStartupParameters* params =
      [ChromeAppStartupParameters startupParametersForCommand:@"newtab"
                                             withExternalText:nil
                                                 externalData:nil
                                                        index:0
                                                          URL:nil
                                            sourceApplication:nil
                                      secureSourceApplication:nil
                                         forceApplicationMode:NO];
  std::string expected_url_string =
      base::StringPrintf("%s://%s/", kChromeUIScheme, kChromeUINewTabHost);

  EXPECT_EQ(expected_url_string, [params externalURL].spec());
  EXPECT_EQ([params postOpeningAction], NO_ACTION);
}

TEST_F(AppStartupParametersTest, ParseURLWithAppGroupOpenURL) {
  ChromeAppStartupParameters* params =
      [ChromeAppStartupParameters startupParametersForCommand:@"openurl"
                                             withExternalText:@"http://foo/bar"
                                                 externalData:nil
                                                        index:0
                                                          URL:nil
                                            sourceApplication:nil
                                      secureSourceApplication:nil
                                         forceApplicationMode:NO];

  EXPECT_EQ("http://foo/bar", [params externalURL].spec());
}

TEST_F(AppStartupParametersTest, ParseURLWithAppGroupGarbage) {
  ChromeAppStartupParameters* params =
      [ChromeAppStartupParameters startupParametersForCommand:@"garbage"
                                             withExternalText:nil
                                                 externalData:nil
                                                        index:0
                                                          URL:nil
                                            sourceApplication:nil
                                      secureSourceApplication:nil
                                         forceApplicationMode:NO];
  EXPECT_FALSE(params);
}

TEST_F(AppStartupParametersTest, FirstRunExternalLaunchSource) {
  // Key at the beginning of query string.
  CheckLaunchSourceForURL(
      first_run::LAUNCH_BY_SMARTAPPBANNER,
      @"http://www.google.com/search?safarisab=1&query=pony");
  // Key at the end of query string.
  CheckLaunchSourceForURL(
      first_run::LAUNCH_BY_SMARTAPPBANNER,
      @"http://www.google.com/search?query=pony&safarisab=1");
  // Key in the middle of query string.
  CheckLaunchSourceForURL(
      first_run::LAUNCH_BY_SMARTAPPBANNER,
      @"http://www.google.com/search?query=pony&safarisab=1&hl=en");
  // Key without '=' sign at the beginning, end, and middle of query string.
  CheckLaunchSourceForURL(first_run::LAUNCH_BY_SMARTAPPBANNER,
                          @"http://www.google.com/search?safarisab&query=pony");
  CheckLaunchSourceForURL(first_run::LAUNCH_BY_SMARTAPPBANNER,
                          @"http://www.google.com/search?query=pony&safarisab");
  CheckLaunchSourceForURL(
      first_run::LAUNCH_BY_SMARTAPPBANNER,
      @"http://www.google.com/search?query=pony&safarisab&hl=en");
  // No query string in URL.
  CheckLaunchSourceForURL(first_run::LAUNCH_BY_MOBILESAFARI,
                          @"http://www.google.com/");
  CheckLaunchSourceForURL(first_run::LAUNCH_BY_MOBILESAFARI,
                          @"http://www.google.com/safarisab/foo/bar");
  // Key not present in query string.
  CheckLaunchSourceForURL(first_run::LAUNCH_BY_MOBILESAFARI,
                          @"http://www.google.com/search?query=pony");
  // Key is a substring of some other string.
  CheckLaunchSourceForURL(
      first_run::LAUNCH_BY_MOBILESAFARI,
      @"http://www.google.com/search?query=pony&safarisabcdefg=1");
  CheckLaunchSourceForURL(
      first_run::LAUNCH_BY_MOBILESAFARI,
      @"http://www.google.com/search?query=pony&notsafarisab=1&abc=def");
}

// Tests that search widget url is parsed correctly, and the right metric is
// recorded.
TEST_F(AppStartupParametersTest, ParseSearchWidgetKit) {
  base::HistogramTester histogram_tester;
  NSURL* url = [NSURL URLWithString:@"chromewidgetkit://search-widget/search"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  std::string expected_url_string =
      base::StringPrintf("%s://%s/", kChromeUIScheme, kChromeUINewTabHost);

  EXPECT_EQ(params.externalURL.spec(), expected_url_string);
  EXPECT_EQ(params.postOpeningAction, FOCUS_OMNIBOX);
  [params fetchAppSwitcherParamsWithBlock:^(
              ApplicationModeForTabOpening applicationMode) {
    EXPECT_NE(applicationMode, ApplicationModeForTabOpening::INCOGNITO);
  }];

  histogram_tester.ExpectUniqueSample(kWidgetKitActionHistogram, 1, 1);
}

// Tests that quick actions widget search url is parsed correctly, and the right
// metric is recorded.
TEST_F(AppStartupParametersTest, ParseQuickActionsWidgetKitSearch) {
  base::HistogramTester histogram_tester;
  NSURL* url =
      [NSURL URLWithString:@"chromewidgetkit://quick-actions-widget/search"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  std::string expected_url_string =
      base::StringPrintf("%s://%s/", kChromeUIScheme, kChromeUINewTabHost);

  EXPECT_EQ(params.externalURL.spec(), expected_url_string);
  EXPECT_EQ(params.postOpeningAction, FOCUS_OMNIBOX);
  [params fetchAppSwitcherParamsWithBlock:^(
              ApplicationModeForTabOpening applicationMode) {
    EXPECT_NE(applicationMode, ApplicationModeForTabOpening::INCOGNITO);
  }];
  histogram_tester.ExpectUniqueSample(kWidgetKitActionHistogram, 2, 1);
}

// Tests that quick actions widget incognito url is parsed correctly, and the
// right metric is recorded.
TEST_F(AppStartupParametersTest, ParseQuickActionsWidgetKitIncognito) {
  base::HistogramTester histogram_tester;
  NSURL* url =
      [NSURL URLWithString:@"chromewidgetkit://quick-actions-widget/incognito"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  std::string expected_url_string =
      base::StringPrintf("%s://%s/", kChromeUIScheme, kChromeUINewTabHost);

  EXPECT_EQ(params.externalURL.spec(), expected_url_string);
  EXPECT_EQ(params.postOpeningAction, FOCUS_OMNIBOX);
  [params fetchAppSwitcherParamsWithBlock:^(
              ApplicationModeForTabOpening applicationMode) {
    EXPECT_EQ(applicationMode, ApplicationModeForTabOpening::INCOGNITO);
  }];
  histogram_tester.ExpectUniqueSample(kWidgetKitActionHistogram, 3, 1);
}

// Tests that quick actions widget voice search url is parsed correctly, and the
// right metric is recorded.
TEST_F(AppStartupParametersTest, ParseQuickActionsWidgetKitVoiceSearch) {
  base::HistogramTester histogram_tester;
  NSURL* url = [NSURL
      URLWithString:@"chromewidgetkit://quick-actions-widget/voicesearch"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  std::string expected_url_string =
      base::StringPrintf("%s://%s/", kChromeUIScheme, kChromeUINewTabHost);

  EXPECT_EQ(params.externalURL.spec(), expected_url_string);
  EXPECT_EQ(params.postOpeningAction, START_VOICE_SEARCH);
  histogram_tester.ExpectUniqueSample(kWidgetKitActionHistogram, 4, 1);
}

// Tests that quick actions widget QR reader url is parsed correctly, and the
// right metric is recorded.
TEST_F(AppStartupParametersTest, ParseQuickActionsWidgetKitQRReader) {
  base::HistogramTester histogram_tester;
  NSURL* url =
      [NSURL URLWithString:@"chromewidgetkit://quick-actions-widget/qrreader"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  std::string expected_url_string =
      base::StringPrintf("%s://%s/", kChromeUIScheme, kChromeUINewTabHost);

  EXPECT_EQ(params.externalURL.spec(), expected_url_string);
  EXPECT_EQ(params.postOpeningAction, START_QR_CODE_SCANNER);
  histogram_tester.ExpectUniqueSample(kWidgetKitActionHistogram, 5, 1);
}

// Tests that quick actions widget Lens url is parsed correctly, and the
// right metric is recorded.
TEST_F(AppStartupParametersTest, ParseQuickActionsWidgetKitLens) {
  base::HistogramTester histogram_tester;
  NSURL* url =
      [NSURL URLWithString:@"chromewidgetkit://quick-actions-widget/lens"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  EXPECT_TRUE(params.externalURL.is_empty());
  EXPECT_EQ(params.postOpeningAction, START_LENS_FROM_HOME_SCREEN_WIDGET);
  histogram_tester.ExpectUniqueSample(kWidgetKitActionHistogram, 10, 1);
}

// Tests that shortcuts action search is parsed correctly, and the
// right metric is recorded.
TEST_F(AppStartupParametersTest, ParseShortcutWidgetSearch) {
  base::HistogramTester histogram_tester;
  NSURL* url =
      [NSURL URLWithString:@"chromewidgetkit://shortcuts-widget/search"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  EXPECT_EQ(params.externalURL, kChromeUINewTabURL);
  EXPECT_EQ(params.postOpeningAction, FOCUS_OMNIBOX);
  histogram_tester.ExpectUniqueSample(kWidgetKitActionHistogram, 11, 1);
}

// Tests that shortcuts action open is parsed correctly, and the
// right metric is recorded.
TEST_F(AppStartupParametersTest, ParseShortcutWidgetOpen) {
  base::HistogramTester histogram_tester;
  NSURL* url = [NSURL URLWithString:@"chromewidgetkit://shortcuts-widget/"
                                    @"open?url=https://www.example.org"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  EXPECT_EQ(params.externalURL, "https://www.example.org/");
  EXPECT_EQ(params.postOpeningAction, NO_ACTION);
  histogram_tester.ExpectUniqueSample(kWidgetKitActionHistogram, 12, 1);
}

// Tests that shortcuts action open with invalid URL is parsed correctly, and
// no metric is recorded.
TEST_F(AppStartupParametersTest, ParseShortcutWidgetOpenInvalid) {
  base::HistogramTester histogram_tester;
  NSURL* url = [NSURL
      URLWithString:@"chromewidgetkit://shortcuts-widget/open?url=not_a_url"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  EXPECT_EQ(params, nil);
  histogram_tester.ExpectTotalCount(kWidgetKitActionHistogram, 0);
}

// Tests that dino widget game url is parsed correctly, and the right metric is
// recorded.
TEST_F(AppStartupParametersTest, ParseDinoWidgetKit) {
  base::HistogramTester histogram_tester;
  NSURL* url = [NSURL URLWithString:@"chromewidgetkit://dino-game-widget/game"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  GURL expected_url =
      GURL(base::StringPrintf("%s://%s", kChromeUIScheme, kChromeUIDinoHost));

  EXPECT_EQ(params.externalURL, expected_url);
  histogram_tester.ExpectUniqueSample(kWidgetKitActionHistogram, 0, 1);
}

// Tests that the lockscreen launcher widget search url is handled correctly.
TEST_F(AppStartupParametersTest, ParseLockscreenLauncherSearch) {
  base::HistogramTester histogram_tester;
  NSURL* url = [NSURL
      URLWithString:@"chromewidgetkit://lockscreen-launcher-widget/search"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  std::string expected_url_string =
      base::StringPrintf("%s://%s/", kChromeUIScheme, kChromeUINewTabHost);

  EXPECT_EQ(params.externalURL.spec(), expected_url_string);
  EXPECT_EQ(params.postOpeningAction, FOCUS_OMNIBOX);
  [params fetchAppSwitcherParamsWithBlock:^(
              ApplicationModeForTabOpening applicationMode) {
    EXPECT_NE(applicationMode, ApplicationModeForTabOpening::INCOGNITO);
  }];
  histogram_tester.ExpectUniqueSample(kWidgetKitActionHistogram, 6, 1);
}

// Tests that the lockscreen launcher widget incognito url is handled correctly.
TEST_F(AppStartupParametersTest, ParseLockscreenLauncherIncognito) {
  base::HistogramTester histogram_tester;
  NSURL* url = [NSURL
      URLWithString:@"chromewidgetkit://lockscreen-launcher-widget/incognito"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  std::string expected_url_string =
      base::StringPrintf("%s://%s/", kChromeUIScheme, kChromeUINewTabHost);

  EXPECT_EQ(params.externalURL.spec(), expected_url_string);
  EXPECT_EQ(params.postOpeningAction, FOCUS_OMNIBOX);
  [params fetchAppSwitcherParamsWithBlock:^(
              ApplicationModeForTabOpening applicationMode) {
    EXPECT_EQ(applicationMode, ApplicationModeForTabOpening::INCOGNITO);
  }];
  histogram_tester.ExpectUniqueSample(kWidgetKitActionHistogram, 7, 1);
}

// Tests that the lockscreen launcher widget voice search url is
// handled correctly.
TEST_F(AppStartupParametersTest, ParseLockscreenLauncherVoiceSearch) {
  base::HistogramTester histogram_tester;
  NSURL* url =
      [NSURL URLWithString:
                 @"chromewidgetkit://lockscreen-launcher-widget/voicesearch"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  std::string expected_url_string =
      base::StringPrintf("%s://%s/", kChromeUIScheme, kChromeUINewTabHost);

  EXPECT_EQ(params.externalURL.spec(), expected_url_string);
  EXPECT_EQ(params.postOpeningAction, START_VOICE_SEARCH);
  histogram_tester.ExpectUniqueSample(kWidgetKitActionHistogram, 8, 1);
}

// Tests that the lockscreen launcher widget game url is handled correctly.
TEST_F(AppStartupParametersTest, ParseLockscreenLauncherGame) {
  base::HistogramTester histogram_tester;
  NSURL* url = [NSURL
      URLWithString:@"chromewidgetkit://lockscreen-launcher-widget/game"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  GURL expected_url =
      GURL(base::StringPrintf("%s://%s", kChromeUIScheme, kChromeUIDinoHost));

  EXPECT_EQ(params.externalURL, expected_url);
  histogram_tester.ExpectUniqueSample(kWidgetKitActionHistogram, 9, 1);
}

// Tests that search passwords widget url is parsed correctly, and the right
// metric is recorded.
TEST_F(AppStartupParametersTest, ParseSearchPasswordsWidgetKit) {
  base::HistogramTester histogram_tester;
  NSURL* url =
      [NSURL URLWithString:
                 @"chromewidgetkit://search-passwords-widget/search-passwords"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  EXPECT_TRUE(params.externalURL.is_empty());
  EXPECT_EQ(params.postOpeningAction, SEARCH_PASSWORDS);
  [params fetchAppSwitcherParamsWithBlock:^(
              ApplicationModeForTabOpening applicationMode) {
    EXPECT_NE(applicationMode, ApplicationModeForTabOpening::INCOGNITO);
  }];
  histogram_tester.ExpectUniqueSample(kWidgetKitActionHistogram, 13, 1);
  histogram_tester.ExpectBucketCount(
      "PasswordManager.ManagePasswordsReferrer",
      password_manager::ManagePasswordsReferrer::kSearchPasswordsWidget, 1);
}

// Tests that the external action scheme is handled correctly with the "OpenNTP"
// action.
TEST_F(AppStartupParametersTest, ExternalActionSchemeOpenNTP) {
  ClearDefaultBrowserPromoData();

  base::HistogramTester histogram_tester;
  NSURL* url = [NSURL
      URLWithString:@"googlechromes://ChromeExternalAction/OpenNTP?test=2"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  EXPECT_EQ(params.externalURL, GURL("chrome://newtab/"));
  histogram_tester.ExpectBucketCount(kAppLaunchSource,
                                     AppLaunchSource::EXTERNAL_ACTION, 1);
  histogram_tester.ExpectBucketCount(kExternalActionHistogram,
                                     /*ACTION_OPEN_NTP*/ 1, 1);
}

// Tests that the external action scheme is handled correctly with the
// "DefaultBrowserSettings" action.
TEST_F(AppStartupParametersTest, ExternalActionSchemeDefaultBrowserSettings) {
  ClearDefaultBrowserPromoData();

  base::HistogramTester histogram_tester;
  NSURL* url = [NSURL
      URLWithString:
          @"googlechrome://ChromeExternalAction/DefaultBrowserSettings?test=3"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  EXPECT_EQ(params.postOpeningAction, EXTERNAL_ACTION_SHOW_BROWSER_SETTINGS);
  EXPECT_TRUE(params.externalURL.is_empty());
  histogram_tester.ExpectBucketCount(kAppLaunchSource,
                                     AppLaunchSource::EXTERNAL_ACTION, 1);
  histogram_tester.ExpectBucketCount(kExternalActionHistogram,
                                     /*ACTION_DEFAULT_BROWSER_SETTINGS*/ 2, 1);
}

// Tests that the external action scheme is handled correctly with the
// "DefaultBrowserSettings" action, but Chrome is already default browser.
TEST_F(AppStartupParametersTest,
       ExternalActionSchemeDefaultBrowserSettingsChromeAlreadyDefaultBrowser) {
  LogOpenHTTPURLFromExternalURL();

  base::HistogramTester histogram_tester;
  NSURL* url = [NSURL
      URLWithString:
          @"googlechrome://ChromeExternalAction/DefaultBrowserSettings?test=3"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  EXPECT_EQ(params.externalURL, GURL("chrome://newtab/"));
  histogram_tester.ExpectBucketCount(kAppLaunchSource,
                                     AppLaunchSource::EXTERNAL_ACTION, 1);
  histogram_tester.ExpectBucketCount(
      kExternalActionHistogram,
      /*ACTION_SKIPPED_DEFAULT_BROWSER_SETTINGS_FOR_NTP*/ 3, 1);
}

// Tests that the external action scheme is handled correctly with the
// "appstoregeminipromo" action.
TEST_F(AppStartupParametersTest, ExternalActionSchemeAppStoreGeminiPromo) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({kPageActionMenu}, {});

  base::HistogramTester histogram_tester;
  NSURL* url =
      [NSURL URLWithString:
                 @"googlechromes://ChromeExternalAction/appstoregeminipromo"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  EXPECT_TRUE(params);
  EXPECT_EQ(kGeminiAppStorePromoURL, params.externalURL.spec());
  histogram_tester.ExpectBucketCount(kAppLaunchSource,
                                     AppLaunchSource::EXTERNAL_ACTION, 1);
  histogram_tester.ExpectBucketCount(kExternalActionHistogram,
                                     /*ACTION_APP_STORE_GEMINI_PROMO*/ 4, 1);
}

// Tests that the external action scheme is handled with a Chromium-flavored
// URL.
TEST_F(AppStartupParametersTest, ExternalActionSchemeChromiumURLHandled) {
  ClearDefaultBrowserPromoData();

  base::HistogramTester histogram_tester;
  NSURL* url =
      [NSURL URLWithString:@"chromium://ChromeExternalAction/OpenNTP?test=4"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  EXPECT_EQ(params.externalURL, GURL("chrome://newtab/"));
  histogram_tester.ExpectBucketCount(kAppLaunchSource,
                                     AppLaunchSource::EXTERNAL_ACTION, 1);
  histogram_tester.ExpectBucketCount(kExternalActionHistogram,
                                     /*ACTION_OPEN_NTP*/ 1, 1);
}

// Tests that the external action scheme does nothing when passed an invalid
// action.
TEST_F(AppStartupParametersTest, ExternalActionSchemeInvalidAction) {
  base::HistogramTester histogram_tester;
  NSURL* url = [NSURL
      URLWithString:@"googlechromes://ChromeExternalAction/invalid?test=5"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  EXPECT_EQ(params, nil);
  histogram_tester.ExpectBucketCount(kAppLaunchSource,
                                     AppLaunchSource::EXTERNAL_ACTION, 1);
  histogram_tester.ExpectBucketCount(kExternalActionHistogram,
                                     /*ACTION_INVALID*/ 0, 1);
}

// Tests that the external action scheme does nothing when passed an invalid
// action (long path).
TEST_F(AppStartupParametersTest, ExternalActionSchemeInvalidActionLongPath) {
  base::HistogramTester histogram_tester;
  NSURL* url =
      [NSURL URLWithString:
                 @"googlechromes://ChromeExternalAction/long/path/test?test=5"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  EXPECT_EQ(params, nil);
  histogram_tester.ExpectBucketCount(kAppLaunchSource,
                                     AppLaunchSource::EXTERNAL_ACTION, 1);
  histogram_tester.ExpectBucketCount(kExternalActionHistogram,
                                     /*ACTION_INVALID*/ 0, 1);
}

// Tests that the external action scheme does nothing when passed an invalid
// action (no action passed).
TEST_F(AppStartupParametersTest, ExternalActionSchemeInvalidActionNoAction) {
  base::HistogramTester histogram_tester;
  NSURL* url = [NSURL URLWithString:@"googlechromes://ChromeExternalAction/"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  EXPECT_EQ(params, nil);
  histogram_tester.ExpectBucketCount(kAppLaunchSource,
                                     AppLaunchSource::EXTERNAL_ACTION, 1);
  histogram_tester.ExpectBucketCount(kExternalActionHistogram,
                                     /*ACTION_INVALID*/ 0, 1);
}

// Tests that the external action scheme does nothing when passed an invalid
// action (no path passed).
TEST_F(AppStartupParametersTest, ExternalActionSchemeInvalidActionNoPath) {
  base::HistogramTester histogram_tester;
  NSURL* url = [NSURL URLWithString:@"googlechrome://ChromeExternalAction"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:nil
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  EXPECT_EQ(params, nil);
  histogram_tester.ExpectBucketCount(kAppLaunchSource,
                                     AppLaunchSource::EXTERNAL_ACTION, 1);
  histogram_tester.ExpectBucketCount(kExternalActionHistogram,
                                     /*ACTION_INVALID*/ 0, 1);
}

// Tests that Google One deep links do not open the URL when the feature is
// enabled.
TEST_F(AppStartupParametersTest, GoogleOneDeepLink) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kSupportGoogleOneDeepLink);

  NSURL* url = [NSURL URLWithString:@"https://one.google.com/deeplink"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:@"com.apple.mobilesafari"
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  ASSERT_TRUE(params);
  EXPECT_TRUE([params externalURL].is_empty());
  EXPECT_EQ("https://one.google.com/deeplink", [params completeURL].spec());
  EXPECT_EQ(SHOW_GOOGLE_ONE_SCREEN, [params postOpeningAction]);
}

// Tests that Google One deep links open the URL normally when the feature is
// disabled.
TEST_F(AppStartupParametersTest, GoogleOneDeepLinkDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kSupportGoogleOneDeepLink);

  NSURL* url = [NSURL URLWithString:@"https://one.google.com/deeplink"];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:@"com.apple.mobilesafari"
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  ASSERT_TRUE(params);
  EXPECT_EQ("https://one.google.com/deeplink", [params externalURL].spec());
  EXPECT_EQ("https://one.google.com/deeplink", [params completeURL].spec());
  EXPECT_EQ(NO_ACTION, [params postOpeningAction]);
}

// Tests that IsAppSwitcherAISummarizationTestingExternalURLEnabled returns
// true only when both the feature and switch are enabled.
TEST_F(AppStartupParametersTest,
       AppSwitcherAISummarizationTestingExternalURLEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;

  // 1. Both disabled.
  scoped_feature_list.InitWithFeatures(
      {}, {kPageActionMenu, kAppSwitcherAISummarization});
  EXPECT_FALSE(IsAppSwitcherAISummarizationTestingExternalURLEnabled());

  // 2. Feature enabled, switch not enabled.
  scoped_feature_list.Reset();
  scoped_feature_list.InitWithFeatures(
      {kPageActionMenu, kAppSwitcherAISummarization}, {});
  EXPECT_FALSE(IsAppSwitcherAISummarizationTestingExternalURLEnabled());

  // 3. Both feature and switch enabled.
  base::CommandLine::ForCurrentProcess()->AppendSwitch(
      switches::kEnableAppSwitcherAISummarizationTestingExternalURL);
  EXPECT_TRUE(IsAppSwitcherAISummarizationTestingExternalURLEnabled());

  // 4. Switch enabled, but feature disabled.
  scoped_feature_list.Reset();
  scoped_feature_list.InitWithFeatures(
      {}, {kPageActionMenu, kAppSwitcherAISummarization});
  EXPECT_FALSE(IsAppSwitcherAISummarizationTestingExternalURLEnabled());
}

// Tests that a valid Remote Actor URL successfully parses when the feature flag
// is enabled.
TEST_F(AppStartupParametersTest, RemoteActorURL_Success) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      password_manager::features::kRemoteActorCredentialSharing);

  RemoteActorTestData test_data = CreateRemoteActorTestData(@"chromium");

  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:test_data.url
             sourceApplication:@"com.google.gemini"
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  ASSERT_TRUE(params);
  EXPECT_TRUE([params externalURL].is_empty());
  EXPECT_EQ(REMOTE_ACTOR_CREDENTIAL_SHARING, [params postOpeningAction]);
  ASSERT_TRUE(params.remoteActorRequest.has_value());
  EXPECT_EQ(test_data.expectation.payload, params.remoteActorRequest->payload);
  EXPECT_EQ(test_data.expectation.nonce, params.remoteActorRequest->nonce);
  EXPECT_FALSE(params.remoteActorRequest->request.has_value());
}

// Tests that a Remote Actor URL with a different scheme is also recognized when
// the feature flag is enabled.
TEST_F(AppStartupParametersTest, RemoteActorURL_DifferentScheme) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      password_manager::features::kRemoteActorCredentialSharing);

  RemoteActorTestData test_data = CreateRemoteActorTestData(@"foo");

  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:test_data.url
             sourceApplication:@"com.google.gemini"
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  ASSERT_TRUE(params);
  EXPECT_TRUE([params externalURL].is_empty());
  EXPECT_EQ(REMOTE_ACTOR_CREDENTIAL_SHARING, [params postOpeningAction]);
  ASSERT_TRUE(params.remoteActorRequest.has_value());
  EXPECT_EQ(test_data.expectation.payload, params.remoteActorRequest->payload);
  EXPECT_EQ(test_data.expectation.nonce, params.remoteActorRequest->nonce);
  EXPECT_FALSE(params.remoteActorRequest->request.has_value());
}

// Tests that Remote Actor URLs are ignored when the feature flag is disabled.
TEST_F(AppStartupParametersTest, RemoteActorURL_FeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      password_manager::features::kRemoteActorCredentialSharing);
  base::HistogramTester histogram_tester;

  NSString* url_string = [NSString
      stringWithFormat:@"chromium://%@?%@=dummy_payload&%@=dummy_nonce",
                       kRemoteActorURLHost, kRemoteActorPayloadQueryParam,
                       kRemoteActorNonceQueryParam];
  NSURL* url = [NSURL URLWithString:url_string];

  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:@"com.google.gemini"
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  EXPECT_EQ(nil, params);
  histogram_tester.ExpectTotalCount(kRemoteActorRequestParsingResultHistogram,
                                    0);
}

// Tests that Remote Actor URLs are ignored when only the Search feature flag is
// enabled and the Gemini feature flag is disabled.
TEST_F(AppStartupParametersTest, RemoteActorURL_OnlySearchFeatureEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {password_manager::features::kRemoteActorCredentialSharingSearch},
      {password_manager::features::kRemoteActorCredentialSharing});

  RemoteActorTestData test_data = CreateRemoteActorTestData(@"chromium");

  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:test_data.url
             sourceApplication:@"com.google.gemini"
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  EXPECT_EQ(nil, params);
}

// Tests that Remote Actor URLs with missing payload or nonce return nil.
TEST_F(AppStartupParametersTest, RemoteActorURL_MissingPayloadOrNonce) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      password_manager::features::kRemoteActorCredentialSharing);
  base::HistogramTester histogram_tester;

  NSString* missing_nonce_string = [NSString
      stringWithFormat:@"chromium://%@?%@=some_payload", kRemoteActorURLHost,
                       kRemoteActorPayloadQueryParam];
  NSURL* missing_nonce_url = [NSURL URLWithString:missing_nonce_string];
  ChromeAppStartupParameters* params1 = [ChromeAppStartupParameters
      startupParametersWithURL:missing_nonce_url
             sourceApplication:@"com.google.gemini"
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];
  EXPECT_EQ(nil, params1);

  NSString* missing_payload_string = [NSString
      stringWithFormat:@"chromium://%@?%@=some_nonce", kRemoteActorURLHost,
                       kRemoteActorNonceQueryParam];
  NSURL* missing_payload_url = [NSURL URLWithString:missing_payload_string];
  ChromeAppStartupParameters* params2 = [ChromeAppStartupParameters
      startupParametersWithURL:missing_payload_url
             sourceApplication:@"com.google.gemini"
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];
  EXPECT_EQ(nil, params2);
  histogram_tester.ExpectUniqueSample(
      kRemoteActorRequestParsingResultHistogram,
      IOSRemoteActorRequestParsingResult::kMissingQueryParameters, 2);
}

// Tests that Remote Actor URLs with an un-decryptable payload do not access the
// Keychain synchronously during startup parameter parsing.
TEST_F(AppStartupParametersTest, RemoteActorURL_DefersPayloadDecryption) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      password_manager::features::kRemoteActorCredentialSharing);
  base::HistogramTester histogram_tester;

  NSString* url_string = [NSString
      stringWithFormat:@"chromium://%@?%@=invalid_payload&%@=invalid_nonce",
                       kRemoteActorURLHost, kRemoteActorPayloadQueryParam,
                       kRemoteActorNonceQueryParam];
  NSURL* url = [NSURL URLWithString:url_string];
  ChromeAppStartupParameters* params = [ChromeAppStartupParameters
      startupParametersWithURL:url
             sourceApplication:@"com.google.gemini"
               applicationMode:ApplicationModeForTabOpening::UNDETERMINED
          forceApplicationMode:NO];

  ASSERT_TRUE(params);
  EXPECT_EQ(REMOTE_ACTOR_CREDENTIAL_SHARING, [params postOpeningAction]);
  ASSERT_TRUE(params.remoteActorRequest.has_value());
  EXPECT_EQ("invalid_payload", params.remoteActorRequest->payload);
  EXPECT_EQ("invalid_nonce", params.remoteActorRequest->nonce);
  EXPECT_FALSE(params.remoteActorRequest->request.has_value());
  histogram_tester.ExpectTotalCount(kRemoteActorRequestParsingResultHistogram,
                                    0);
}

// Tests that `SaveFieldTrialValuesForGroupApp()` sets all Remote Actor
// capabilities to `@YES` when the features are enabled.
TEST_F(AppStartupParametersTest, SaveFieldTrialValues_RemoteActorEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {password_manager::features::kRemoteActorCredentialSharing,
       password_manager::features::
           kRemoteActorCredentialSharingSaveNewCredential,
       password_manager::features::
           kRemoteActorCredentialSharingUploadNewCredential,
       password_manager::features::
           kRemoteActorCredentialSharingAlreadyConsented},
      {});

  SaveFieldTrialValuesForGroupApp();

  NSUserDefaults* defaults = app_group::GetCommonGroupUserDefaults();
  NSDictionary* capabilities =
      [defaults dictionaryForKey:app_group::kChromeCapabilitiesPreference];
  EXPECT_NSEQ(
      @YES,
      capabilities
          [app_group::kChromeSupportsRemoteActorCredentialSharingCapability]);
  EXPECT_NSEQ(
      @YES,
      capabilities
          [app_group::
               kChromeSupportsRemoteActorCredentialSharingSaveNewCredentialCapability]);
  EXPECT_NSEQ(
      @YES,
      capabilities
          [app_group::
               kChromeSupportsRemoteActorCredentialSharingUploadNewCredentialCapability]);
  EXPECT_NSEQ(
      @YES,
      capabilities
          [app_group::
               kChromeSupportsRemoteActorCredentialSharingAlreadyConsentedCapability]);
}

// Tests that `SaveFieldTrialValuesForGroupApp()` sets all Remote Actor
// capabilities to `@NO` when the master feature is disabled, even if
// sub-features are enabled.
TEST_F(AppStartupParametersTest, SaveFieldTrialValues_RemoteActorDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {password_manager::features::
           kRemoteActorCredentialSharingSaveNewCredential,
       password_manager::features::
           kRemoteActorCredentialSharingUploadNewCredential,
       password_manager::features::
           kRemoteActorCredentialSharingAlreadyConsented},
      {password_manager::features::kRemoteActorCredentialSharing});

  // Pre-populate defaults to verify stale `@YES` values are overwritten with
  // `@NO` when the feature is disabled.
  NSUserDefaults* defaults = app_group::GetCommonGroupUserDefaults();
  [defaults setObject:@{
    app_group::kChromeSupportsRemoteActorCredentialSharingCapability : @YES,
    app_group::
    kChromeSupportsRemoteActorCredentialSharingSaveNewCredentialCapability :
        @YES,
    app_group::
    kChromeSupportsRemoteActorCredentialSharingUploadNewCredentialCapability :
        @YES,
    app_group::
    kChromeSupportsRemoteActorCredentialSharingAlreadyConsentedCapability :
        @YES,
  }
               forKey:app_group::kChromeCapabilitiesPreference];

  SaveFieldTrialValuesForGroupApp();

  NSDictionary* capabilities =
      [defaults dictionaryForKey:app_group::kChromeCapabilitiesPreference];
  EXPECT_NSEQ(
      @NO,
      capabilities
          [app_group::kChromeSupportsRemoteActorCredentialSharingCapability]);
  EXPECT_NSEQ(
      @NO,
      capabilities
          [app_group::
               kChromeSupportsRemoteActorCredentialSharingSaveNewCredentialCapability]);
  EXPECT_NSEQ(
      @NO,
      capabilities
          [app_group::
               kChromeSupportsRemoteActorCredentialSharingUploadNewCredentialCapability]);
  EXPECT_NSEQ(
      @NO,
      capabilities
          [app_group::
               kChromeSupportsRemoteActorCredentialSharingAlreadyConsentedCapability]);
}

// Tests that `SaveFieldTrialValuesForGroupApp()` sets all Remote Actor
// capabilities to `@NO` when only the Search feature is enabled and the Gemini
// feature is disabled.
TEST_F(AppStartupParametersTest,
       SaveFieldTrialValues_RemoteActorOnlySearchFeatureEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {password_manager::features::kRemoteActorCredentialSharingSearch,
       password_manager::features::
           kRemoteActorCredentialSharingSaveNewCredential,
       password_manager::features::
           kRemoteActorCredentialSharingUploadNewCredential,
       password_manager::features::
           kRemoteActorCredentialSharingAlreadyConsented},
      {password_manager::features::kRemoteActorCredentialSharing});

  SaveFieldTrialValuesForGroupApp();

  NSUserDefaults* defaults = app_group::GetCommonGroupUserDefaults();
  NSDictionary* capabilities =
      [defaults dictionaryForKey:app_group::kChromeCapabilitiesPreference];
  EXPECT_NE(nil, capabilities);
  EXPECT_NSEQ(
      @NO,
      capabilities
          [app_group::kChromeSupportsRemoteActorCredentialSharingCapability]);
  EXPECT_NSEQ(
      @NO,
      capabilities
          [app_group::
               kChromeSupportsRemoteActorCredentialSharingSaveNewCredentialCapability]);
  EXPECT_NSEQ(
      @NO,
      capabilities
          [app_group::
               kChromeSupportsRemoteActorCredentialSharingUploadNewCredentialCapability]);
  EXPECT_NSEQ(
      @NO,
      capabilities
          [app_group::
               kChromeSupportsRemoteActorCredentialSharingAlreadyConsentedCapability]);
}

// Tests that disabling `kRemoteActorCredentialSharingSaveNewCredential` sets
// both SaveNewCredential and UploadNewCredential capabilities to `@NO` while
// keeping Sharing and AlreadyConsented `@YES`.
TEST_F(AppStartupParametersTest,
       SaveFieldTrialValues_RemoteActorSaveNewCredentialDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {password_manager::features::kRemoteActorCredentialSharing,
       password_manager::features::
           kRemoteActorCredentialSharingUploadNewCredential,
       password_manager::features::
           kRemoteActorCredentialSharingAlreadyConsented},
      {password_manager::features::
           kRemoteActorCredentialSharingSaveNewCredential});

  SaveFieldTrialValuesForGroupApp();

  NSUserDefaults* defaults = app_group::GetCommonGroupUserDefaults();
  NSDictionary* capabilities =
      [defaults dictionaryForKey:app_group::kChromeCapabilitiesPreference];
  EXPECT_NSEQ(
      @YES,
      capabilities
          [app_group::kChromeSupportsRemoteActorCredentialSharingCapability]);
  EXPECT_NSEQ(
      @NO,
      capabilities
          [app_group::
               kChromeSupportsRemoteActorCredentialSharingSaveNewCredentialCapability]);
  EXPECT_NSEQ(
      @NO,
      capabilities
          [app_group::
               kChromeSupportsRemoteActorCredentialSharingUploadNewCredentialCapability]);
  EXPECT_NSEQ(
      @YES,
      capabilities
          [app_group::
               kChromeSupportsRemoteActorCredentialSharingAlreadyConsentedCapability]);
}

// Tests that disabling `kRemoteActorCredentialSharingUploadNewCredential` sets
// only the UploadNewCredential capability to `@NO`.
TEST_F(AppStartupParametersTest,
       SaveFieldTrialValues_RemoteActorUploadNewCredentialDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {password_manager::features::kRemoteActorCredentialSharing,
       password_manager::features::
           kRemoteActorCredentialSharingSaveNewCredential,
       password_manager::features::
           kRemoteActorCredentialSharingAlreadyConsented},
      {password_manager::features::
           kRemoteActorCredentialSharingUploadNewCredential});

  SaveFieldTrialValuesForGroupApp();

  NSUserDefaults* defaults = app_group::GetCommonGroupUserDefaults();
  NSDictionary* capabilities =
      [defaults dictionaryForKey:app_group::kChromeCapabilitiesPreference];
  EXPECT_NSEQ(
      @YES,
      capabilities
          [app_group::kChromeSupportsRemoteActorCredentialSharingCapability]);
  EXPECT_NSEQ(
      @YES,
      capabilities
          [app_group::
               kChromeSupportsRemoteActorCredentialSharingSaveNewCredentialCapability]);
  EXPECT_NSEQ(
      @NO,
      capabilities
          [app_group::
               kChromeSupportsRemoteActorCredentialSharingUploadNewCredentialCapability]);
  EXPECT_NSEQ(
      @YES,
      capabilities
          [app_group::
               kChromeSupportsRemoteActorCredentialSharingAlreadyConsentedCapability]);
}

// Tests that disabling `kRemoteActorCredentialSharingAlreadyConsented` sets
// only the AlreadyConsented capability to `@NO`.
TEST_F(AppStartupParametersTest,
       SaveFieldTrialValues_RemoteActorAlreadyConsentedDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {password_manager::features::kRemoteActorCredentialSharing,
       password_manager::features::
           kRemoteActorCredentialSharingSaveNewCredential,
       password_manager::features::
           kRemoteActorCredentialSharingUploadNewCredential},
      {password_manager::features::
           kRemoteActorCredentialSharingAlreadyConsented});

  SaveFieldTrialValuesForGroupApp();

  NSUserDefaults* defaults = app_group::GetCommonGroupUserDefaults();
  NSDictionary* capabilities =
      [defaults dictionaryForKey:app_group::kChromeCapabilitiesPreference];
  EXPECT_NSEQ(
      @YES,
      capabilities
          [app_group::kChromeSupportsRemoteActorCredentialSharingCapability]);
  EXPECT_NSEQ(
      @YES,
      capabilities
          [app_group::
               kChromeSupportsRemoteActorCredentialSharingSaveNewCredentialCapability]);
  EXPECT_NSEQ(
      @YES,
      capabilities
          [app_group::
               kChromeSupportsRemoteActorCredentialSharingUploadNewCredentialCapability]);
  EXPECT_NSEQ(
      @NO,
      capabilities
          [app_group::
               kChromeSupportsRemoteActorCredentialSharingAlreadyConsentedCapability]);
}

}  // namespace
