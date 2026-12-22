// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTOFILL_TEST_AUTOFILL_APP_INTERFACE_H_
#define IOS_CHROME_BROWSER_AUTOFILL_TEST_AUTOFILL_APP_INTERFACE_H_

#import <Foundation/Foundation.h>

#import "base/time/time.h"

// CreditCardSaveManager events that can be waited on by the IOSTestEventWaiter.
// Name reflects the observer method that is triggering this event.
enum CreditCardSaveManagerObserverEvent : int {
  kOnOfferLocalSaveCalled,
  kOnDecideToRequestUploadSaveCalled,
  kOnReceivedGetUploadDetailsResponseCalled,
  kOnSentUploadCardRequestCalled,
  kOnReceivedUploadCardResponseCalled,
  kOnStrikeChangeCompleteCalled,
  kOnShowCardSavedFeedbackCalled
};

// AutofillAppInterface contains the app-side
// implementation for helpers. These helpers are compiled into
// the app binary and can be called from either app or test code.
@interface AutofillAppInterface : NSObject

#pragma mark - Personal Data Manager and Autofill Profiles

// Removes all credentials stored in the profile store.
+ (void)clearProfilePasswordStore;

// Saves an example form in the profile store.
+ (void)saveExamplePasswordFormToProfileStore;

// Returns the number of profiles (addresses) in the data manager.
+ (NSInteger)profilesCount;

// Returns YES if the profile at `index` is saved to the account.
+ (BOOL)isAccountProfileAtIndex:(NSInteger)index;

// Clears the profiles (addresses) in the data manager.
+ (void)clearProfilesStore;

// Saves a sample profile (address) in the data manager.
+ (void)saveExampleProfile;

// Saves a sample account profile (address) in the data manager.
+ (void)saveExampleAccountProfile;

// Saves a sample account profile (address) with Home record type in the data
// manager.
+ (void)saveExampleHomeAndWorkAccountProfile;

// Saves a sample account name and email profile in the data manager.
+ (void)saveExampleAccountNameEmailProfile;

// Returns the name of the sample profile.
+ (NSString*)exampleProfileName;

// Returns the street address of the sample profile.
+ (NSString*)exampleProfileAddress;

// Returns the city of the sample profile.
+ (NSString*)exampleProfileCity;

// Returns the state of the sample profile.
+ (NSString*)exampleProfileState;

// Returns the zip code of the sample profile.
+ (NSString*)exampleProfileZip;

// Waits until all expected events are triggered. Returns YES if all expected
// events were triggered before the timeout.
+ (BOOL)waitForEvents [[nodiscard]];

#pragma mark - Credit Cards, Reauthentication, and Fake Server

// Saves an example form in the store for the passed `URLSpec`.
+ (void)savePasswordFormForURLSpec:(NSString*)URLSpec;

// Saves an example form with a backup password in the store for the passed
// `URLSpec`.
+ (void)savePasswordFormWithBackupForURLSpec:(NSString*)URLSpec;

// Removes the locally stored credit cards.
+ (void)clearCreditCardStore;

// Clears all server data including server cards.
+ (void)clearAllServerDataForTesting;

// Saves a local credit card that doesn't require CVC to be used.
// Returns the `card.NetworkAndLastFourDigits` of the card used in the UIs.
+ (NSString*)saveLocalCreditCard;

// Saves a local credit card that requires CVC to be used.
// Returns the `card.NetworkAndLastFourDigits` of the card used in the UIs.
+ (NSString*)saveLocalCreditCardWithCvc;

// Returns the number of credit cards in the local store.
+ (NSInteger)localCreditCount;

// Returns the cardholder name of the sample local credit card.
+ (NSString*)exampleCreditCardName;

// Returns the credit card number of the sample local credit card.
+ (NSString*)exampleCreditCardNumber;

// Saves a masked credit card that requires CVC to be used.
// Returns the `card.NetworkAndLastFourDigits` of the card used in the UIs.
+ (NSString*)saveMaskedCreditCard;

// Saves a masked credit card which is enrolled to create a Virtual Card.
// No current CVC auth required.
// Returns the `card.NetworkAndLastFourDigits` of the card used in the UIs.
+ (NSString*)saveMaskedCreditCardEnrolledInVirtualCard;

// Saves a masked credit card which is enrolled in CardInfoRetrieval.
// No current CVC auth required.
// Returns the `card.NetworkAndLastFourDigits` of the card used in the UIs.
+ (NSString*)saveMaskedCreditCardEnrolledInCardInfoRetrieval;

