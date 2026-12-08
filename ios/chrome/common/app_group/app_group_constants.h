// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_COMMON_APP_GROUP_APP_GROUP_CONSTANTS_H_
#define IOS_CHROME_COMMON_APP_GROUP_APP_GROUP_CONSTANTS_H_

#import <Foundation/Foundation.h>

// Constants that are shared between apps belonging to the chrome iOS app group.
// They are mainly used for communication between applications in the group.
namespace app_group {

// The different types of outcome used for UMA and created by the open
// extension.
// The entries should not be removed or reordered.
// Also add the name of the enum and histogram.
enum class OpenExtensionOutcome : NSInteger {
  kSuccess = 0,
  kInvalid = 1,
  kFailureInvalidURL = 2,
  kFailureURLNotFound = 3,
  kFailureOpenInNotFound = 4,
  kFailureUnsupportedScheme = 5,
  kMaxValue = kFailureUnsupportedScheme,
};

// The different types of item that can be created by the share extension.
enum ShareExtensionItemType {
  READING_LIST_ITEM = 0,
  BOOKMARK_ITEM,
  OPEN_IN_CHROME_ITEM,
  OPEN_IN_CHROME_INCOGNITO_ITEM,
  IMAGE_SEARCH_ITEM,
  TEXT_SEARCH_ITEM,
  INCOGNITO_IMAGE_SEARCH_ITEM,
  INCOGNITO_TEXT_SEARCH_ITEM
};

// The key of a preference containing a dictionary of capabilities supported by
// the current version of Chrome.
extern NSString* const kChromeCapabilitiesPreference;

// ---- Chrome capabilities -----
// Show default browser promo capability.
extern NSString* const kChromeShowDefaultBrowserPromoCapability;

// Capability declaring whether the current version of Chrome supports AI
// summarization.
extern NSString* const kChromeSupportsAISummarizationCapability;

// Capability declaring whether the active user is eligible for Gemini.
extern NSString* const kChromeUserIsEligibleForGeminiCapability;

// Capability declaring a list of supported bundle IDs that can open incognito
// links in chrome.
extern NSString* const kChromeSupportOpenLinksParametersFromCapability;

// Capability declaring whether the current version of Chrome supports remote
// actor credential sharing.
extern NSString* const kChromeSupportsRemoteActorCredentialSharingCapability;

// Capability declaring whether the current version of Chrome supports saving
// new credentials in the remote actor credential sharing flow.
extern NSString* const
    kChromeSupportsRemoteActorCredentialSharingSaveNewCredentialCapability;

// Capability declaring whether the current version of Chrome supports uploading
// newly saved credentials to Passbox in the remote actor credential sharing
// flow.
extern NSString* const
    kChromeSupportsRemoteActorCredentialSharingUploadNewCredentialCapability;

// Capability declaring whether the current version of Chrome supports
// pre-consented auto-sharing in the remote actor credential sharing flow.
extern NSString* const
    kChromeSupportsRemoteActorCredentialSharingAlreadyConsentedCapability;

// Share default browser promo status capability.
extern NSString* const kChromeSupportShareDefaultBrowserStatusCapability;

// The x-callback-url indicating that an application in the group requires a
// command.
extern const char kChromeAppGroupXCallbackCommand[];

// The gaid id query name to add to a given URL.
extern const char kGaiaIDQueryItemName[];

// The key of a preference containing a dictionary of field trial values needed
// in extensions.
extern NSString* const kChromeExtensionFieldTrialPreference;

// The key of a preference containing a dictionary containing app group command
// parameters.
extern const char kChromeAppGroupCommandPreference[];

// The key in kChromeAppGroupCommandPreference containing the ID of the
// application requesting a x-callback-url command.
extern const char kChromeAppGroupCommandAppPreference[];

// The key in kChromeAppGroupCommandPreference containing the command requested
// by `kChromeAppGroupCommandAppPreference`.
extern const char kChromeAppGroupCommandCommandPreference[];

// The command to open a URL. Parameter must contain the URL.
extern const char kChromeAppGroupOpenURLCommand[];

// The command to open a URL in incognito. Parameter must contain the URL.
extern NSString* const kChromeAppGroupOpenURLInIcognitoCommand;

// The command to search some text. Parameter must contain the text.
extern const char kChromeAppGroupSearchTextCommand[];

// The command to search some text in incognito. Parameter must contain the
// text.
extern NSString* const kChromeAppGroupIncognitoSearchTextCommand;

// The command to search an image. Data parameter must contain the image.
extern const char kChromeAppGroupSearchImageCommand[];

// The command to search an image in incognito. Data parameter must contain the
// image.
extern NSString* const kChromeAppGroupIncognitoSearchImageCommand;

// The command to trigger a voice search.
extern const char kChromeAppGroupVoiceSearchCommand[];

// The command to open a new tab.
extern const char kChromeAppGroupNewTabCommand[];

// The command to focus the omnibox.
extern const char kChromeAppGroupFocusOmniboxCommand[];

// The command to open an incognito search.
extern const char kChromeAppGroupIncognitoSearchCommand[];

// The command to open the QR Code scanner.
extern const char kChromeAppGroupQRScannerCommand[];

// The command to open Lens.
extern const char kChromeAppGroupLensCommand[];

// The command to open the Password Manager's search page.
extern const char kChromeAppGroupSearchPasswordsCommand[];

// The key in kChromeAppGroupCommandPreference containing a NSDate at which
// `kChromeAppGroupCommandAppPreference` issued the command.
extern const char kChromeAppGroupCommandTimePreference[];

// The timeout after which an app group command is considered expired (in
// seconds).
extern const NSTimeInterval kAppGroupCommandTimeout;

// The key in kChromeAppGroupCommandPreference containing the text use for the
// command if it requires one. This could be a URL, a string, etc.
extern const char kChromeAppGroupCommandTextPreference[];

// The key in kChromeAppGroupCommandPreference containing the data to use for
// the command if it requires one. This could be an image, etc.
extern const char kChromeAppGroupCommandDataPreference[];

// The key in kChromeAppGroupCommandPreference containing the index to open for
// if the command requires one.
extern const char kChromeAppGroupCommandIndexPreference[];

// The key of a preference containing whether the current default search engine
// supports Search by Image.
extern const char kChromeAppGroupSupportsSearchByImage[];

// The key of a preference containing whether Google is the default search
// engine.
extern const char kChromeAppGroupIsGoogleDefaultSearchEngine[];

// The key of a preference containing whether the home screen widget should show
// a shortcut to Lens instead of the QR scanner if Google is the default search
// provider.
extern const char kChromeAppGroupEnableLensInWidget[];

// The key of a preference containing Chrome client ID reported in the metrics
// client ID. If the user does not opt in, this value must be cleared from the
// shared user defaults.
extern const char kChromeAppClientID[];

// The key of a preference containing the timestamp when the user enabled
// metrics reporting.
extern const char kUserMetricsEnabledDate[];

// The seven keys of the items sent by the share extension to Chrome (source,
// URL, title, date, cancel, type, gaiaID).
extern NSString* const kShareItemSource;
extern NSString* const kShareItemURL;
extern NSString* const kShareItemTitle;
extern NSString* const kShareItemDate;
extern NSString* const kShareItemCancel;
extern NSString* const kShareItemType;
extern NSString* const kShareItemGaiaID;

// The value used by Chrome Share extension in `kShareItemSource`.
extern NSString* const kShareItemSourceShareExtension;

// The values used by Chrome extensions in
// `kChromeAppGroupCommandAppPreference`.
extern NSString* const kOpenCommandSourceShareExtension;
extern NSString* const kOpenCommandSourceCredentialsExtension;
extern NSString* const kOpenCommandSourceOpenExtension;

// NSUserDefaults key containing a dictionary with most visited sites data for a
// given gaiaID. Used by the Shortcuts Widget.
extern NSString* const kSuggestedItemsForMultiprofile;
// NSUserDefaults key containing the last modification date. Used by
// the Shortcuts Widget.
extern NSString* const kSuggestedItemsLastModificationDateForMultiprofile;

// The current epoch time, on the first run of chrome on this machine. It is set
// once and must be attached to metrics reports forever thereafter.
extern const char kInstallDate[];

// The brand code string associated with the install. This brand code will be
// added to metrics logs.
extern const char kBrandCode[];

// The five keys of the outcomes by the open extension to Chrome (Success,
// FailureInvalidURL, FailureURLNotFound, FailureOpenInNotFound,
// FailureUnsupportedScheme).
extern NSString* const kOpenExtensionOutcomeSuccess;
extern NSString* const kOpenExtensionOutcomeFailureInvalidURL;
extern NSString* const kOpenExtensionOutcomeFailureURLNotFound;
extern NSString* const kOpenExtensionOutcomeFailureOpenInNotFound;
extern NSString* const kOpenExtensionOutcomeFailureUnsupportedScheme;

// A key in the application group NSUserDefault that contains
// the outcomes of the Open Extension.
extern NSString* const kOpenExtensionOutcomes;

// Name of NSUserDefault key containing info about registered profiles to be
// passed to widgets.
extern NSString* const kAccountsOnDevice;
// Names of keys in dictionary saved in kAccountsOnDevice for the email.
extern NSString* const kEmail;
// Names of keys in dictionary saved in kAccountsOnDevice for the name or an
// empty string.
extern NSString* const kFullName;
// Key used to save info for widgets when no account is signed-in.
extern NSString* const kNoAccount;
// Key used to save info for widgets when used with default account (the same
// account used in the app).
extern NSString* const kDefault;

// Supported bundle IDs for opening incognito links in Chrome.
extern NSString* const kYoutubeBundleID;

// Stores in NSUserDefaults info about the latest changed primary account for
// all profiles. Empty if last operation was a sign-out.
extern NSString* const kPrimaryAccount;

// Key used to store loaded, signed-in, policy-eligible profiles' hashed GAIA
// IDs (Base64-encoded SHA-256) in the common App Group NSUserDefaults. Stored
// as an empty array if no profiles are eligible. Read externally by the Gemini
// iOS app before initiating remote actor credential sharing.
extern NSString* const kChromeActiveGaiaIDHashesPreference;

// Key used to store whether Chrome is likely the default browser.
extern NSString* const kChromeLikelyDefaultBrowser;
// Key used to store the timestamp when the default browser status was updated.
extern NSString* const kChromeLikelyDefaultBrowserUpdateTimestamp;

// Key to store GMO/SKO install attribution data in shared user defaults.
extern NSString* const kGMOSKOInstallAttribution;

// Key to store install attribution data from the App Preview in shared user
// defaults.
extern NSString* const kAppPreviewInstallAttribution;

// Conversion helpers between keys and OpenExtensionOutcome.
NSString* KeyForOpenExtensionOutcomeType(OpenExtensionOutcome);
OpenExtensionOutcome OutcomeTypeFromKey(NSString*);

// Gets the application group.
NSString* ApplicationGroup();

// Gets the common application group.
NSString* CommonApplicationGroup();

// Gets the legacy share extension folder URL.
// This folder is deprecated and will be removed soon. Please do not add items
// to it.
// TODO(crbug.com/41303853): Remove this value.
NSURL* LegacyShareExtensionItemsFolder();

// Gets the shared folder URL containing commands from other applications.
NSURL* ExternalCommandsItemsFolder();

// Gets the shared folder URL in which favicons used by the shortcuts widget are
// stored.
NSURL* ShortcutsWidgetFaviconsFolder();

// Gets the shared folder URL in which avatar used by the widgets are
// stored.
NSURL* WidgetsAvatarFolder();

// Gets the shared folder URL in which favicon attributes used by the credential
// provider extensions are stored.
NSURL* SharedFaviconAttributesFolder();

// Gets the shared folder URL in which Crashpad reports are stored.
NSURL* CrashpadFolder();

// Returns an autoreleased pointer to the shared user defaults if an
// application group is defined for the application and its extensions.
// If not (i.e. on simulator, or if entitlements do not allow it) returns
// [NSUserDefaults standardUserDefaults].
NSUserDefaults* GetGroupUserDefaults();

// Returns an autoreleased pointer to the shared user defaults if a group is
// defined for the application and other application of the same developer. If
// not (i.e. on simulator, or if entitlements do not allow it) returns
// [NSUserDefaults standardUserDefaults].
NSUserDefaults* GetCommonGroupUserDefaults();

}  // namespace app_group

#endif  // IOS_CHROME_COMMON_APP_GROUP_APP_GROUP_CONSTANTS_H_
