// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"

#import <Foundation/Foundation.h>
#import <WebKit/WebKit.h>

#import <algorithm>

#import "base/apple/foundation_util.h"
#import "base/apple/scoped_objc_class_swizzler.h"
#import "base/format_macros.h"
#import "base/json/json_reader.h"
#import "base/logging.h"
#import "base/numerics/angle_conversions.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/time/time.h"
#import "components/omnibox/browser/omnibox_pref_names.h"
#import "ios/chrome/browser/reader_mode/test/reader_mode_app_interface.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey_app_interface.h"
#import "ios/chrome/test/earl_grey/chrome_matchers.h"
#import "ios/chrome/test/earl_grey/chrome_test_case_app_interface.h"
#import "ios/chrome/test/scoped_eg_synchronization_disabler.h"
#import "ios/testing/earl_grey/app_launch_configuration.h"
#import "ios/testing/earl_grey/app_launch_manager.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "ios/testing/earl_grey/system_alert_handler.h"
#import "ios/testing/nserror_util.h"
#import "ios/web/public/test/element_selector.h"
#import "net/base/apple/url_conversions.h"
#import "ui/base/device_form_factor.h"

#if !defined(__IPHONE_27_3) || __IPHONE_OS_VERSION_MAX_ALLOWED < __IPHONE_27_3
// Forward-declare the Xcode 27.3 `XCUIHinge` interface so binaries compiled
// with older Xcode SDKs can still drive the hinge when run under Xcode 27.3+.
@protocol CRBXCUIHinge <NSObject>
@property(nonatomic) CGFloat angle;
@end

@interface XCUIDevice (DuoHingeForwardDeclaration)
@property(readonly, strong) id<CRBXCUIHinge> hinge API_AVAILABLE(ios(27.3));
@end
#endif

using base::test::ios::kWaitForActionTimeout;
using base::test::ios::kWaitForJSCompletionTimeout;
using base::test::ios::kWaitForPageLoadTimeout;
using base::test::ios::kWaitForUIElementTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;
using chrome_test_util::ActivityViewHeader;
using chrome_test_util::CopyLinkButton;
using chrome_test_util::OpenLinkInIncognitoButton;
using chrome_test_util::OpenLinkInNewTabButton;
using chrome_test_util::OpenLinkInNewWindowButton;
using chrome_test_util::ShareButton;

namespace {

// Tracks the root window matcher set via
// `[EarlGrey setRootMatcherForSubsequentInteractions:]`.
id<GREYMatcher> g_root_window_matcher = nil;

// Default polling interval for `GREYCondition` waits, avoiding
// `GREYCondition`'s 0.5s default sleep when `pollInterval` is omitted.
constexpr base::TimeDelta kDefaultPollInterval = base::Milliseconds(100);

// Waits up to `timeout` for a condition prepared by a
// `ChromeEarlGreyAppInterface` `prepareConditionFor...` call. If
// `condition_prepared` is NO, the condition was already satisfied and this
// returns immediately (1 EDO call, 0ms delay). Otherwise, starts the
// app-side 10ms timer and waits for it to signal completion (0 EDO polling
// traffic), cancelling the timer if the wait times out.
bool WaitForAppInterfaceCondition(base::TimeDelta timeout,
                                  BOOL condition_prepared) {
  if (!condition_prepared) {
    return true;
  }
  __block BOOL finished = NO;
  [ChromeEarlGreyAppInterface startPendingWaitWithCompletion:^{
    finished = YES;
  }];
  bool success = WaitUntilConditionOrTimeout(timeout, ^bool {
    return finished;
  });
  if (!success) {
    [ChromeEarlGreyAppInterface cancelPendingWait];
  }
  return success;
}

// Polls in-app until the UI element matching `matcher` satisfies
// `assertion_matcher` within `timeout`.
bool WaitForUIElementWithMatcher(id<GREYMatcher> matcher,
                                 id<GREYMatcher> assertion_matcher,
                                 base::TimeDelta timeout) {
  return WaitForAppInterfaceCondition(
      timeout, [ChromeEarlGreyAppInterface
                   prepareConditionForUIElementWithMatcher:matcher
                                               rootMatcher:g_root_window_matcher
                                          assertionMatcher:assertion_matcher]);
}

constexpr base::TimeDelta kDuoTransitionTimeout = base::Seconds(10);
constexpr base::TimeDelta kDuoTransitionSettleDuration =
    base::Milliseconds(250);

bool WaitForDuoTransitionToSettle(BOOL (^is_settled)()) {
  __block base::TimeTicks settled_since;
  return WaitUntilConditionOrTimeout(kDuoTransitionTimeout, ^bool {
    if (!is_settled()) {
      settled_since = base::TimeTicks();
      return false;
    }
    if (settled_since.is_null()) {
      settled_since = base::TimeTicks::Now();
      return false;
    }
    return (base::TimeTicks::Now() - settled_since) >=
           kDuoTransitionSettleDuration;
  });
}

// Maps a UIHingeStatus posture bucket to its representative simulator hinge
// angle in degrees.
API_AVAILABLE(ios(27.1))
double SimulatedDuoHingeAngleForStatus(UIHingeStatus status) {
  switch (status) {
    case UIHingeStatusClosed:
    case UIHingeStatusUnknown:
      return 0.0;
    case UIHingeStatusPartiallyOpen:
      return 130.0;
    case UIHingeStatusFullyOpen:
      return 180.0;
  }
}

// Sets the Duo hinge angle via `XCUIDevice.hinge` when both the Xcode runner
// and simulator runtime (iOS 27.3+) support it. Returns true if dispatched.
bool TrySetNativeDuoHingeAngle(double angle_in_degrees) {
  if (@available(iOS 27.3, *)) {
    XCUIDevice* device = XCUIDevice.sharedDevice;
    if ([device respondsToSelector:@selector(hinge)]) {
      auto hinge = device.hinge;
      if (hinge != nil) {
        hinge.angle = base::DegToRad(angle_in_degrees);
        return true;
      }
    }
  }
  return false;
}

// Returns true when both the Xcode runner (`XCUIHinge`) and the simulator
// runtime (`iOS 27.3+ testmanagerd`) support native foldable XCUITest APIs.
bool SupportsNativeDuoXCUITestAPIs() {
  if (@available(iOS 27.3, *)) {
    XCUIDevice* device = XCUIDevice.sharedDevice;
    return [device respondsToSelector:@selector(hinge)] && device.hinge != nil;
  }
  return false;
}

// Accessibility ID of the Activity menu.
NSString* const kActivityMenuIdentifier = @"ActivityListView";

// Accessibility ID of the system region behind a popover that dismisses it
// when tapped.
NSString* const kPopoverDismissRegionIdentifier = @"PopoverDismissRegion";

// Accessibility ID of the out-of-process Activity View content.
NSString* const kShareSheetContainerIdentifier =
    @"ShareSheet.RemoteContainerView";

NSString* const kWaitForPageToStartLoadingError = @"Page did not start to load";
NSString* const kWaitForPageToFinishLoadingError =
    @"Page did not finish loading";
NSString* const kHistoryError = @"Error occurred during history verification.";

// Helper class to allow EarlGrey to match elements with isAccessible=N.
class ScopedMatchNonAccessibilityElements {
 public:
  ScopedMatchNonAccessibilityElements() {
    original_value_ = GREY_CONFIG_BOOL(kGREYConfigKeyIgnoreIsAccessible);
    [[GREYConfiguration sharedConfiguration]
            setValue:@YES
        forConfigKey:kGREYConfigKeyIgnoreIsAccessible];
  }

  ~ScopedMatchNonAccessibilityElements() {
    [[GREYConfiguration sharedConfiguration]
            setValue:[NSNumber numberWithBool:original_value_]
        forConfigKey:kGREYConfigKeyIgnoreIsAccessible];
  }

 private:
  BOOL original_value_;
};

// Dismisses the Activity View popover by tapping outside of it through
// XCUITest, and waits for it to disappear. Returns false if the Activity View
// is not presented as a popover.
bool TapOutsideActivityViewPopover(XCUIApplication* application)
    API_AVAILABLE(ios(26)) {
  XCUIElement* dismiss_region =
      application.otherElements[kPopoverDismissRegionIdentifier].firstMatch;
  XCUIElement* share_sheet =
      application.otherElements[kShareSheetContainerIdentifier].firstMatch;
  if (!dismiss_region.exists || !share_sheet.exists) {
    return false;
  }

  // Since iOS 26, the Activity View can be an anchored popover whose position
  // depends on the device, so the window center may be covered by it (e.g. on
  // iPad Pro 13-inch, the popover anchored to an entry of a form sheet ends
  // just below the window center). The EarlGrey tap on the window also
  // intermittently failed to dismiss the popover on iOS 27, so tap through
  // XCUITest outside of the popover instead. EarlGrey's
  // `-closeActivitySheetWithError:` is not used, because it taps the center of
  // the dismiss region, which may also be covered by the popover, and fails
  // when several dismiss regions are present. The first matching dismiss region
  // may belong to another presentation and extend beyond the screen (e.g. the
  // form sheet dimming view in Recent Tabs on iPad), so only its on-screen part
  // is considered.
  CGRect visible_region =
      CGRectIntersection(dismiss_region.frame, application.frame);
  CGPoint tap_point = chrome_test_util::PointInRegionOutsideOfRect(
      visible_region, share_sheet.frame);
  XCUICoordinate* screen_origin =
      [application coordinateWithNormalizedOffset:CGVectorMake(0, 0)];
  [[screen_origin coordinateWithOffset:CGVectorMake(tap_point.x, tap_point.y)]
      tap];
  GREYAssertTrue(
      [share_sheet
          waitForNonExistenceWithTimeout:kWaitForUIElementTimeout.InSecondsF()],
      @"The Activity View popover was not dismissed");
  return true;
}

}  // namespace

namespace chrome_test_util {
UIWindow* GetAnyKeyWindow() {
  // Only one or zero foreground scene should be available if this is called.
  NSSet<UIScene*>* scenes =
      [GREY_REMOTE_CLASS_IN_APP(UIApplication) sharedApplication]
          .connectedScenes;
  int foregroundScenes = 0;
  for (UIScene* scene in scenes) {
    if (scene.activationState == UISceneActivationStateForegroundInactive ||
        scene.activationState == UISceneActivationStateForegroundActive) {
      foregroundScenes++;
    }
  }
  DCHECK(foregroundScenes <= 1);

  return [ChromeEarlGreyAppInterface keyWindow];
}

void GREYAssertErrorNil(NSError* error) {
  GREYAssertNil(error, error.description);
}

void GREYAssertErrorNil(NSError* error, NSString* format, ...) {
  va_list args;
  va_start(args, format);
  NSString* message = [[NSString alloc] initWithFormat:format arguments:args];
  va_end(args);
  GREYAssertNil(error, @"%@\n%@", message, error.description);
}

CGPoint PointInRegionOutsideOfRect(CGRect region, CGRect excluded) {
  excluded = CGRectIntersection(region, excluded);
  if (CGRectIsNull(excluded) || CGRectIsEmpty(excluded)) {
    return CGPointMake(CGRectGetMidX(region), CGRectGetMidY(region));
  }
  CGFloat space_above = CGRectGetMinY(excluded) - CGRectGetMinY(region);
  CGFloat space_below = CGRectGetMaxY(region) - CGRectGetMaxY(excluded);
  CGFloat space_left = CGRectGetMinX(excluded) - CGRectGetMinX(region);
  CGFloat space_right = CGRectGetMaxX(region) - CGRectGetMaxX(excluded);
  CGFloat max_space =
      std::max({space_above, space_below, space_left, space_right});
  if (max_space == space_above) {
    return CGPointMake(CGRectGetMidX(region),
                       CGRectGetMinY(region) + space_above / 2);
  }
  if (max_space == space_below) {
    return CGPointMake(CGRectGetMidX(region),
                       CGRectGetMaxY(excluded) + space_below / 2);
  }
  if (max_space == space_left) {
    return CGPointMake(CGRectGetMinX(region) + space_left / 2,
                       CGRectGetMidY(region));
  }
  return CGPointMake(CGRectGetMaxX(excluded) + space_right / 2,
                     CGRectGetMidY(region));
}
}  // namespace chrome_test_util

// Intercepts `-[EarlGreyImpl setRootMatcherForSubsequentInteractions:]` so
// `ChromeEarlGrey`'s in-app UI waits use the same root window matcher as
// `EarlGrey`.
// TODO(crbug.com/576674495): Remove once `EarlGreyImpl` exposes a getter for
// its root window matcher.
@implementation EarlGreyImpl (ChromeEarlGreyRootMatcher)