// The functions below are helpers for the SaveCardInfobarEGTest that requires
// observing autofill events in the app process.
// FakeCreditCardServer is an object instantiated in the app process that
// will observe the needed events.
// Creates a FakeCreditCardServer object and call SetUp on it.
// This will register event observer and test URL loader and histogram tester.
+ (void)setUpFakeCreditCardServer;

// Tear down the FakeCreditCardServer, unregister it and delete it.
+ (void)tearDownFakeCreditCardServer;

// Clears the virtual card enrollment strike data.
+ (void)clearVirtualCardEnrollmentStrikes;

// Sets the Autofill `events` that are expected to be triggered within
// `timeout`.
+ (void)resetEventWaiterForEvents:(NSArray*)events
                          timeout:(base::TimeDelta)timeout;

// Sets the next `response` of the payments server for `request` with HTTP
// error code `error`.
+ (void)setPaymentsResponse:(NSString*)response
                 forRequest:(NSString*)request
              withErrorCode:(int)error;

// Clear all existing fake response.
+ (void)clearPaymentsResponses;

// Sets a fake access token to bypass the token fetch request.
+ (void)setAccessToken;

// Sets the `max` number of times the user refused to save `card`.
+ (void)setFormFillMaxStrikes:(int)max forCard:(NSString*)card;

// Returns the risk data for payments.
+ (NSString*)paymentsRiskData;

// Sets the `riskData` for payments.
+ (void)setPaymentsRiskData:(NSString*)riskData;

// Make it that we consider the credit card form to be a secure in the current
// context. This will allow us to fill the textfields on the web page. We only
// want to use this for tests.
+ (void)considerCreditCardFormSecureForTesting;

// Configures whether the mandatory reauth preference is `enabled`.
+ (void)setMandatoryReauthEnabled:(BOOL)enabled;

// Sets whether the CVC storage preference is `enabled`.
+ (void)setPaymentCvcStorageEnabled:(BOOL)enabled;

// Waits until a form is cached in the AutofillManager. Returns YES if a form is
// cached before the timeout.
+ (BOOL)waitForFormToBeCachedInMainFrame;

// Waits until a form is cached in the main frame's `AutofillManager` and server
// predictions (including `kAutofillOverridePredictions`) have been applied to
// all cached forms. Use this instead of `+waitForFormToBeCachedInMainFrame`
// when field types depend on asynchronous `OnLoadedServerPredictions` rather
// than local heuristics. Returns `YES` if server predictions are received
// before the timeout.
+ (BOOL)waitForServerPredictionsInMainFrame;

// Sets the network connection type to `offline` (CONNECTION_NONE) or resets it.
+ (void)setNetworkConnectionOffline:(BOOL)offline;

#pragma mark - Autofill AI Entities

// Triggers the Autofill AI save entity bubble.
+ (void)showAutofillAiSaveEntityBubble;

// Saves a Redress Number entity with the given `name` and `number`. Returns the
// UUID of the created entity. Because entities are saved asynchronously, it is
// not immediately available to be retrieved from the EntityDataManager.
+ (NSString*)saveRedressNumberEntityWithName:(NSString*)name
                                      number:(NSString*)number;

// Removes the entity with the given `uuid`.
+ (void)removeEntityWithUUID:(NSString*)uuid;

// Deletes all entities modified since the given `time` and waits for the
// resulting `EntityDataManager` reload to finish.
+ (void)removeEntityModifiedSince:(NSDate*)time;

// Waits until `EntityDataManager` contains a single passport entity whose
// country matches `country`. Returns YES if the condition is met before the
// timeout.
+ (BOOL)waitForPassportEntityWithCountry:(NSString*)country [[nodiscard]];

// Saves a Passport entity with test data. Returns YES if the entity was saved.
+ (BOOL)savePassportEntity;

// Saves a Passport entity with type kServerWallet and returns its GUID.
+ (NSString*)saveServerWalletPassportEntity;

// Saves a masked Passport entity with type `kPersonalContext` (Sian), caches
// its unmasked counterpart for filling, and completes any pending prefetch.
// Returns `YES` if the entity was saved successfully, or `NO` otherwise.
+ (BOOL)savePersonalContextPassportEntity;

// Clears any Personal Context passport entity and resets its prefetch state.
+ (void)clearPersonalContextPassportEntity;

// Returns the obfuscated representation of `value` with `visibleSuffixLength`
// trailing characters visible.
+ (NSString*)obfuscatedValue:(NSString*)value
         visibleSuffixLength:(NSUInteger)visibleSuffixLength;

// Saves a Vehicle entity with test data. Returns YES if the entity was saved.
+ (BOOL)saveVehicleEntity;

@end

#endif  // IOS_CHROME_BROWSER_AUTOFILL_TEST_AUTOFILL_APP_INTERFACE_H_
