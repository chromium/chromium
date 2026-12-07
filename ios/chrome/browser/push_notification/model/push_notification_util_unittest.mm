// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/push_notification/model/push_notification_util.h"

#import "base/strings/sys_string_conversions.h"
#import "base/test/metrics/histogram_tester.h"
#import "components/sync_preferences/testing_pref_service_syncable.h"
#import "ios/chrome/browser/push_notification/model/push_notification_util+testing.h"
#import "ios/chrome/browser/push_notification/model/push_notification_util.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

const char kAuthorizationStatusHistogramName[] =
    "IOS.PushNotification.NotificationSettingsAuthorizationStatus";

const char kNotificationAuthorizationStatusChangedToAuthorized[] =
    "IOS.PushNotification.NotificationAutorizationStatusChangedToAuthorized";

const char kNotificationAuthorizationStatusChangedToDenied[] =
    "IOS.PushNotification.NotificationAutorizationStatusChangedToDenied";

NSDictionary<NSString*, id>* testPayload =
    @{@"$" : @{@"n" : @"a:content_push_notify:RANDOM_ID"}};
}  // namespace

class PushNotificationUtilTest : public PlatformTest {
 protected:
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  base::HistogramTester histogram_tester_;
  sync_preferences::TestingPrefServiceSyncable pref_service_;
};

// Ensures that the proper UMA histogram and bucket are logged when
// `[PushNotificationUtil logPermissionSettingsMetrics:]` is invoked.
TEST_F(PushNotificationUtilTest, loggingAuthorizationStatus) {
  [PushNotificationUtil
      logPermissionSettingsMetrics:UNAuthorizationStatusNotDetermined];
  histogram_tester_.ExpectBucketCount(
      kAuthorizationStatusHistogramName,
      push_notification::SettingsAuthorizationStatus::NOTDETERMINED, 1);
  histogram_tester_.ExpectTotalCount(kAuthorizationStatusHistogramName, 1);

  [PushNotificationUtil
      logPermissionSettingsMetrics:UNAuthorizationStatusDenied];
  histogram_tester_.ExpectBucketCount(
      kAuthorizationStatusHistogramName,
      push_notification::SettingsAuthorizationStatus::DENIED, 1);
  histogram_tester_.ExpectTotalCount(kAuthorizationStatusHistogramName, 2);

  [PushNotificationUtil
      logPermissionSettingsMetrics:UNAuthorizationStatusAuthorized];
  histogram_tester_.ExpectBucketCount(
      kAuthorizationStatusHistogramName,
      push_notification::SettingsAuthorizationStatus::AUTHORIZED, 1);
  histogram_tester_.ExpectTotalCount(kAuthorizationStatusHistogramName, 3);

  [PushNotificationUtil
      logPermissionSettingsMetrics:UNAuthorizationStatusProvisional];
  histogram_tester_.ExpectBucketCount(
      kAuthorizationStatusHistogramName,
      push_notification::SettingsAuthorizationStatus::PROVISIONAL, 1);
  histogram_tester_.ExpectTotalCount(kAuthorizationStatusHistogramName, 4);

  [PushNotificationUtil
      logPermissionSettingsMetrics:UNAuthorizationStatusEphemeral];
  histogram_tester_.ExpectBucketCount(
      kAuthorizationStatusHistogramName,
      push_notification::SettingsAuthorizationStatus::EPHEMERAL, 1);
  histogram_tester_.ExpectTotalCount(kAuthorizationStatusHistogramName, 5);
}

// Ensures that the proper UMA histograms and buckets are logged when
// changing authorization status' to authorized or denied.
TEST_F(PushNotificationUtilTest, loggingAuthorizationStatusChange) {
  [PushNotificationUtil
      updateAuthorizationStatusPref:UNAuthorizationStatusDenied];
  histogram_tester_.ExpectBucketCount(
      kNotificationAuthorizationStatusChangedToDenied,
      push_notification::SettingsAuthorizationStatus::NOTDETERMINED, 1);
  histogram_tester_.ExpectTotalCount(
      kNotificationAuthorizationStatusChangedToDenied, 1);
  // A repeat request should not be logged to UMA.
  [PushNotificationUtil
      updateAuthorizationStatusPref:UNAuthorizationStatusDenied];
  histogram_tester_.ExpectTotalCount(
      kNotificationAuthorizationStatusChangedToDenied, 1);

  [PushNotificationUtil
      updateAuthorizationStatusPref:UNAuthorizationStatusAuthorized];
  histogram_tester_.ExpectBucketCount(
      kNotificationAuthorizationStatusChangedToAuthorized,
      push_notification::SettingsAuthorizationStatus::DENIED, 1);
  histogram_tester_.ExpectTotalCount(
      kNotificationAuthorizationStatusChangedToAuthorized, 1);
  // A repeat request should not be logged to UMA.
  [PushNotificationUtil
      updateAuthorizationStatusPref:UNAuthorizationStatusAuthorized];
  histogram_tester_.ExpectTotalCount(
      kNotificationAuthorizationStatusChangedToAuthorized, 1);
}