+ (void)load {
  static dispatch_once_t once_token;
  dispatch_once(&once_token, ^{
    method_exchangeImplementations(
        class_getInstanceMethod(
            self, @selector(setRootMatcherForSubsequentInteractions:)),
        class_getInstanceMethod(
            self, @selector(cr_setRootMatcherForSubsequentInteractions:)));
  });
}

- (void)cr_setRootMatcherForSubsequentInteractions:
    (id<GREYMatcher>)rootWindowMatcher {
  g_root_window_matcher = rootWindowMatcher;
  [self cr_setRootMatcherForSubsequentInteractions:rootWindowMatcher];
}

@end

id<GREYAction> grey_longPressWithDuration(base::TimeDelta duration) {
  return grey_longPressWithDuration(duration.InSecondsF());
}

@implementation ChromeEarlGreyImpl

#pragma mark - Test Utilities

- (void)waitForMatcher:(id<GREYMatcher>)matcher {
  NSString* errorString =
      [NSString stringWithFormat:@"Waiting for matcher %@ failed.", matcher];
  EG_TEST_HELPER_ASSERT_TRUE(
      WaitForUIElementWithMatcher(matcher, grey_notNil(),
                                  kWaitForUIElementTimeout),
      errorString);
}

- (BOOL)isMatcherSufficientlyVisible:(id<GREYMatcher>)matcher {
  NSError* error = nil;
  [[EarlGrey selectElementWithMatcher:matcher]
      assertWithMatcher:grey_sufficientlyVisible()
                  error:&error];
  return error == nil;
}

#pragma mark - Device Utilities

- (BOOL)isIPadIdiom {
  return ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_TABLET;
}

- (BOOL)isIPhoneIdiom {
  return ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_PHONE;
}

- (BOOL)isRTL {
  return [ChromeEarlGreyAppInterface isRTL];
}

- (NSString*)stopStartupTracing {
  return [ChromeEarlGreyAppInterface stopStartupTracing];
}

- (BOOL)startManualTracing {
  return [ChromeEarlGreyAppInterface startManualTracing];
}

- (BOOL)startManualTracingWithCategoryFilter:(NSString*)categoryFilter {
  return [ChromeEarlGreyAppInterface
      startManualTracingWithCategoryFilter:categoryFilter];
}

- (NSString*)stopManualTracing {
  return [ChromeEarlGreyAppInterface stopManualTracing];
}

- (BOOL)isTraceFileReadyAtPath:(NSString*)filePath {
  return [ChromeEarlGreyAppInterface isTraceFileReadyAtPath:filePath];
}

- (NSData*)traceDataForPath:(NSString*)filePath {
  return [ChromeEarlGreyAppInterface traceDataForPath:filePath];
}

- (BOOL)removeTraceFileAtPath:(NSString*)filePath {
  return [ChromeEarlGreyAppInterface removeTraceFileAtPath:filePath];
}

- (BOOL)isCompactWidth {
  UIUserInterfaceSizeClass horizontalSpace =
      [[chrome_test_util::GetAnyKeyWindow() traitCollection]
          horizontalSizeClass];
  return horizontalSpace == UIUserInterfaceSizeClassCompact;
}

- (BOOL)isCompactHeight {
  UIUserInterfaceSizeClass verticalSpace =
      [[chrome_test_util::GetAnyKeyWindow() traitCollection] verticalSizeClass];
  return verticalSpace == UIUserInterfaceSizeClassCompact;
}

- (BOOL)isSplitToolbarMode {
  return [self isCompactWidth] && ![self isCompactHeight];
}

- (BOOL)isRegularXRegularSizeClass {
  UITraitCollection* traitCollection =
      [chrome_test_util::GetAnyKeyWindow() traitCollection];
  return traitCollection.verticalSizeClass == UIUserInterfaceSizeClassRegular &&
         traitCollection.horizontalSizeClass == UIUserInterfaceSizeClassRegular;
}

- (BOOL)isWindowedMode {
  return [ChromeEarlGreyAppInterface isWindowedMode];
}

- (void)primesStopLogging {
  [ChromeEarlGreyAppInterface primesStopLogging];
}

- (void)primesTakeMemorySnapshot:(NSString*)eventName {
  [ChromeEarlGreyAppInterface primesTakeMemorySnapshot:eventName];
}

- (BOOL)isBottomOmniboxAvailable {
  return self.isIPhoneIdiom;
}

- (BOOL)isPinnedTabsEnabled {
  return [ChromeEarlGreyAppInterface isPinnedTabsEnabled];
}

- (BOOL)isCurrentLayoutBottomOmnibox {
  return [ChromeEarlGreyAppInterface isCurrentLayoutBottomOmnibox];
}

- (BOOL)isPageActionMenuEnabled {
  return [ChromeEarlGreyAppInterface isPageActionMenuEnabled];
}

- (UIInterfaceOrientation)interfaceOrientation {
  return [ChromeEarlGreyAppInterface interfaceOrientation];
}

- (BOOL)isDuoSimulator {
  return [ChromeEarlGreyAppInterface isDuoSimulator];
}

- (BOOL)isDuoFoldedLayout {
  return [ChromeEarlGreyAppInterface isDuoFoldedLayout];
}

- (void)setSimulatedDuoHingeStatus:(UIHingeStatus)hingeStatus {
  double angleInDegrees = SimulatedDuoHingeAngleForStatus(hingeStatus);
  if (![ChromeEarlGreyAppInterface
          prepareForSimulatedDuoHingeAngle:angleInDegrees]) {
    return;
  }
  if (!TrySetNativeDuoHingeAngle(angleInDegrees)) {
    NSString* dispatchDescription = [NSString
        stringWithFormat:@"Failed to dispatch Duo hinge angle %f degrees.",
                         angleInDegrees];
    EG_TEST_HELPER_ASSERT_TRUE(
        [ChromeEarlGreyAppInterface
            dispatchSimulatedDuoHingeAngle:angleInDegrees],
        dispatchDescription);
  }
  NSString* settleDescription = [NSString
      stringWithFormat:@"Failed to settle Duo hinge posture at %f degrees.",
                       angleInDegrees];
  bool settled = WaitForDuoTransitionToSettle(^BOOL {
    return [ChromeEarlGreyAppInterface
        isSimulatedDuoHingePostureSettled:angleInDegrees];
  });
  EG_TEST_HELPER_ASSERT_TRUE(settled, settleDescription);
}

- (void)unfoldDuoIfNeeded {
  if (![self isDuoSimulator]) {
    return;
  }
  if (@available(iOS 27.1, *)) {
    [self setSimulatedDuoHingeStatus:UIHingeStatusFullyOpen];
  }
}

- (void)setSimulatedDuoOrientation:(UIDeviceOrientation)orientation {
  if ([ChromeEarlGreyAppInterface
          isSimulatedDuoOrientationSettled:orientation]) {
    return;
  }
  if (SupportsNativeDuoXCUITestAPIs()) {
    XCUIDevice.sharedDevice.orientation = orientation;
  } else {
    NSString* dispatchDescription =
        [NSString stringWithFormat:@"Failed to dispatch Duo orientation %ld.",
                                   static_cast<long>(orientation)];
    EG_TEST_HELPER_ASSERT_TRUE([ChromeEarlGreyAppInterface
                                   dispatchSimulatedDuoOrientation:orientation],
                               dispatchDescription);
  }
  NSString* settleDescription =
      [NSString stringWithFormat:@"Failed to settle Duo orientation to %ld.",
                                 static_cast<long>(orientation)];
  bool settled = WaitForDuoTransitionToSettle(^BOOL {
    return [ChromeEarlGreyAppInterface
        isSimulatedDuoOrientationSettled:orientation];
  });
  EG_TEST_HELPER_ASSERT_TRUE(settled, settleDescription);
}

#pragma mark - Profile Utilities (EG2)

- (NSString*)currentProfileName {
  return [ChromeEarlGreyAppInterface currentProfileName];
}

- (NSString*)personalProfileName {
  return [ChromeEarlGreyAppInterface personalProfileName];
}

- (void)waitForCurrentProfileName:(NSString*)profileName {
  bool success = WaitForAppInterfaceCondition(
      base::test::ios::kWaitForActionTimeout,
      [ChromeEarlGreyAppInterface
          prepareConditionForCurrentProfileName:profileName]);
  NSString* errorString =
      [NSString stringWithFormat:
                    @"Timed out waiting for current profile name to become %@",
                    profileName];
  EG_TEST_HELPER_ASSERT_TRUE(success, errorString);
}

#pragma mark - History Utilities (EG2)

- (void)clearBrowsingHistory {
  EG_TEST_HELPER_ASSERT_NO_ERROR(
      [ChromeEarlGreyAppInterface clearBrowsingHistory]);

  // After clearing browsing history via code, wait for the UI to be done
  // with any updates. This includes icons from the new tab page being removed.
  GREYWaitForAppToIdle(@"App failed to idle");
}

- (void)killWebKitNetworkProcess {
  [ChromeEarlGreyAppInterface killWebKitNetworkProcess];
}

- (NSInteger)browsingHistoryEntryCount {
  NSError* error = nil;
  NSInteger result =
      [ChromeEarlGreyAppInterface browsingHistoryEntryCountWithError:&error];
  EG_TEST_HELPER_ASSERT_NO_ERROR(error);
  return result;
}

- (NSInteger)navigationBackListItemsCount {
  return [ChromeEarlGreyAppInterface navigationBackListItemsCount];
}

- (void)removeBrowsingCache {
  EG_TEST_HELPER_ASSERT_NO_ERROR(
      [ChromeEarlGreyAppInterface removeBrowsingCache]);
}

- (void)saveSessionImmediately {
  [ChromeEarlGreyAppInterface saveSessionImmediately];
}

#pragma mark - Navigation Utilities (EG2)

- (void)goBack {
  [ChromeEarlGreyAppInterface startGoingBack];

  [self waitForPageToFinishLoading];
}

- (void)startGoingForward {
  [ChromeEarlGreyAppInterface startGoingForward];
}

- (void)goForward {
  [ChromeEarlGreyAppInterface startGoingForward];
  [self waitForPageToFinishLoading];
}

- (void)reload {
  [self reloadAndWaitForCompletion:YES];
}

- (void)reloadAndWaitForCompletion:(BOOL)wait {
  [ChromeEarlGreyAppInterface startReloading];
  if (wait) {
    [self waitForPageToFinishLoading];
  }
}

- (void)dismissSettings {
  [ChromeEarlGreyAppInterface dismissSettings];
}

#pragma mark - Tab Utilities (EG2)

- (void)selectTabAtIndex:(NSUInteger)index {
  [ChromeEarlGreyAppInterface selectTabAtIndex:index];
  // Tab changes are initiated through `WebStateList`. Need to wait its
  // obeservers to complete UI changes at app.
  GREYWaitForAppToIdle(@"App failed to idle");
}

- (BOOL)isIncognitoMode {
  return [ChromeEarlGreyAppInterface isIncognitoMode];
}

- (void)closeTabAtIndex:(NSUInteger)index {
  [ChromeEarlGreyAppInterface closeTabAtIndex:index];
  // Tab changes are initiated through `WebStateList`. Need to wait its
  // obeservers to complete UI changes at app.
  GREYWaitForAppToIdle(@"App failed to idle");
}

- (NSUInteger)mainTabCount {
  return [ChromeEarlGreyAppInterface mainTabCount];
}

- (NSUInteger)inactiveTabCount {
  return [ChromeEarlGreyAppInterface inactiveTabCount];
}

- (NSUInteger)incognitoTabCount {
  return [ChromeEarlGreyAppInterface incognitoTabCount];
}

- (NSInteger)realizedWebStatesCount {
  return [ChromeEarlGreyAppInterface realizedWebStatesCount];
}

- (NSUInteger)evictedMainTabCount {
  return [ChromeEarlGreyAppInterface evictedMainTabCount];
}

- (void)evictOtherBrowserTabs {
  [ChromeEarlGreyAppInterface evictOtherBrowserTabs];
}

- (void)simulateTabsBackgrounding {
  EG_TEST_HELPER_ASSERT_NO_ERROR(
      [ChromeEarlGreyAppInterface simulateTabsBackgrounding]);
}

- (void)setCurrentTabsToBeColdStartTabs {
  EG_TEST_HELPER_ASSERT_NO_ERROR(
      [ChromeEarlGreyAppInterface setCurrentTabsToBeColdStartTabs]);
}

- (void)resetTabUsageRecorder {
  EG_TEST_HELPER_ASSERT_NO_ERROR(
      [ChromeEarlGreyAppInterface resetTabUsageRecorder]);
}

- (void)openNewTab {
  [ChromeEarlGreyAppInterface openNewTab];
  [self waitForPageToFinishLoading];
  GREYWaitForAppToIdle(@"App failed to idle");
}

