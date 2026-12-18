// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_TEST_EARL_GREY_TEST_SWITCHES_H_
#define IOS_CHROME_TEST_EARL_GREY_TEST_SWITCHES_H_

namespace test_switches {

// Switch used to force the use of the real SystemIdentityManager for EarlGrey
// tests (i.e. the one returned by the provider API). If not specified, a fake
// SystemIdentityManager is installed for all EarlGrey tests.
extern const char kForceRealSystemIdentityManager[];

// Switch used to add identities when starting the fake SystemIdentityManager.
// The value comes from `+[FakeSystemIdentity encodeIdentitiesToBase64:]`.
// Alternatively, if no value is passed, `fakeIdentity1` is used by default.
//
// Ignored if kForceRealSystemIdentityManager is used.
extern const char kAddFakeIdentitiesAtStartup[];

// Sets the Gaia ID of the preferred account for switching returned by the test
// `signin::AccountPreviewDataService`.
inline constexpr char kPreferredAccountForSwitchingGaiaId[] =
    "preferred-account-for-switching-gaia-id";

// Switch used to simulate a post device restore in EG tests.
extern const char kSimulatePostDeviceRestore[];

// Switch used to enable FakeTabGroupSyncService for testing.
extern const char kEnableFakeTabGroupSyncService[];

// Switch used to enable FakeExtensionService for testing.
extern const char kEnableFakeExtensionService[];

// Switch used to install `crypto::ScopedFakeUnexportableKeyProvider` globally
// for the entire app process (affecting all callers of
// `crypto::GetUnexportableKeyProvider()`, not only client certificates) and
// configure a test keychain access group for client certificate provisioning
// in EarlGrey tests (iOS Simulator has no Secure Enclave). Note: software keys
// hit `NOTREACHED()` in `GetSecKeyRef()`, so this switch only supports
// provisioning and status inspection (`GetCurrentStatus()` /
// `chrome://connectors-internals`), not `SecIdentityRef` creation
// (`GetManagedIdentityIOS()` / mTLS client auth).
inline constexpr char kEnableFakeUnexportableKeyProvider[] =
    "enable-fake-unexportable-key-provider";

// Switch used to enable FakeChromeLensViewFinderController for testing.
extern const char kEnableFakeLensViewFinder[];

// Switch used to force the status of fetching the Google Family for the user in
// Earl Grey tests. If not specified, unknown status is retuned for all tests.
extern const char kFamilyStatus[];

// Switch used to enable a certain IPH for testing. The value should be the IPH
// feature to enable. Leave blank/empty value to enable all IPH in testing.
extern const char kEnableIPH[];

// Switch used to install a mock ShoppingService.
extern const char kMockShoppingService[];

// Switch used to indicate that the test will run with minimal UI.
extern const char kLoadMinimalAppUI[];

// Switch to use the default infobar duration instead a longer one for EGTests.
extern const char kUseDefaultInfobarDuration[];

// Switch used to override the delay before taps on autofill suggestions are
// accepted in EGTests, in milliseconds. Omit the value to use the production
// default delay.
extern const char kOverrideIgnoreEarlyTapsOnSuggestionsDurationMs[];

// Switch used to pause the application startup sequence at the background
// initialization stage (AppInitStage::kBrowserObjectsForBackgroundHandlers),
// keeping connected scenes in the background, to simulate background launch
// conditions.
extern const char kPauseStartupAtBackgroundStage[];

// Switch used to simulate opening an external URL via
// `UISceneConnectionOptions.URLContexts` on cold start.
extern const char kTestOpenURLAtStartup[];

// Switch used to simulate continuing an `NSUserActivity` with the given
// `activityType` via `UISceneConnectionOptions.userActivities` on cold start.
extern const char kTestUserActivityTypeAtStartup[];

// Switch used to set the URL on the cold-start `NSUserActivity` (and its
// `INInteraction` intent, if applicable) specified by
// `kTestUserActivityTypeAtStartup`.
extern const char kTestUserActivityURLAtStartup[];

// Switch used to simulate a home screen quick action shortcut item with the
// given `type` via `UISceneConnectionOptions.shortcutItem` on cold start.
extern const char kTestShortcutItemAtStartup[];

}  // namespace test_switches

#endif  // IOS_CHROME_TEST_EARL_GREY_TEST_SWITCHES_H_