// Test the client id Mapping for stable chime client.
TEST_F(PushNotificationUtilTest, mappingClientIds) {
  ASSERT_EQ([PushNotificationUtil
                mapToPushNotificationClientIdFromUserInfo:testPayload],
            PushNotificationClientId::kContent);
}

// Test the client id mapping for unstable chime client.
TEST_F(PushNotificationUtilTest, mappingUnstableClientIds) {
  ASSERT_EQ([PushNotificationUtil
                mapToPushNotificationClientIdFromUserInfo:testPayload],
            PushNotificationClientId::kContent);
}

// Tests that malformed or wrong-typed chime client ids map to no client instead
// of crashing.
TEST_F(PushNotificationUtilTest, mappingMalformedClientIds) {
  NSArray<NSDictionary<NSString*, id>*>* malformed_payloads = @[
    @{},
    @{@"$" : @"not_a_dictionary"},
    @{@"$" : @[ @"not_a_dictionary" ]},
    @{@"$" : @{}},
    @{@"$" : @{@"n" : @42}},
    @{@"$" : @{@"n" : [NSNull null]}},
    @{@"$" : @{@"n" : @""}},
    @{@"$" : @{@"n" : @"content_push_notify"}},
    @{@"$" : @{@"n" : @"a:unknown_client:RANDOM_ID"}},
  ];
  for (NSDictionary<NSString*, id>* payload in malformed_payloads) {
    EXPECT_EQ([PushNotificationUtil
                  mapToPushNotificationClientIdFromUserInfo:payload],
              std::nullopt)
        << base::SysNSStringToUTF8(payload.description);
  }
}

// Tests that `GetIntFromPayload` accepts `NSNumber` and `NSString` values and
// rejects missing or other-typed values.
TEST_F(PushNotificationUtilTest, GetIntFromPayload) {
  NSDictionary* payload = @{
    @"number" : @6,
    @"string" : @"6",
    @"null" : [NSNull null],
    @"array" : @[ @6 ],
    @"dictionary" : @{@"key" : @6},
  };
  EXPECT_EQ(push_notification::GetIntFromPayload(payload, @"number"), 6);
  EXPECT_EQ(push_notification::GetIntFromPayload(payload, @"string"), 6);
  EXPECT_EQ(push_notification::GetIntFromPayload(payload, @"missing"),
            std::nullopt);
  EXPECT_EQ(push_notification::GetIntFromPayload(payload, @"null"),
            std::nullopt);
  EXPECT_EQ(push_notification::GetIntFromPayload(payload, @"array"),
            std::nullopt);
  EXPECT_EQ(push_notification::GetIntFromPayload(payload, @"dictionary"),
            std::nullopt);
}

// Tests that `GetClientIdFromPayload` returns known client ids and rejects
// missing, non-numeric, and out-of-range values.
TEST_F(PushNotificationUtilTest, GetClientIdFromPayload) {
  EXPECT_EQ(push_notification::GetClientIdFromPayload(
                @{@"push_notification_client_id" : @6}),
            PushNotificationClientId::kSendTab);
  EXPECT_EQ(push_notification::GetClientIdFromPayload(
                @{@"push_notification_client_id" : @"8"}),
            PushNotificationClientId::kCrossPlatformPromos);

  NSArray* invalid_values = @[
    @0,
    @(static_cast<int>(PushNotificationClientId::kMaxValue) + 1),
    @"not_a_number",
  ];
  for (id value in invalid_values) {
    EXPECT_EQ(push_notification::GetClientIdFromPayload(
                  @{@"push_notification_client_id" : value}),
              std::nullopt)
        << base::SysNSStringToUTF8([value description]);
  }
  EXPECT_EQ(push_notification::GetClientIdFromPayload(@{}), std::nullopt);
}