- (void)simulateExternalAppURLOpeningWithURL:(NSURL*)url {
  [ChromeEarlGreyAppInterface simulateExternalAppURLOpeningWithURL:url];
}

- (void)simulateExternalAppURLOpeningAndWaitUntilOpenedWithGURL:(GURL)url {
  [ChromeEarlGreyAppInterface
      simulateExternalAppURLOpeningWithURL:net::NSURLWithGURL(url)];
  // Wait until the navigation is finished.
  NSString* spec = base::SysUTF8ToNSString(url.spec());
  bool pageLoaded = WaitForAppInterfaceCondition(
      kWaitForPageLoadTimeout,
      [ChromeEarlGreyAppInterface prepareConditionForWebStateVisibleURL:spec]);
  EG_TEST_HELPER_ASSERT_TRUE(pageLoaded, kWaitForPageToStartLoadingError);
  // Wait until the page is loaded.
  [self waitForPageToFinishLoading];
  GREYWaitForAppToIdle(@"App failed to idle");
}

- (void)closeCurrentTab {
  [ChromeEarlGreyAppInterface closeCurrentTab];
  GREYWaitForAppToIdle(@"App failed to idle");
}

- (void)pinCurrentTab {
  [ChromeEarlGreyAppInterface pinCurrentTab];
  GREYWaitForAppToIdle(@"App failed to idle");
}

- (void)openNewIncognitoTab {
  [ChromeEarlGreyAppInterface openNewIncognitoTab];
  [self waitForPageToFinishLoading];
  GREYWaitForAppToIdle(@"App failed to idle");
}

- (void)closeAllTabsInCurrentMode {
  [ChromeEarlGreyAppInterface closeAllTabsInCurrentMode];
  GREYWaitForAppToIdle(@"App failed to idle");
}

- (void)closeAllNormalTabs {
  EG_TEST_HELPER_ASSERT_NO_ERROR(
      [ChromeEarlGreyAppInterface closeAllNormalTabs]);
  GREYWaitForAppToIdle(@"App failed to idle");
}

- (void)closeAllIncognitoTabs {
  EG_TEST_HELPER_ASSERT_NO_ERROR(
      [ChromeEarlGreyAppInterface closeAllIncognitoTabs]);
  GREYWaitForAppToIdle(@"App failed to idle");
}

- (void)closeAllTabs {
  [ChromeEarlGreyAppInterface closeAllTabs];
  // Tab changes are initiated through `WebStateList`. Need to wait its
  // obeservers to complete UI changes at app.
  GREYWaitForAppToIdle(@"App failed to idle");
}

- (NSError*)waitForPageToFinishLoadingWithTimeout:(base::TimeDelta)timeout {
  bool finishedLoading = WaitForAppInterfaceCondition(
      timeout,
      [ChromeEarlGreyAppInterface prepareConditionForPageToFinishLoading]);

  if (!finishedLoading) {
    return testing::NSErrorWithLocalizedDescription(
        kWaitForPageToFinishLoadingError);
  }
  return nil;
}

- (void)waitForPageToFinishLoading {
  EG_TEST_HELPER_ASSERT_NO_ERROR(
      [self waitForPageToFinishLoadingWithTimeout:kWaitForPageLoadTimeout]);
}

- (void)waitForAllWebStatesToFinishLoading {
  bool finishedLoading = WaitForAppInterfaceCondition(
      kWaitForPageLoadTimeout,
      [ChromeEarlGreyAppInterface
          prepareConditionForAllWebStatesToFinishLoading]);

  GREYAssertTrue(finishedLoading,
                 @"All WebStates failed to finish loading within timeout.");
}

- (void)sceneOpenURL:(const GURL&)URL {
  NSString* spec = base::SysUTF8ToNSString(URL.spec());
  [ChromeEarlGreyAppInterface sceneOpenURL:spec];
}

- (void)sceneContinueUserActivityWithType:(NSString*)activityType
                                      url:(NSString*)urlString {
  [ChromeEarlGreyAppInterface sceneContinueUserActivityWithType:activityType
                                                            url:urlString];
}

// Loads `URL` in the current `WebState` with appearance and page load
// timeouts. Returns `nil` on success, or an `NSError*` if starting
// navigation fails (e.g. if not on an active tab) or if waiting for the
// `WebState` or page load times out.
- (NSError*)loadURL:(const GURL&)URL
    webStateAppearanceTimeout:(base::TimeDelta)webStateAppearanceTimeout
              pageLoadTimeout:(base::TimeDelta)pageLoadTimeout {
  NSString* spec = base::SysUTF8ToNSString(URL.spec());
  NSError* startLoadingError =
      [ChromeEarlGreyAppInterface startLoadingURL:spec];
  if (startLoadingError) {
    return startLoadingError;
  }
  // Wait for url loading completion is not neccessary. No timeout is specified.
  if (webStateAppearanceTimeout.is_zero() && pageLoadTimeout.is_zero()) {
    return nil;
  }
  NSError* webStateError = [self
      waitForWebStateVisibleWithTimeout:webStateAppearanceTimeout.is_zero()
                                            ? kWaitForUIElementTimeout
                                            : webStateAppearanceTimeout];
  if (webStateError) {
    return webStateError;
  }
  NSError* pageLoadError =
      [self waitForPageToFinishLoadingWithTimeout:pageLoadTimeout.is_zero()
                                                      ? kWaitForPageLoadTimeout
                                                      : pageLoadTimeout];
  if (pageLoadError) {
    return pageLoadError;
  }
  // Loading URL (especially the first time) can trigger alerts.
  [SystemAlertHandler handleSystemAlertIfVisible];
  return nil;
}

- (void)loadURL:(const GURL&)URL withTimeout:(base::TimeDelta)timeout {
  EG_TEST_HELPER_ASSERT_NO_ERROR([self loadURL:URL
                     webStateAppearanceTimeout:timeout
                               pageLoadTimeout:timeout]);
}

- (NSError*)loadURL:(const GURL&)URL timeoutWithError:(base::TimeDelta)timeout {
  return [self loadURL:URL
      webStateAppearanceTimeout:timeout
                pageLoadTimeout:timeout];
}

- (void)loadURL:(const GURL&)URL waitForCompletion:(BOOL)wait {
  EG_TEST_HELPER_ASSERT_NO_ERROR([self loadURL:URL
                     webStateAppearanceTimeout:wait ? kWaitForUIElementTimeout
                                                    : base::TimeDelta()
                               pageLoadTimeout:wait ? kWaitForPageLoadTimeout
                                                    : base::TimeDelta()]);
}

- (void)loadURL:(const GURL&)URL {
  [self loadURL:URL waitForCompletion:YES];
}

- (BOOL)isLoading {
  return [ChromeEarlGreyAppInterface isLoading];
}

- (void)waitForSufficientlyVisibleElementWithMatcher:(id<GREYMatcher>)matcher {
  NSString* errorDescription = [NSString
      stringWithFormat:
          @"Failed waiting for element with matcher %@ to become visible",
          matcher];
  bool matchedElement = WaitForUIElementWithMatcher(
      matcher, grey_sufficientlyVisible(), kWaitForUIElementTimeout);
  EG_TEST_HELPER_ASSERT_TRUE(matchedElement, errorDescription);
}

- (void)waitForNotSufficientlyVisibleElementWithMatcher:
    (id<GREYMatcher>)matcher {
  NSString* errorDescription = [NSString
      stringWithFormat:
          @"Failed waiting for element with matcher %@ to become not visible",
          matcher];
  bool matchedElement = WaitForUIElementWithMatcher(
      matcher, grey_not(grey_sufficientlyVisible()), kWaitForUIElementTimeout);
  EG_TEST_HELPER_ASSERT_TRUE(matchedElement, errorDescription);
}

- (void)waitForUIElementToAppearWithMatcher:(id<GREYMatcher>)matcher {
  [self waitForUIElementToAppearWithMatcher:matcher
                                    timeout:kWaitForUIElementTimeout];
}

- (BOOL)testUIElementAppearanceWithMatcher:(id<GREYMatcher>)matcher {
  return [self testUIElementAppearanceWithMatcher:matcher
                                          timeout:kWaitForUIElementTimeout];
}

- (void)waitForUIElementToAppearWithMatcher:(id<GREYMatcher>)matcher
                                    timeout:(base::TimeDelta)timeout {
  NSString* errorDescription = [NSString
      stringWithFormat:@"Failed waiting for element with matcher %@ to appear",
                       matcher];
  bool matched = [self testUIElementAppearanceWithMatcher:matcher
                                                  timeout:timeout];
  EG_TEST_HELPER_ASSERT_TRUE(matched, errorDescription);
}

- (BOOL)testUIElementAppearanceWithMatcher:(id<GREYMatcher>)matcher
                                   timeout:(base::TimeDelta)timeout {
  return WaitForUIElementWithMatcher(matcher, grey_notNil(), timeout);
}

- (void)waitForUIElementToDisappearWithMatcher:(id<GREYMatcher>)matcher {
  [self waitForUIElementToDisappearWithMatcher:matcher
                                       timeout:kWaitForUIElementTimeout];
}

- (void)waitForUIElementToDisappearWithMatcher:(id<GREYMatcher>)matcher
                                       timeout:(base::TimeDelta)timeout {
  NSString* errorDescription = [NSString
      stringWithFormat:
          @"Failed waiting for element with matcher %@ to disappear", matcher];
  bool matched = WaitForUIElementWithMatcher(matcher, grey_nil(), timeout);
  EG_TEST_HELPER_ASSERT_TRUE(matched, errorDescription);
}

- (NSString*)currentTabTitle {
  return [ChromeEarlGreyAppInterface currentTabTitle];
}

- (void)waitForCurrentTabTitle:(NSString*)tabTitle {
  bool success = WaitForAppInterfaceCondition(
      kWaitForPageLoadTimeout,
      [ChromeEarlGreyAppInterface prepareConditionForCurrentTabTitle:tabTitle]);
  NSString* errorString = [NSString
      stringWithFormat:@"Timed out waiting for current tab title to become %@",
                       tabTitle];
  EG_TEST_HELPER_ASSERT_TRUE(success, errorString);
}

- (NSString*)nextTabTitle {
  return [ChromeEarlGreyAppInterface nextTabTitle];
}

- (NSString*)currentTabID {
  return [ChromeEarlGreyAppInterface currentTabID];
}

- (NSString*)nextTabID {
  return [ChromeEarlGreyAppInterface nextTabID];
}

- (void)waitForAndTapButton:(id<GREYMatcher>)button {
  id<GREYMatcher> visibleButton =
      grey_allOf(button, grey_sufficientlyVisible(), nil);
  NSString* errorDescription =
      [NSString stringWithFormat:@"Waiting to tap on button %@", visibleButton];
  // Perform a tap with a timeout. Occasionally EG doesn't sync up properly to
  // the animations of tab switcher, so it is necessary to poll here.
  // TODO(crbug.com/40672916): Fix the underlying issue in EarlGrey and remove
  // this workaround.
  GREYCondition* tapButton = [GREYCondition
      conditionWithName:errorDescription
                  block:^BOOL {
                    NSError* error;
                    [[EarlGrey selectElementWithMatcher:visibleButton]
                        performAction:grey_tap()
                                error:&error];
                    return error == nil;
                  }];
  // Wait for the tap. Do not use kDefaultPollInterval here because each
  // iteration actively synthesizes and injects a tap gesture.
  BOOL hasClicked =
      [tapButton waitWithTimeout:kWaitForUIElementTimeout.InSecondsF()];
  EG_TEST_HELPER_ASSERT_TRUE(hasClicked, errorDescription);
}

- (void)showTabSwitcher {
  [ChromeEarlGrey waitForAndTapButton:chrome_test_util::ShowTabsButton()];
}

- (void)hideTabSwitcher {
  [ChromeEarlGrey waitForAndTapButton:chrome_test_util::TabGridDoneButton()];
}

#pragma mark - Cookie Utilities (EG2)

- (NSDictionary*)cookies {
  NSString* const kGetCookiesScript =
      @"document.cookie ? document.cookie.split(/;\\s*/) : [];";
  base::Value result = [self evaluateJavaScript:kGetCookiesScript];

  if (!result.is_list()) {
    EG_TEST_HELPER_ASSERT_TRUE(
        false,
        @"The script response is not iterable. Cookies can not be retrieved.");
    return nil;
  }

  NSMutableDictionary* cookies = [NSMutableDictionary dictionary];
  for (const auto& option : result.GetList()) {
    if (option.is_string()) {
      NSString* nameValuePair = base::SysUTF8ToNSString(option.GetString());
      NSMutableArray* cookieNameValue =
          [[nameValuePair componentsSeparatedByString:@"="] mutableCopy];
      // For cookies with multiple parameters it may be valid to have multiple
      // occurrences of the delimiter.
      EG_TEST_HELPER_ASSERT_TRUE((2 <= cookieNameValue.count),
                                 @"Cookie has invalid format.");
      NSString* cookieName = cookieNameValue[0];
      [cookieNameValue removeObjectAtIndex:0];

      NSString* cookieValue = [cookieNameValue componentsJoinedByString:@"="];
      cookies[cookieName] = cookieValue;
    }
  }

  return cookies;
}

#pragma mark - WebState Utilities (EG2)

- (void)scrollWebStateElementIntoViewWithID:(std::string_view)elementID {
  [self
      evaluateJavaScriptForSideEffect:
          [NSString stringWithFormat:
                        @"document.getElementById('%.*s').scrollIntoView();",
                        static_cast<int>(elementID.size()), elementID.data()]];
}

- (void)tapWebStateElementWithID:(NSString*)elementID {
  EG_TEST_HELPER_ASSERT_NO_ERROR(
      [ChromeEarlGreyAppInterface tapWebStateElementWithID:elementID]);
}

- (void)tapWebStateElementInIFrameWithID:(const std::string&)elementID {
  NSString* NSElementID = base::SysUTF8ToNSString(elementID);
  EG_TEST_HELPER_ASSERT_NO_ERROR([ChromeEarlGreyAppInterface
      tapWebStateElementInIFrameWithID:NSElementID]);
}

- (void)waitForWebStateContainingElement:(ElementSelector*)selector {
  ConditionBlock condition = ^BOOL {
    return [ChromeEarlGreyAppInterface webStateContainsElement:selector];
  };
  bool success =
      WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, condition);
  EG_TEST_HELPER_ASSERT_TRUE(
      success,
      ([NSString stringWithFormat:
                     @"Failed waiting for web state containing element %@",
                     selector.selectorDescription]));
}

- (void)waitForWebStateNotContainingElement:(ElementSelector*)selector {
  ConditionBlock condition = ^BOOL {
    return ![ChromeEarlGreyAppInterface webStateContainsElement:selector];
  };
  bool success =
      WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, condition);
  EG_TEST_HELPER_ASSERT_TRUE(
      success,
      ([NSString stringWithFormat:
                     @"Failed waiting for web state not containing element %@",
                     selector.selectorDescription]));
}

- (void)waitForMainTabCount:(NSUInteger)count {
  bool tabCountEqual = WaitForAppInterfaceCondition(
      kWaitForUIElementTimeout,
      [ChromeEarlGreyAppInterface prepareConditionForMainTabCount:count]);

  if (!tabCountEqual) {
    NSUInteger actualCount = [ChromeEarlGreyAppInterface mainTabCount];
    NSString* errorString =
        [NSString stringWithFormat:@"Failed waiting for main tab count to "
                                   @"become %lu; actual count: %lu",
                                   static_cast<unsigned long>(count),
                                   static_cast<unsigned long>(actualCount)];
    EG_TEST_HELPER_ASSERT_TRUE(tabCountEqual, errorString);
  }

  // Allow the UI to become idle, in case any tabs are being opened or closed.
  GREYWaitForAppToIdle(@"App failed to idle");
}

- (void)waitForInactiveTabCount:(NSUInteger)count {
  NSString* errorString = [NSString
      stringWithFormat:@"Failed waiting for inactive tab count to become %lu",
                       static_cast<unsigned long>(count)];

  bool tabCountEqual = WaitForAppInterfaceCondition(
      kWaitForUIElementTimeout,
      [ChromeEarlGreyAppInterface prepareConditionForInactiveTabCount:count]);

  EG_TEST_HELPER_ASSERT_TRUE(tabCountEqual, errorString);

  // Allow the UI to become idle, in case any tabs are being opened or closed.
  GREYWaitForAppToIdle(@"App failed to idle");
}

- (void)waitForIncognitoTabCount:(NSUInteger)count {
  NSString* errorString = [NSString
      stringWithFormat:@"Failed waiting for incognito tab count to become %lu",
                       static_cast<unsigned long>(count)];

  bool tabCountEqual = WaitForAppInterfaceCondition(
      kWaitForUIElementTimeout,
      [ChromeEarlGreyAppInterface prepareConditionForIncognitoTabCount:count]);

  EG_TEST_HELPER_ASSERT_TRUE(tabCountEqual, errorString);

  // Allow the UI to become idle, in case any tabs are being opened or closed.
  GREYWaitForAppToIdle(@"App failed to idle");
}

- (NSUInteger)indexOfActiveNormalTab {
  return [ChromeEarlGreyAppInterface indexOfActiveNormalTab];
}

- (BOOL)isCurrentTabNTP {
  return [ChromeEarlGreyAppInterface isCurrentTabNTP];
}

- (void)submitWebStateFormWithID:(const std::string&)UTF8FormID {
  NSString* formID = base::SysUTF8ToNSString(UTF8FormID);
  EG_TEST_HELPER_ASSERT_NO_ERROR(
      [ChromeEarlGreyAppInterface submitWebStateFormWithID:formID]);
}

- (BOOL)webStateContainsElement:(ElementSelector*)selector {
  return [ChromeEarlGreyAppInterface webStateContainsElement:selector];
}

- (NSError*)waitForWebStateVisibleWithTimeout:(base::TimeDelta)timeout {
  NSString* errorString =
      [NSString stringWithFormat:@"Failed waiting for web state to be visible"];
  GREYCondition* waitForWebState = [GREYCondition
      conditionWithName:errorString
                  block:^{
                    NSError* error;
                    [[EarlGrey selectElementWithMatcher:chrome_test_util::
                                                            WebViewMatcher()]
                        assertWithMatcher:grey_notNil()
                                    error:&error];
                    return error == nil;
                  }];
  if (![waitForWebState waitWithTimeout:timeout.InSecondsF()
                           pollInterval:kDefaultPollInterval.InSecondsF()]) {
    return testing::NSErrorWithLocalizedDescription(errorString);
  }
  return nil;
}

- (void)waitForWebStateVisible {
  EG_TEST_HELPER_ASSERT_NO_ERROR(
      [self waitForWebStateVisibleWithTimeout:kWaitForUIElementTimeout]);
}

- (void)waitForWebStateContainingText:(const std::string&)UTF8Text {
  [self waitForWebStateContainingText:UTF8Text timeout:kWaitForPageLoadTimeout];
}

- (void)waitForWebStateFrameContainingText:(const std::string&)UTF8Text {
  [self waitForWebStateFrameContainingText:UTF8Text
                                   timeout:kWaitForPageLoadTimeout];
}

- (void)waitForWebStateFrameContainingText:(const std::string&)UTF8Text
                                   timeout:(base::TimeDelta)timeout {
  NSString* text = base::SysUTF8ToNSString(UTF8Text);
  NSString* errorString = [NSString
      stringWithFormat:@"Failed waiting for web state's frames containing %@",
                       text];

  GREYCondition* waitForText =
      [GREYCondition conditionWithName:errorString
                                 block:^{
                                   return [ChromeEarlGreyAppInterface
                                       webStateContainsTextInIFrame:text];
                                 }];
  bool containsText =
      [waitForText waitWithTimeout:timeout.InSecondsF()
                      pollInterval:kDefaultPollInterval.InSecondsF()];
  EG_TEST_HELPER_ASSERT_TRUE(containsText, errorString);
}

- (void)waitForWebStateContainingText:(const std::string&)UTF8Text
                              timeout:(base::TimeDelta)timeout {
  NSString* text = base::SysUTF8ToNSString(UTF8Text);
  NSString* errorString = [NSString
      stringWithFormat:@"Failed waiting for web state containing %@", text];

  GREYCondition* waitForText = [GREYCondition
      conditionWithName:errorString
                  block:^{
                    return
                        [ChromeEarlGreyAppInterface webStateContainsText:text];
                  }];
  bool containsText =
      [waitForText waitWithTimeout:timeout.InSecondsF()
                      pollInterval:kDefaultPollInterval.InSecondsF()];
  EG_TEST_HELPER_ASSERT_TRUE(containsText, errorString);
}

- (void)waitForWebStateNotContainingText:(const std::string&)UTF8Text {
  NSString* text = base::SysUTF8ToNSString(UTF8Text);
  NSString* errorString = [NSString
      stringWithFormat:@"Failed waiting for web state not containing %@", text];

  GREYCondition* waitForText =
      [GREYCondition conditionWithName:errorString
                                 block:^{
                                   return ![ChromeEarlGreyAppInterface
                                       webStateContainsText:text];
                                 }];
  bool containsText =
      [waitForText waitWithTimeout:kWaitForUIElementTimeout.InSecondsF()
                      pollInterval:kDefaultPollInterval.InSecondsF()];
  EG_TEST_HELPER_ASSERT_TRUE(containsText, errorString);
}

- (void)waitForWebStateContainingBlockedImageElementWithID:
    (const std::string&)UTF8ImageID {
  NSString* imageID = base::SysUTF8ToNSString(UTF8ImageID);
  NSString* errorString = [NSString
      stringWithFormat:@"Failed waiting for web view blocked image %@",
                       imageID];
  GREYCondition* condition =
      [GREYCondition conditionWithName:errorString
                                 block:^{
                                   return [ChromeEarlGreyAppInterface
                                       webStateContainsBlockedImage:imageID];
                                 }];
  bool success = [condition waitWithTimeout:kWaitForPageLoadTimeout.InSecondsF()
                               pollInterval:kDefaultPollInterval.InSecondsF()];
  EG_TEST_HELPER_ASSERT_TRUE(success, errorString);
}

- (void)waitForWebStateContainingLoadedImageElementWithID:
    (const std::string&)UTF8ImageID {
  NSString* imageID = base::SysUTF8ToNSString(UTF8ImageID);
  NSString* errorString = [NSString
      stringWithFormat:@"Failed waiting for web view loaded image %@", imageID];
  GREYCondition* condition =
      [GREYCondition conditionWithName:errorString
                                 block:^{
                                   return [ChromeEarlGreyAppInterface
                                       webStateContainsLoadedImage:imageID];
                                 }];
  bool success = [condition waitWithTimeout:kWaitForPageLoadTimeout.InSecondsF()
                               pollInterval:kDefaultPollInterval.InSecondsF()];
  EG_TEST_HELPER_ASSERT_TRUE(success, errorString);
}

- (void)waitForWebStateZoomScale:(CGFloat)scale {
  NSString* errorString = [NSString
      stringWithFormat:@"Failed waiting for web state zoom scale %f", scale];
  bool success = WaitForAppInterfaceCondition(
      kWaitForPageLoadTimeout,
      [ChromeEarlGreyAppInterface prepareConditionForWebStateZoomScale:scale]);
  EG_TEST_HELPER_ASSERT_TRUE(success, errorString);
}

- (GURL)webStateVisibleURL {
  return GURL(
      base::SysNSStringToUTF8([ChromeEarlGreyAppInterface webStateVisibleURL]));
}

- (GURL)webStateLastCommittedURL {
  return GURL(base::SysNSStringToUTF8(
      [ChromeEarlGreyAppInterface webStateLastCommittedURL]));
}

- (void)waitForWebStateVisibleURL:(const GURL&)URL {
  NSString* spec = base::SysUTF8ToNSString(URL.spec());
  bool success = WaitForAppInterfaceCondition(
      base::test::ios::kWaitForPageLoadTimeout,
      [ChromeEarlGreyAppInterface prepareConditionForWebStateVisibleURL:spec]);
  GREYAssert(success, @"Failed waiting for web state visible URL %s",
             URL.spec().c_str());
}

- (void)purgeCachedWebViewPages {
  [ChromeEarlGreyAppInterface purgeCachedWebViewPages];
  [self waitForPageToFinishLoading];
}

- (void)stopAllWebStatesLoading {
  [ChromeEarlGreyAppInterface stopAllWebStatesLoading];
  // Wait for any UI change.
  GREYWaitForAppToIdle(
      @"Failed to wait app to idle after stopping all WebStates");
}

- (void)clearAllWebStateBrowsingData:(AppLaunchConfiguration)config {
  EG_TEST_HELPER_ASSERT_NO_ERROR(
      [ChromeEarlGreyAppInterface clearAllWebStateBrowsingData]);

  // The app must be relaunched to rebuild internal //ios/web state after
  // clearing browsing data with `[ChromeEarlGreyAppInterface
  // clearAllWebStateBrowsingData]`.
  config.relaunch_policy = ForceRelaunchByKilling;
  [[AppLaunchManager sharedManager] ensureAppLaunchedWithConfiguration:config];
}

#pragma mark - Sync Utilities (EG2)

// Whether or not the fake sync server has been setup.
- (BOOL)isFakeSyncServerSetUp {
  return [ChromeEarlGreyAppInterface isFakeSyncServerSetUp];
}

- (void)disconnectFakeSyncServerNetwork {
  [ChromeEarlGreyAppInterface disconnectFakeSyncServerNetwork];
}

- (void)connectFakeSyncServerNetwork {
  [ChromeEarlGreyAppInterface connectFakeSyncServerNetwork];
}

- (void)
    addUserDemographicsToSyncServerWithBirthYear:(int)rawBirthYear
                                          gender:
                                              (metrics::UserDemographicsProto::
                                                   Gender)gender {
  [ChromeEarlGreyAppInterface
      addUserDemographicsToSyncServerWithBirthYear:rawBirthYear
                                            gender:gender];
}

- (void)clearAutofillProfileWithGUID:(const std::string&)UTF8GUID {
  NSString* GUID = base::SysUTF8ToNSString(UTF8GUID);
  [ChromeEarlGreyAppInterface clearAutofillProfileWithGUID:GUID];
}

- (void)addAutofillProfileToFakeSyncServerWithGUID:(const std::string&)UTF8GUID
                               autofillProfileName:
                                   (const std::string&)UTF8FullName {
  NSString* GUID = base::SysUTF8ToNSString(UTF8GUID);
  NSString* fullName = base::SysUTF8ToNSString(UTF8FullName);
  [ChromeEarlGreyAppInterface
      addAutofillProfileToFakeSyncServerWithGUID:GUID
                             autofillProfileName:fullName];
}

- (BOOL)isAutofillProfilePresentWithGUID:(const std::string&)UTF8GUID
                     autofillProfileName:(const std::string&)UTF8FullName {
  NSString* GUID = base::SysUTF8ToNSString(UTF8GUID);
  NSString* fullName = base::SysUTF8ToNSString(UTF8FullName);
  return [ChromeEarlGreyAppInterface isAutofillProfilePresentWithGUID:GUID
                                                  autofillProfileName:fullName];
}

- (void)setUpFakeSyncServer {
  [ChromeEarlGreyAppInterface setUpFakeSyncServer];
}

- (void)tearDownFakeSyncServer {
  [ChromeEarlGreyAppInterface tearDownFakeSyncServer];
}

- (void)clearFakeSyncServerData {
  [ChromeEarlGreyAppInterface clearFakeSyncServerData];
}

- (void)flushFakeSyncServerToDisk {
  [ChromeEarlGreyAppInterface flushFakeSyncServerToDisk];
}

- (int)numberOfSyncEntitiesWithType:(syncer::DataType)type {
  return [ChromeEarlGreyAppInterface numberOfSyncEntitiesWithType:type];
}

- (void)addFakeSyncServerBookmarkWithURL:(const GURL&)URL
                                   title:(const std::string&)UTF8Title {
  NSString* spec = base::SysUTF8ToNSString(URL.spec());
  NSString* title = base::SysUTF8ToNSString(UTF8Title);
  [ChromeEarlGreyAppInterface addFakeSyncServerBookmarkWithURL:spec
                                                         title:title];
}

- (void)addFakeSyncServerDeviceInfo:(NSString*)deviceName
               lastUpdatedTimestamp:(base::Time)lastUpdatedTimestamp {
  [ChromeEarlGreyAppInterface addFakeSyncServerDeviceInfo:deviceName
                                     lastUpdatedTimestamp:lastUpdatedTimestamp];
}

- (void)addFakeSyncServerSendTabToSelfEntryWithURL:(NSString*)URL
                                             title:(NSString*)title
                                        deviceName:(NSString*)deviceName
                                  targetDeviceGUID:(NSString*)targetDeviceGUID {
  [ChromeEarlGreyAppInterface
      addFakeSyncServerSendTabToSelfEntryWithURL:URL
                                           title:title
                                      deviceName:deviceName
                                targetDeviceGUID:targetDeviceGUID];
}

- (NSString*)addFakeSendTabToSelfEntryWithURL:(NSString*)url
                                        title:(NSString*)title
                                formFieldData:
                                    (NSDictionary<NSString*, NSString*>*)
                                        formFieldData {
  return [ChromeEarlGreyAppInterface
      addFakeSendTabToSelfEntryWithURL:url
                                 title:title
                         formFieldData:formFieldData];
}

- (NSString*)addFakeSendTabToSelfEntryWithURL:(NSString*)url
                                        title:(NSString*)title
                                 textFragment:(NSString*)textFragment {
  return [ChromeEarlGreyAppInterface
      addFakeSendTabToSelfEntryWithURL:url
                                 title:title
                          textFragment:textFragment];
}

- (void)waitForSendTabToSelfEntryWithGUID:(NSString*)guid {
  bool entrySynced = WaitForAppInterfaceCondition(
      base::Seconds(10),
      [ChromeEarlGreyAppInterface
          prepareConditionForSendTabToSelfEntryWithGUID:guid]);
  GREYAssertTrue(entrySynced,
                 @"Send Tab To Self entry did not sync to the client.");
}

- (void)waitForSendTabToSelfTargetDevice:(NSString*)deviceName {
  bool deviceSynced = WaitForAppInterfaceCondition(
      base::Seconds(10),
      [ChromeEarlGreyAppInterface
          prepareConditionForSendTabToSelfTargetDevice:deviceName]);
  GREYAssertTrue(deviceSynced,
                 @"Send Tab To Self target device did not sync to the client.");
}

- (NSString*)textFragmentForSendTabToSelfEntryWithURL:(NSString*)URL {
  return
      [ChromeEarlGreyAppInterface textFragmentForSendTabToSelfEntryWithURL:URL];
}

- (void)addFakeSyncServerLegacyBookmarkWithURL:(const GURL&)URL
                                         title:(const std::string&)UTF8Title
                     originator_client_item_id:
                         (const std::string&)UTF8OriginatorClientItemId {
  NSString* spec = base::SysUTF8ToNSString(URL.spec());
  NSString* title = base::SysUTF8ToNSString(UTF8Title);
  NSString* originator_client_item_id =
      base::SysUTF8ToNSString(UTF8OriginatorClientItemId);
  [ChromeEarlGreyAppInterface
      addFakeSyncServerLegacyBookmarkWithURL:spec
                                       title:title
                   originator_client_item_id:originator_client_item_id];
}

- (void)addFakeSyncServerHistoryVisit:(const GURL&)URL {
  [ChromeEarlGreyAppInterface
      addFakeSyncServerHistoryVisit:net::NSURLWithGURL(URL)];
}

- (void)addHistoryServiceTypedURL:(const GURL&)URL {
  NSString* spec = base::SysUTF8ToNSString(URL.spec());
  [ChromeEarlGreyAppInterface addHistoryServiceTypedURL:spec];
}

- (void)addHistoryServiceTypedURL:(const GURL&)URL
                   visitTimestamp:(base::Time)visitTimestamp {
  NSString* spec = base::SysUTF8ToNSString(URL.spec());
  [ChromeEarlGreyAppInterface addHistoryServiceTypedURL:spec
                                         visitTimestamp:visitTimestamp];
}

- (void)setHistoryServiceTitle:(const std::string_view&)title
                       forPage:(const GURL&)URL {
  NSString* spec = base::SysUTF8ToNSString(URL.spec());
  NSString* stringTitle = [NSString stringWithUTF8String:title.data()];
  [ChromeEarlGreyAppInterface setHistoryServiceTitle:stringTitle forPage:spec];
}

- (void)deleteHistoryServiceTypedURL:(const GURL&)URL {
  NSString* spec = base::SysUTF8ToNSString(URL.spec());
  [ChromeEarlGreyAppInterface deleteHistoryServiceTypedURL:spec];
}

- (void)waitForHistoryURL:(const GURL&)URL
            expectPresent:(BOOL)expectPresent
                  timeout:(base::TimeDelta)timeout {
  NSString* spec = base::SysUTF8ToNSString(URL.spec());
  bool success = WaitUntilConditionOrTimeout(timeout, ^bool {
    return [ChromeEarlGreyAppInterface isURL:spec
                             presentOnClient:expectPresent];
  });
  EG_TEST_HELPER_ASSERT_TRUE(success, kHistoryError);
}

- (void)waitForSyncInvalidationFields {
  EG_TEST_HELPER_ASSERT_NO_ERROR(
      [ChromeEarlGreyAppInterface waitForSyncInvalidationFields]);
}

- (void)waitForSyncTransportStateActiveWithTimeout:(base::TimeDelta)timeout {
  EG_TEST_HELPER_ASSERT_NO_ERROR([ChromeEarlGreyAppInterface
      waitForSyncTransportStateActiveWithTimeout:timeout]);
}

- (const std::string)syncCacheGUID {
  NSString* cacheGUID = [ChromeEarlGreyAppInterface syncCacheGUID];
  return base::SysNSStringToUTF8(cacheGUID);
}

- (void)verifySyncServerSessionURLs:(NSArray<NSString*>*)URLs {
  EG_TEST_HELPER_ASSERT_NO_ERROR(
      [ChromeEarlGreyAppInterface verifySessionsOnSyncServerWithSpecs:URLs]);
}

- (void)waitForSyncServerEntitiesWithType:(syncer::DataType)type
                                     name:(const std::string&)UTF8Name
                                    count:(size_t)count
                                  timeout:(base::TimeDelta)timeout {
  NSString* errorString = [NSString
      stringWithFormat:@"Expected %zu entities of the %d type.", count, type];
  NSString* name = base::SysUTF8ToNSString(UTF8Name);
  bool success = WaitForAppInterfaceCondition(
      timeout,
      [ChromeEarlGreyAppInterface
          prepareConditionForSyncServerEntitiesWithType:static_cast<NSUInteger>(
                                                            type)
                                                   name:name
                                                  count:count]);
  EG_TEST_HELPER_ASSERT_TRUE(success, errorString);
}

- (void)waitForSyncServerHistoryURLs:(NSArray<NSURL*>*)URLs
                             timeout:(base::TimeDelta)timeout {
  NSString* errorString =
      [NSString stringWithFormat:@"Expected %zu URLs.", [URLs count]];
  __block NSError* blockError = nil;
  bool success = WaitUntilConditionOrTimeout(timeout, ^bool {
    blockError =
        [ChromeEarlGreyAppInterface verifyHistoryOnSyncServerWithURLs:URLs];
    return !blockError;
  });
  EG_TEST_HELPER_ASSERT_NO_ERROR(blockError);
  EG_TEST_HELPER_ASSERT_TRUE(success, errorString);
}

- (BOOL)isSyncHistoryDataTypeSelected {
  return [ChromeEarlGreyAppInterface isSyncHistoryDataTypeSelected];
}

- (void)addSyncPassphrase:(NSString*)syncPassphrase {
  [ChromeEarlGreyAppInterface addSyncPassphrase:syncPassphrase];
}

#pragma mark - Window utilities (EG2)

- (CGRect)screenPositionOfScreenWithNumber:(int)windowNumber {
  return [ChromeEarlGreyAppInterface
      screenPositionOfScreenWithNumber:windowNumber];
}

- (NSUInteger)windowCount [[nodiscard]] {
  return [ChromeEarlGreyAppInterface windowCount];
}

- (void)closeAllExtraWindows {
  if ([self windowCount] <= 1) {
    return;
  }
  [ChromeEarlGreyAppInterface closeAllExtraWindows];

  // Tab changes are initiated through `WebStateList`. Need to wait its
  // observers to complete UI changes at app. Wait until window count is
  // officially 1 in the app, otherwise we may start a new test while the
  // removed window is still partly registered.
  [self waitForForegroundWindowCount:1];

  // `waitForForegroundWindowCount:1` returns as soon as the closing scene
  // transitions to the background (`sceneDidEnterBackground:`). Also wait for
  // the extra scene and session to fully disconnect (`sceneDidDisconnect:`).
  bool extraWindowsClosed = WaitForAppInterfaceCondition(
      kWaitForActionTimeout,
      [ChromeEarlGreyAppInterface prepareConditionForWindowCount:1]);
  if (!extraWindowsClosed) {
    NSString* errorString = [NSString
        stringWithFormat:@"Failed waiting for extra windows to disconnect (%@)",
                         [ChromeEarlGreyAppInterface
                             windowStateDebugDescription]];
    EG_TEST_HELPER_ASSERT_TRUE(extraWindowsClosed, errorString);
  }
}

- (void)waitForForegroundWindowCount:(NSUInteger)count {
  // Allow the UI to become idle, in case any tabs are being opened or closed.
  GREYWaitForAppToIdle(@"App failed to idle");

  // Scene creation and destruction on iPad devices can take longer than the 4s
  // UI element timeout.
  bool windowCountEqual = WaitForAppInterfaceCondition(
      kWaitForActionTimeout,
      [ChromeEarlGreyAppInterface
          prepareConditionForForegroundWindowCount:count]);

  if (!windowCountEqual) {
    NSUInteger actualCount = [ChromeEarlGreyAppInterface foregroundWindowCount];
    NSString* errorString = [NSString
        stringWithFormat:
            @"Failed waiting for window count to become %lu; actual count: %lu "
            @"(%@)",
            static_cast<unsigned long>(count),
            static_cast<unsigned long>(actualCount),
            [ChromeEarlGreyAppInterface windowStateDebugDescription]];
    EG_TEST_HELPER_ASSERT_TRUE(windowCountEqual, errorString);
  }
}

- (void)openNewWindow {
  EG_TEST_HELPER_ASSERT_NO_ERROR([ChromeEarlGreyAppInterface openNewWindow]);
}

- (void)openNewTabInWindowWithNumber:(int)windowNumber {
  [ChromeEarlGreyAppInterface openNewTabInWindowWithNumber:windowNumber];
  [self waitForPageToFinishLoadingInWindowWithNumber:windowNumber];
  GREYWaitForAppToIdle(@"App failed to idle");
}

- (void)closeWindowWithNumber:(int)windowNumber {
  [ChromeEarlGreyAppInterface closeWindowWithNumber:windowNumber];
}

- (void)changeWindowWithNumber:(int)windowNumber
                   toNewNumber:(int)newWindowNumber {
  [ChromeEarlGreyAppInterface changeWindowWithNumber:windowNumber
                                         toNewNumber:newWindowNumber];
}

- (void)waitForPageToFinishLoadingInWindowWithNumber:(int)windowNumber {
  bool pageLoaded = WaitForAppInterfaceCondition(
      kWaitForPageLoadTimeout,
      [ChromeEarlGreyAppInterface
          prepareConditionForPageToFinishLoadingInWindowWithNumber:
              windowNumber]);
  EG_TEST_HELPER_ASSERT_TRUE(pageLoaded, kWaitForPageToFinishLoadingError);
}

- (void)loadURL:(const GURL&)URL
    inWindowWithNumber:(int)windowNumber
     waitForCompletion:(BOOL)wait {
  NSString* spec = base::SysUTF8ToNSString(URL.spec());
  EG_TEST_HELPER_ASSERT_NO_ERROR([ChromeEarlGreyAppInterface
         startLoadingURL:spec
      inWindowWithNumber:windowNumber]);
  if (wait) {
    [self waitForPageToFinishLoadingInWindowWithNumber:windowNumber];
    // Loading URL (especially the first time) can trigger alerts.
    [SystemAlertHandler handleSystemAlertIfVisible];
  }
}

- (void)loadURL:(const GURL&)URL inWindowWithNumber:(int)windowNumber {
  [self loadURL:URL inWindowWithNumber:windowNumber waitForCompletion:YES];
}

- (BOOL)isLoadingInWindowWithNumber:(int)windowNumber {
  return [ChromeEarlGreyAppInterface isLoadingInWindowWithNumber:windowNumber];
}

- (void)waitForWebStateContainingText:(const std::string&)UTF8Text
                   inWindowWithNumber:(int)windowNumber {
  [self waitForWebStateContainingText:UTF8Text
                              timeout:kWaitForPageLoadTimeout
                   inWindowWithNumber:windowNumber];
}

- (void)waitForWebStateContainingText:(const std::string&)UTF8Text
                              timeout:(base::TimeDelta)timeout
                   inWindowWithNumber:(int)windowNumber {
  NSString* text = base::SysUTF8ToNSString(UTF8Text);
  NSString* errorString =
      [NSString stringWithFormat:@"Failed waiting for web state containing %@ "
                                 @"in window with number %d",
                                 text, windowNumber];

  GREYCondition* waitForText =
      [GREYCondition conditionWithName:errorString
                                 block:^{
                                   return [ChromeEarlGreyAppInterface
                                       webStateContainsText:text
                                         inWindowWithNumber:windowNumber];
                                 }];
  bool containsText =
      [waitForText waitWithTimeout:timeout.InSecondsF()
                      pollInterval:kDefaultPollInterval.InSecondsF()];
  EG_TEST_HELPER_ASSERT_TRUE(containsText, errorString);
}

- (void)waitForMainTabCount:(NSUInteger)count
         inWindowWithNumber:(int)windowNumber {
  bool tabCountEqual = WaitForAppInterfaceCondition(
      kWaitForUIElementTimeout,
      [ChromeEarlGreyAppInterface
          prepareConditionForMainTabCount:count
                       inWindowWithNumber:windowNumber]);

  if (!tabCountEqual) {
    NSUInteger actualCount = [ChromeEarlGreyAppInterface
        mainTabCountInWindowWithNumber:windowNumber];
    NSString* errorString = [NSString
        stringWithFormat:@"Failed waiting for main tab count to become "
                         @"%lu in window with number %d"
                          "; actual count: %lu",
                         static_cast<unsigned long>(count), windowNumber,
                         static_cast<unsigned long>(actualCount)];
    EG_TEST_HELPER_ASSERT_TRUE(tabCountEqual, errorString);
  }

  // Allow the UI to become idle, in case any tabs are being opened or closed.
  GREYWaitForAppToIdle(@"App failed to idle");
}

- (void)waitForIncognitoTabCount:(NSUInteger)count
              inWindowWithNumber:(int)windowNumber {
  bool tabCountEqual = WaitForAppInterfaceCondition(
      kWaitForUIElementTimeout,
      [ChromeEarlGreyAppInterface
          prepareConditionForIncognitoTabCount:count
                            inWindowWithNumber:windowNumber]);

  if (!tabCountEqual) {
    NSUInteger actualCount = [ChromeEarlGreyAppInterface
        incognitoTabCountInWindowWithNumber:windowNumber];
    NSString* errorString =
        [NSString stringWithFormat:
                      @"Failed waiting for incognito tab count to "
                      @"become %lu in window with number %d; actual count: %lu",
                      static_cast<unsigned long>(count), windowNumber,
                      static_cast<unsigned long>(actualCount)];
    EG_TEST_HELPER_ASSERT_TRUE(tabCountEqual, errorString);
  }

  // Allow the UI to become idle, in case any tabs are being opened or closed.
  GREYWaitForAppToIdle(@"App failed to idle");
}

- (void)waitUntilReadyWindowWithNumber:(int)windowNumber {
  [ChromeEarlGrey waitForUIElementToAppearWithMatcher:
                      chrome_test_util::MatchInWindowWithNumber(
                          windowNumber, chrome_test_util::FakeOmnibox())];
}

- (void)openSettingsInWindowWithNumber:(int)windowNumber {
  [ChromeEarlGreyAppInterface openSettingsInWindowWithNumber:windowNumber];
}

- (void)showTabSwitcherInWindowWithNumber:(int)windowNumber {
  [ChromeEarlGreyAppInterface showTabSwitcherInWindowWithNumber:windowNumber];
  GREYWaitForAppToIdle(@"App failed to idle");
}

#pragma mark - SignIn Utilities (EG2)

- (void)signOutAndClearIdentities {
  __block BOOL isSignoutFinished = NO;
  [ChromeEarlGreyAppInterface signOutAndClearIdentitiesWithCompletion:^{
    isSignoutFinished = YES;
  }];

  if (!isSignoutFinished) {
    bool success = WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForClearBrowsingDataTimeout, ^bool {
          return isSignoutFinished;
        });
    EG_TEST_HELPER_ASSERT_TRUE(
        success, @"Failed waiting for sign-out & cleaning completion");
  }
  GREYWaitForAppToIdle(@"App failed to idle");
}

#pragma mark - Bookmarks Utilities (EG2)

- (void)addBookmarkWithSyncPassphrase:(NSString*)syncPassphrase {
  [ChromeEarlGreyAppInterface addBookmarkWithSyncPassphrase:syncPassphrase];
}

#pragma mark - Javascript Utilities (EG2)

- (void)waitForJavaScriptCondition:(NSString*)javaScriptCondition {
  auto verifyBlock = ^BOOL {
    base::Value value = [ChromeEarlGrey evaluateJavaScript:javaScriptCondition];
    DCHECK(value.is_bool());
    return value.GetBool();
  };
  base::TimeDelta timeout = base::test::ios::kWaitForActionTimeout;
  NSString* conditionName = [NSString
      stringWithFormat:@"Wait for JS condition: %@", javaScriptCondition];
  GREYCondition* condition = [GREYCondition conditionWithName:conditionName
                                                        block:verifyBlock];

  NSString* errorString =
      [NSString stringWithFormat:@"Failed waiting for condition '%@'",
                                 javaScriptCondition];
  EG_TEST_HELPER_ASSERT_TRUE(
      [condition waitWithTimeout:timeout.InSecondsF()
                    pollInterval:kDefaultPollInterval.InSecondsF()],
      errorString);
}

- (JavaScriptExecutionResult*)evaluateJavaScriptWithPotentialError:
    (NSString*)javaScript {
  return [ChromeEarlGreyAppInterface executeJavaScript:javaScript];
}

- (base::Value)evaluateJavaScript:(NSString*)javaScript {
  JavaScriptExecutionResult* result =
      [ChromeEarlGreyAppInterface executeJavaScript:javaScript];
  EG_TEST_HELPER_ASSERT_TRUE(
      result.success, @"An error was produced during the script's execution");

  std::string jsonRepresentation = base::SysNSStringToUTF8(result.result);
  base::JSONReader::Result jsonValue =
      base::JSONReader::ReadAndReturnValueWithError(
          jsonRepresentation, base::JSON_PARSE_CHROMIUM_EXTENSIONS);

  NSString* message = nil;
  if (!jsonValue.has_value()) {
    message =
        [NSString stringWithFormat:
                      @"JSON parsing failed: message=%@, jsonRepresentation=%@",
                      base::SysUTF8ToNSString(jsonValue.error().ToString()),
                      base::SysUTF8ToNSString(jsonRepresentation)];
  }
  EG_TEST_HELPER_ASSERT_TRUE(jsonValue.has_value(), message);

  return std::move(jsonValue).value_or(base::Value());
}

- (void)evaluateJavaScriptForSideEffect:(NSString*)javaScript {
  JavaScriptExecutionResult* result =
      [ChromeEarlGreyAppInterface executeJavaScript:javaScript];
  EG_TEST_HELPER_ASSERT_TRUE(
      result.success, @"An error was produced during the script's execution");
}

- (NSString*)mobileUserAgentString {
  return [ChromeEarlGreyAppInterface mobileUserAgentString];
}

#pragma mark - URL Utilities (EG2)

- (NSString*)displayTitleForURL:(const GURL&)URL {
  NSString* spec = base::SysUTF8ToNSString(URL.spec());
  return [ChromeEarlGreyAppInterface displayTitleForURL:spec];
}

#pragma mark - Accessibility Utilities (EG2)

- (void)verifyAccessibilityForCurrentScreen {
  EG_TEST_HELPER_ASSERT_NO_ERROR(
      [ChromeEarlGreyAppInterface verifyAccessibilityForCurrentScreen]);
}

#pragma mark - Check features (EG2)

- (BOOL)isVariationEnabled:(int)variationID {
  return [ChromeEarlGreyAppInterface isVariationEnabled:variationID];
}

- (BOOL)isTriggerVariationEnabled:(int)variationID {
  return [ChromeEarlGreyAppInterface isTriggerVariationEnabled:variationID];
}

- (BOOL)isUKMEnabled {
  return [ChromeEarlGreyAppInterface isUKMEnabled];
}

- (BOOL)isTestFeatureEnabled {
  return [ChromeEarlGreyAppInterface isTestFeatureEnabled];
}

- (BOOL)isFullscreenSmoothScrollingSupported {
  return [ChromeEarlGreyAppInterface isFullscreenSmoothScrollingSupported];
}

- (BOOL)isDemographicMetricsReportingEnabled {
  return [ChromeEarlGreyAppInterface isDemographicMetricsReportingEnabled];
}

- (BOOL)appHasLaunchSwitch:(const std::string&)launchSwitch {
  return [ChromeEarlGreyAppInterface
      appHasLaunchSwitch:base::SysUTF8ToNSString(launchSwitch)];
}

- (BOOL)isCustomWebKitLoadedIfRequested {
  return [ChromeEarlGreyAppInterface isCustomWebKitLoadedIfRequested];
}

- (BOOL)isMobileModeByDefault {
  return [ChromeEarlGreyAppInterface isMobileModeByDefault];
}

- (BOOL)areMultipleWindowsSupported {
  return [ChromeEarlGreyAppInterface areMultipleWindowsSupported];
}

// Returns whether the UseLensToSearchForImage feature is enabled;
- (BOOL)isUseLensToSearchForImageEnabled {
  return [ChromeEarlGreyAppInterface isUseLensToSearchForImageEnabled];
}

- (BOOL)isLensAvailable {
  return [ChromeEarlGreyAppInterface isLensAvailable];
}

- (BOOL)isUnfocusedOmniboxAtBottom {
  return !self.isIPadIdiom && self.isSplitToolbarMode &&
         [self localStateBooleanPref:omnibox::kIsOmniboxInBottomPosition];
}

- (BOOL)isChromeNextEnabled {
  return [ChromeEarlGreyAppInterface isChromeNextEnabled];
}

- (BOOL)isGlassToolbarEnabled {
  return [ChromeEarlGreyAppInterface isGlassToolbarEnabled];
}

- (BOOL)isAppBarLayout {
  return [self isChromeNextEnabled] && ![self isRegularXRegularSizeClass] &&
         ![self isDuoFoldedLayout];
}

- (BOOL)isAimCobrowseWebSelectionSearchEnabled {
  return [ChromeEarlGreyAppInterface isAimCobrowseWebSelectionSearchEnabled];
}

#pragma mark - ContentSettings

- (ContentSetting)popupPrefValue {
  return [ChromeEarlGreyAppInterface popupPrefValue];
}

- (void)setPopupPrefValue:(ContentSetting)value {
  return [ChromeEarlGreyAppInterface setPopupPrefValue:value];
}

- (void)resetDesktopContentSetting {
  [ChromeEarlGreyAppInterface resetDesktopContentSetting];
}

- (void)setContentSetting:(ContentSetting)setting
    forContentSettingsType:(ContentSettingsType)type {
  [ChromeEarlGreyAppInterface setContentSetting:setting
                         forContentSettingsType:type];
}

#pragma mark - Keyboard utilities

- (NSInteger)registeredKeyCommandCount {
  return [ChromeEarlGreyAppInterface registeredKeyCommandCount];
}

- (void)simulatePhysicalKeyboardEvent:(NSString*)input
                                flags:(UIKeyModifierFlags)flags {
  [ChromeEarlGreyAppInterface simulatePhysicalKeyboardEvent:input flags:flags];
}

- (void)waitForKeyboardToAppear {
  // Disable the synchronization due to the infinite spinner. Without this, the
  // timer waits for the keyboard infinitely although the keyboard is already
  // visible.
  ScopedSynchronizationDisabler disabler;

  GREYCondition* waitForKeyboard = [GREYCondition
      conditionWithName:@"Wait for keyboard to appear"
                  block:^BOOL {
                    return [EarlGrey isKeyboardShownWithError:nil];
                  }];
  bool success =
      [waitForKeyboard waitWithTimeout:kWaitForActionTimeout.InSecondsF()
                          pollInterval:kDefaultPollInterval.InSecondsF()];
  EG_TEST_HELPER_ASSERT_TRUE(success, @"Keyboard didn't appear");
}

- (void)waitForKeyboardToDisappear {
  // Disable the synchronization due to the infinite spinner. Without this, the
  // timer waits for the keyboard to disappear infinitely although the keyboard
  // is not visible.
  ScopedSynchronizationDisabler disabler;

  GREYCondition* waitForKeyboard = [GREYCondition
      conditionWithName:@"Wait for keyboard to disappear"
                  block:^BOOL {
                    return ![EarlGrey isKeyboardShownWithError:nil];
                  }];
  bool success =
      [waitForKeyboard waitWithTimeout:kWaitForActionTimeout.InSecondsF()
                          pollInterval:kDefaultPollInterval.InSecondsF()];
  EG_TEST_HELPER_ASSERT_TRUE(success, @"Keyboard didn't dismiss");
}

#pragma mark - Default Utilities (EG2)

- (void)setUserDefaultsObject:(id)value forKey:(NSString*)defaultName {
  [ChromeEarlGreyAppInterface setUserDefaultsObject:value forKey:defaultName];
}

- (void)removeUserDefaultsObjectForKey:(NSString*)key {
  [ChromeEarlGreyAppInterface removeUserDefaultsObjectForKey:key];
}

- (id)userDefaultsObjectForKey:(NSString*)key {
  return [ChromeEarlGreyAppInterface userDefaultsObjectForKey:key];
}

- (void)setAppGroupCommandToSearchText:(NSString*)text {
  return [ChromeEarlGreyAppInterface setAppGroupCommandToSearchText:text];
}

- (void)setAppGroupCommandToIncognitoSearchText:(NSString*)text {
  return
      [ChromeEarlGreyAppInterface setAppGroupCommandToIncognitoSearchText:text];
}

#pragma mark - Pref Utilities (EG2)

- (void)commitPendingUserPrefsWrite {
  [ChromeEarlGreyAppInterface commitPendingUserPrefsWrite];
}

// Returns a base::Value representation of the requested pref.
- (std::optional<base::Value>)localStatePrefValue:(const std::string&)prefName {
  std::string jsonRepresentation =
      base::SysNSStringToUTF8([ChromeEarlGreyAppInterface
          localStatePrefValue:base::SysUTF8ToNSString(prefName)]);
  return base::JSONReader::Read(jsonRepresentation,
                                base::JSON_PARSE_CHROMIUM_EXTENSIONS);
}

- (bool)localStateBooleanPref:(const std::string&)prefName {
  std::optional<base::Value> value = [self localStatePrefValue:prefName];
  BOOL success = value && value->is_bool();
  EG_TEST_HELPER_ASSERT_TRUE(success, @"Expected bool");
  return success ? value->GetBool() : false;
}

- (int)localStateIntegerPref:(const std::string&)prefName {
  std::optional<base::Value> value = [self localStatePrefValue:prefName];
  BOOL success = value && value->is_int();
  EG_TEST_HELPER_ASSERT_TRUE(success, @"Expected int");
  return success ? value->GetInt() : 0;
}

- (void)setIntegerValue:(int)value
      forLocalStatePref:(const std::string&)prefName {
  [ChromeEarlGreyAppInterface
        setIntegerValue:value
      forLocalStatePref:base::SysUTF8ToNSString(prefName)];
}

- (void)setTimeValue:(base::Time)value
    forLocalStatePref:(const std::string&)UTF8PrefName {
  NSString* prefName = base::SysUTF8ToNSString(UTF8PrefName);
  return [ChromeEarlGreyAppInterface setTimeValue:value
                                forLocalStatePref:prefName];
}

- (void)setTimeValue:(base::Time)value
         forUserPref:(const std::string&)UTF8PrefName {
  NSString* prefName = base::SysUTF8ToNSString(UTF8PrefName);
  return [ChromeEarlGreyAppInterface setTimeValue:value forUserPref:prefName];
}

- (void)setStringValue:(const std::string&)UTF8Value
     forLocalStatePref:(const std::string&)UTF8PrefName {
  NSString* value = base::SysUTF8ToNSString(UTF8Value);
  NSString* prefName = base::SysUTF8ToNSString(UTF8PrefName);
  return [ChromeEarlGreyAppInterface setStringValue:value
                                  forLocalStatePref:prefName];
}

- (void)setBoolValue:(BOOL)value
    forLocalStatePref:(const std::string&)UTF8PrefName {
  NSString* prefName = base::SysUTF8ToNSString(UTF8PrefName);
  return [ChromeEarlGreyAppInterface setBoolValue:value
                                forLocalStatePref:prefName];
}

// Returns a base::Value representation of the requested pref.
- (std::optional<base::Value>)userPrefValue:(const std::string&)prefName {
  std::string jsonRepresentation =
      base::SysNSStringToUTF8([ChromeEarlGreyAppInterface
          userPrefValue:base::SysUTF8ToNSString(prefName)]);
  return base::JSONReader::Read(jsonRepresentation,
                                base::JSON_PARSE_CHROMIUM_EXTENSIONS);
}

- (bool)userBooleanPref:(const std::string&)prefName {
  std::optional<base::Value> value = [self userPrefValue:prefName];
  BOOL success = value && value->is_bool();
  EG_TEST_HELPER_ASSERT_TRUE(success, @"Expected bool");
  return success ? value->GetBool() : false;
}

- (int)userIntegerPref:(const std::string&)prefName {
  std::optional<base::Value> value = [self userPrefValue:prefName];
  BOOL success = value && value->is_int();
  EG_TEST_HELPER_ASSERT_TRUE(success, @"Expected int");
  return success ? value->GetInt() : 0;
}

- (double)userDoublePref:(const std::string&)prefName {
  std::optional<base::Value> value = [self userPrefValue:prefName];
  BOOL success = value && value->is_double();
  EG_TEST_HELPER_ASSERT_TRUE(success, @"Expected double");
  return success ? value->GetDouble() : 0.0;
}

- (std::string)userStringPref:(const std::string&)prefName {
  std::optional<base::Value> value = [self userPrefValue:prefName];
  BOOL success = value && value->is_string();
  EG_TEST_HELPER_ASSERT_TRUE(success, @"Expected string");
  return success ? value->GetString() : "";
}

- (void)setBoolValue:(BOOL)value forUserPref:(const std::string&)UTF8PrefName {
  NSString* prefName = base::SysUTF8ToNSString(UTF8PrefName);
  return [ChromeEarlGreyAppInterface setBoolValue:value forUserPref:prefName];
}

- (void)setStringValue:(NSString*)value
           forUserPref:(const std::string&)UTF8PrefName {
  NSString* prefName = base::SysUTF8ToNSString(UTF8PrefName);
  return [ChromeEarlGreyAppInterface setStringValue:value forUserPref:prefName];
}

- (void)setIntegerValue:(int)value
            forUserPref:(const std::string&)UTF8PrefName {
  NSString* prefName = base::SysUTF8ToNSString(UTF8PrefName);
  return [ChromeEarlGreyAppInterface setIntegerValue:value
                                         forUserPref:prefName];
}

- (void)setDoubleValue:(double)value
           forUserPref:(const std::string&)UTF8PrefName {
  NSString* prefName = base::SysUTF8ToNSString(UTF8PrefName);
  return [ChromeEarlGreyAppInterface setDoubleValue:value forUserPref:prefName];
}

- (bool)prefWithNameIsDefaultValue:(const std::string&)prefName {
  return [ChromeEarlGreyAppInterface
      prefWithNameIsDefaultValue:base::SysUTF8ToNSString(prefName)];
}

- (void)clearUserPrefWithName:(const std::string&)prefName {
  [ChromeEarlGreyAppInterface
      clearUserPrefWithName:base::SysUTF8ToNSString(prefName)];
}

- (void)resetBrowsingDataPrefs {
  return [ChromeEarlGreyAppInterface resetBrowsingDataPrefs];
}

- (void)resetDataForLocalStatePref:(const std::string&)prefName {
  return [ChromeEarlGreyAppInterface
      resetDataForLocalStatePref:base::SysUTF8ToNSString(prefName)];
}

#pragma mark - Pasteboard Utilities (EG2)

- (void)verifyStringCopied:(NSString*)text {
  ConditionBlock condition = ^{
    NSArray<NSString*>* pasteboardStrings =
        [ChromeEarlGreyAppInterface pasteboardStrings];
    for (NSString* paste in pasteboardStrings) {
      if ([paste containsString:text]) {
        return true;
      }
    }

    return false;
  };
  GREYAssert(base::test::ios::WaitUntilConditionOrTimeout(kWaitForActionTimeout,
                                                          condition),
             @"Waiting for '%@' to be copied to pasteboard.", text);
}

- (BOOL)pasteboardHasImages {
  return [ChromeEarlGreyAppInterface pasteboardHasImages];
}

- (GURL)pasteboardURL {
  NSString* absoluteString = [ChromeEarlGreyAppInterface pasteboardURLSpec];
  return absoluteString ? GURL(base::SysNSStringToUTF8(absoluteString))
                        : GURL();
}

- (void)clearPasteboard {
  [ChromeEarlGreyAppInterface clearPasteboard];
}

- (void)copyTextToPasteboard:(NSString*)text {
  [ChromeEarlGreyAppInterface copyTextToPasteboard:text];
}

- (void)copyLinkAsURLToPasteBoard:(NSString*)link {
  [ChromeEarlGreyAppInterface copyLinkAsURLToPasteBoard:link];
}

- (void)copyImageToPasteboard:(UIImage*)image {
  [ChromeEarlGreyAppInterface
      copyImageToPasteboard:UIImagePNGRepresentation(image)];
  bool copied = WaitUntilConditionOrTimeout(base::Seconds(5), ^bool {
    return [self pasteboardHasImages];
  });

  // Wait for the image to be copied.
  GREYAssertTrue(copied, @"Copying image failed");
}

#pragma mark - Context Menus Utilities (EG2)

- (void)verifyCopyLinkActionWithText:(NSString*)text {
  [ChromeEarlGreyAppInterface clearPasteboardURLs];
#if TARGET_OS_SIMULATOR
  // Synchronization off due to an infinite spinner.
  ScopedSynchronizationDisabler disabler;
#endif
  [[EarlGrey selectElementWithMatcher:CopyLinkButton()]
      performAction:grey_tap()];
  [self verifyStringCopied:text];
}

- (void)verifyOpenInNewTabActionWithURL:(const GURL&)URL {
#if TARGET_OS_SIMULATOR
  // Synchronization off due to an infinite spinner.
  ScopedSynchronizationDisabler disabler;
#endif

  // Check tab count prior to execution.
  NSUInteger oldRegularTabCount = [ChromeEarlGreyAppInterface mainTabCount];
  NSUInteger oldIncognitoTabCount =
      [ChromeEarlGreyAppInterface incognitoTabCount];

  [[EarlGrey selectElementWithMatcher:OpenLinkInNewTabButton()]
      performAction:grey_tap()];

  [self waitForMainTabCount:oldRegularTabCount + 1];
  [self waitForIncognitoTabCount:oldIncognitoTabCount];
  [self waitForWebStateVisibleURL:URL];
}

- (void)verifyOpenInNewWindowActionWithContent:(const std::string&)content {
  [ChromeEarlGrey waitForForegroundWindowCount:1];
  [[EarlGrey selectElementWithMatcher:OpenLinkInNewWindowButton()]
      performAction:grey_tap()];
  [ChromeEarlGrey waitForForegroundWindowCount:2];
  [ChromeEarlGrey waitForWebStateContainingText:content inWindowWithNumber:1];
}

- (void)verifyOpenInIncognitoActionWithURL:(const GURL&)URL {
  // Check tab count prior to execution.
  NSUInteger oldRegularTabCount = [ChromeEarlGreyAppInterface mainTabCount];
  NSUInteger oldIncognitoTabCount =
      [ChromeEarlGreyAppInterface incognitoTabCount];

  // Synchronization off due to an infinite spinner.
  ScopedSynchronizationDisabler disabler;

  [[EarlGrey selectElementWithMatcher:OpenLinkInIncognitoButton()]
      performAction:grey_tap()];

  [self waitForIncognitoTabCount:oldIncognitoTabCount + 1];
  [self waitForMainTabCount:oldRegularTabCount];
  [self waitForWebStateVisibleURL:URL];
}

// Dismisses the Activity View by tapping outside of its bounds.
- (void)dismissActivityViewByTappingOutside:(XCUIApplication*)application {
  if (@available(iOS 26, *)) {
    if (TapOutsideActivityViewPopover(application)) {
      return;
    }
  }

  // Before iOS 26, tapping the window center dismisses the Activity View. A
  // point computed from the container frame does not work there, because on
  // iOS 18 iPhones the container spans the whole screen.
  [[EarlGrey selectElementWithMatcher:grey_keyWindow()]
      performAction:grey_tap()];
}

- (void)verifyShareActionWithURL:(const GURL&)URL
                       pageTitle:(NSString*)pageTitle {
  // Synchronization off due to an infinite spinner.
  ScopedSynchronizationDisabler disabler;

  [[EarlGrey selectElementWithMatcher:ShareButton()] performAction:grey_tap()];

  NSString* hostString = base::SysUTF8ToNSString(URL.GetHost());
  XCUIApplication* currentApplication = [[XCUIApplication alloc] init];
  XCUIElementQuery* elementsQuery =
      [currentApplication descendantsMatchingType:XCUIElementTypeAny];
  BOOL hostStringPresent =
      [[elementsQuery matchingIdentifier:hostString].firstMatch
          waitForExistenceWithTimeout:kWaitForUIElementTimeout.InSecondsF()];
  BOOL pageTitlePresent =
      [[elementsQuery matchingIdentifier:pageTitle].firstMatch
          waitForExistenceWithTimeout:kWaitForUIElementTimeout.InSecondsF()];
  GREYAssert(hostStringPresent || pageTitlePresent,
             @"Either hostString %d or pageTitle %d was not present",
             hostStringPresent, pageTitlePresent);

  [self dismissActivityViewByTappingOutside:currentApplication];

  [self verifyActivitySheetNotVisible];
}

#pragma mark - Unified consent utilities

- (void)setURLKeyedAnonymizedDataCollectionEnabled:(BOOL)enabled {
  return [ChromeEarlGreyAppInterface
      setURLKeyedAnonymizedDataCollectionEnabled:enabled];
}

#pragma mark - Watcher utilities

- (void)stopWatcher {
  [ChromeEarlGreyAppInterface stopWatcher];
}

#pragma mark - Default Browser Promo Utilities

- (void)clearDefaultBrowserPromoData {
  [ChromeEarlGreyAppInterface clearDefaultBrowserPromoData];
}

#pragma mark - ActivitySheet utilities

- (void)verifyActivitySheetVisible {
  NSError* error = nil;
  GREYAssert([EarlGrey activitySheetPresentWithError:&error],
             @"Activity sheet not visible");
}

- (void)verifyActivitySheetNotVisible {
  NSError* error = nil;
  // Note that -activitySheetAbsentWithError's return value is incorrect, so
  // only check the error.
  [EarlGrey activitySheetAbsentWithError:&error];
  EG_TEST_HELPER_ASSERT_NO_ERROR(error);
}

- (void)verifyTextNotVisibleInActivitySheetWithID:(NSString*)text {
  NSError* error = nil;
  GREYAssert([EarlGrey activitySheetPresentWithError:&error],
             @"Activity sheet not visible");
  XCUIApplication* currentApplication = [[XCUIApplication alloc] init];
  XCUIElement* activitySheet =
      currentApplication.otherElements[@"ActivityListView"];
  XCUIElementQuery* activityTexts =
      [activitySheet descendantsMatchingType:XCUIElementTypeStaticText];
  XCUIElement* staticText =
      [activityTexts elementMatchingType:XCUIElementTypeStaticText
                              identifier:text];
  GREYAssert(!staticText.exists, @"staticText %@ visible", text);
}

- (void)verifyTextVisibleInActivitySheetWithID:(NSString*)text {
  NSError* error = nil;
  GREYAssert([EarlGrey activitySheetPresentWithError:&error],
             @"Activity sheet not visible");

  XCUIApplication* currentApplication = [[XCUIApplication alloc] init];
  XCUIElement* activitySheet =
      currentApplication.otherElements[@"ActivityListView"];
  XCUIElementQuery* activityTexts =
      [activitySheet descendantsMatchingType:XCUIElementTypeStaticText];
  XCUIElement* staticText =
      [activityTexts elementMatchingType:XCUIElementTypeStaticText
                              identifier:text];
  GREYAssert(staticText.exists, @"staticText %@ not visible", text);
}

- (void)tapButtonInActivitySheetWithID:(NSString*)buttonLabel {
  NSError* error = nil;
  GREYAssertTrue([EarlGrey tapButtonInActivitySheetWithId:buttonLabel
                                                    error:&error],
                 @"Button %@ not present in activity sheet", buttonLabel);
  EG_TEST_HELPER_ASSERT_NO_ERROR(error);
}

- (void)tapMoreOptionButtonInActivitySheet {
  // Do nothing if iOS version is lower than 26.0 since "more" or "view more"
  // option button might not exist in the activity sheet.
  if (!@available(iOS 26.0, *)) {
    return;
  }

  NSString* buttonId = @"More";
  // After 26.4, the button Id changed from "More" to "View More".
  if (@available(iOS 26.4, *)) {
    buttonId = @"View More";
  }

  XCUIApplication* currentApplication = [[XCUIApplication alloc] init];
  XCUIElementQuery* more_buttons =
      [[currentApplication staticTexts] matchingIdentifier:buttonId];
  if (more_buttons.count == 2) {
    // There are two "More" buttons, select the one at the bottom.
    XCUIElement* more_button_0 = [more_buttons elementBoundByIndex:0];
    XCUIElement* more_button_1 = [more_buttons elementBoundByIndex:1];
    XCUIElement* more_button =
        more_button_0.frame.origin.y > more_button_1.frame.origin.y
            ? more_button_0
            : more_button_1;
    [more_button tap];
  } else if (more_buttons.count == 1) {
    XCUIElement* more_button = [more_buttons elementBoundByIndex:0];
    [more_button tap];
  } else {
    GREYAssertTrue(
        false,
        @"Unexpected number of \"More\" or \"View More\" button found in "
        @"ActivitySheet, found %lu button(s)",
        (unsigned long)more_buttons.count);
  }
}

- (void)closeActivitySheet {
  if ([ChromeEarlGrey isIPadIdiom]) {
    // Tap the button outside the activity sheet to dismiss the popover on iPad.
    [[EarlGrey selectElementWithMatcher:chrome_test_util::ToolsMenuButton()]
        performAction:grey_tap()];
  } else {
    // On iOS 27, the Activity View can be a popover over a sheet (e.g. in the
    // credential export flow), which EarlGrey fails to close.
    if (@available(iOS 27, *)) {
      if (TapOutsideActivityViewPopover([[XCUIApplication alloc] init])) {
        return;
      }
    }
    GREYAssertTrue([EarlGrey closeActivitySheetWithError:nil],
                   @"Failed to close the activity sheet");
  }
}

#pragma mark - First Run Utilities

- (void)writeFirstRunSentinel {
  [ChromeEarlGreyAppInterface writeFirstRunSentinel];
}

- (void)removeFirstRunSentinel {
  [ChromeEarlGreyAppInterface removeFirstRunSentinel];
}

- (bool)hasFirstRunSentinel {
  return [ChromeEarlGreyAppInterface hasFirstRunSentinel];
}

#pragma mark - Post Restore Utilities

- (void)writeDeviceRestoreSentinel {
  [ChromeEarlGreyAppInterface writeDeviceRestoreSentinel];
}

- (void)removeDeviceRestoreSentinel {
  [ChromeEarlGreyAppInterface removeDeviceRestoreSentinel];
}

#pragma mark - Notification Utilities

- (void)requestTipsNotification:(TipsNotificationType)type {
  return [ChromeEarlGreyAppInterface requestTipsNotification:type];
}

#pragma mark - Shared Tab Groups Utilities

- (NSError*)waitForMessagingBackendServiceInitialized {
  return [ChromeEarlGreyAppInterface waitForMessagingBackendServiceInitialized];
}

#pragma mark - Reader mode Utilities

- (BOOL)showReaderModeAndWaitUntilReaderModeWebStateIsReady {
  [ReaderModeAppInterface showReaderMode];
  // For the Reader mode WebState to be ready, distillation must complete
  // (JavaScript completion) and the distilled content must be loaded in to the
  // Reader mode WebState (page load).
  constexpr base::TimeDelta timeout =
      kWaitForJSCompletionTimeout + kWaitForPageLoadTimeout;
  return WaitUntilConditionOrTimeout(timeout, ^bool {
    return [ReaderModeAppInterface readerModeWebStateIsReady];
  });
}

- (void)hideReaderMode {
  [ReaderModeAppInterface hideReaderMode];
}

- (void)openNewTabWithURL:(NSString*)url textFragment:(NSString*)textFragment {
  [ChromeEarlGreyAppInterface openNewTabWithURL:url textFragment:textFragment];
}

- (void)openSendTabToSelfNewTabWithURL:(NSString*)url
                          textFragment:(NSString*)textFragment
                             entryGUID:(NSString*)guid {
  [ChromeEarlGreyAppInterface openSendTabToSelfNewTabWithURL:url
                                                textFragment:textFragment
                                                   entryGUID:guid];
}

- (void)openSendTabToSelfNewBackgroundTabWithURL:(NSString*)url
                                    textFragment:(NSString*)textFragment
                                       entryGUID:(NSString*)guid {
  [ChromeEarlGreyAppInterface
      openSendTabToSelfNewBackgroundTabWithURL:url
                                  textFragment:textFragment
                                     entryGUID:guid];
}

- (void)waitForViewToStopAnimatingWithAccessibilityID:(NSString*)accessibilityID
                                              timeout:(base::TimeDelta)timeout {
  bool matched = WaitForAppInterfaceCondition(
      timeout, [ChromeEarlGreyAppInterface
                   prepareConditionForViewToStopAnimatingWithAccessibilityID:
                       accessibilityID]);
  NSString* errorString =
      [NSString stringWithFormat:@"View with ID %@ did not stop animating",
                                 accessibilityID];
  EG_TEST_HELPER_ASSERT_TRUE(matched, errorString);
}

@end
