// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "base/test/ios/wait_util.h"
#import "ios/chrome/common/app_group/app_group_constants.h"
#import "ios/chrome/common/credential_provider/archivable_credential.h"
#import "ios/chrome/common/credential_provider/archivable_credential_test_util.h"
#import "ios/chrome/common/credential_provider/constants.h"
#import "ios/chrome/common/credential_provider/mock_credential_store.h"
#import "ios/chrome/credential_provider_extension/ui/credential_list_mediator+Testing.h"
#import "ios/chrome/credential_provider_extension/ui/feature_flags.h"
#import "ios/chrome/credential_provider_extension/ui/mock_credential_list_consumer.h"
#import "ios/chrome/credential_provider_extension/ui/mock_credential_list_ui_handler.h"
#import "ios/chrome/credential_provider_extension/ui/mock_credential_response_handler.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {

using base::test::ios::kWaitForFileOperationTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;

ArchivableCredential* TestPasskeyCredential2() {
  return TestPasskeyCredential(TestPasskeyCredentialOverrides{
      .favicon = @"favicon2",
      .record_identifier = @"recordIdentifier2",
      .sync_id = TestDataFromString("syncId2"),
      .username = @"username2",
      .user_display_name = @"userDisplayName2",
      .user_id = TestDataFromString("userId2"),
      .credential_id = TestDataFromString("credentialId2"),
      .rp_id = @"rpId2",
      .encrypted = TestDataFromString("encrypted2"),
  });
}

ArchivableCredential* TestPasswordCredential() {
  return [[ArchivableCredential alloc] initWithFavicon:nil
                                                  gaia:nil
                                              password:@"qwerty123"
                                                  rank:1
                                      recordIdentifier:@"recordIdentifier"
                                     serviceIdentifier:@"http://www.example.com"
                                           serviceName:@"example.com"
                              registryControlledDomain:@"example.com"
                                              username:@"username_value"
                                                  note:@"note"
                                          lastUsedTime:0];
}

ArchivableCredential* TestPasswordCredential2() {
  return
      [[ArchivableCredential alloc] initWithFavicon:nil
                                               gaia:nil
                                           password:@"qwerty1234"
                                               rank:2
                                   recordIdentifier:@"recordIdentifier2"
                                  serviceIdentifier:@"http://www.example2.com"
                                        serviceName:@"example2.com"
                           registryControlledDomain:@"example2.com"
                                           username:@"username_value2"
                                               note:@"note2"
                                       lastUsedTime:0];
}

ArchivableCredential* TestPasswordCredentialWithService(
    NSString* service_name,
    NSString* registry_controlled_domain = nil) {
  return [[ArchivableCredential alloc]
               initWithFavicon:nil
                          gaia:nil
                      password:@"qwerty123"
                          rank:1
              recordIdentifier:service_name
             serviceIdentifier:[@"https://"
                                   stringByAppendingString:service_name]
                   serviceName:service_name
      registryControlledDomain:registry_controlled_domain ?: service_name
                      username:@"username_value"
                          note:@"note"
                  lastUsedTime:0];
}

NSArray<ASCredentialServiceIdentifier*>* ServiceIdentifierWithName(
    NSString* serviceName) {
  ASCredentialServiceIdentifier* serviceIdentifier =
      [[ASCredentialServiceIdentifier alloc]
          initWithIdentifier:serviceName
                        type:ASCredentialServiceIdentifierTypeDomain];
  return [NSArray arrayWithObject:serviceIdentifier];
}

id<CredentialListUIHandler> UIHandlerWithCredential(id<Credential> credential) {
  if (credential.credentialId != nil) {
    NSArray<NSData*>* allowedCredentials =
        [NSArray arrayWithObject:credential.credentialId];
    return [[MockCredentialListUIHandler alloc]
        initWithAllowedCredentials:allowedCredentials
            relyingPartyIdentifier:credential.rpId];
  } else {
    return [[MockCredentialListUIHandler alloc] initWithAllowedCredentials:nil
                                                    relyingPartyIdentifier:nil];
  }
}

}  // namespace

namespace credential_provider_extension {

class CredentialListMediatorTest : public PlatformTest {};

// Tests that fetching a password credential works properly.
TEST_F(CredentialListMediatorTest, FetchPasswordCredential) {
  MockCredentialResponseHandler* credentialResponseHandler =
      [[MockCredentialResponseHandler alloc] init];

  ArchivableCredential* credential = TestPasswordCredential();

  id<CredentialListUIHandler> UIHandler = UIHandlerWithCredential(nil);

  NSArray<id<Credential>>* credentials = [NSArray arrayWithObject:credential];
  id<CredentialStore> credentialStore =
      [[MockCredentialStore alloc] initWithCredentials:credentials];

  MockCredentialListConsumer* consumer =
      [[MockCredentialListConsumer alloc] init];

  CredentialListMediator* credentialListMediator =
      [[CredentialListMediator alloc]
                   initWithConsumer:consumer
                          UIHandler:UIHandler
                    credentialStore:credentialStore
                 serviceIdentifiers:ServiceIdentifierWithName(
                                        credential.serviceName)
          credentialResponseHandler:credentialResponseHandler
                    forTextToInsert:NO];

  __block BOOL blockWaitCompleted = NO;
  consumer.presentSuggestedCredentialsBlock =
      ^(NSArray<id<Credential>>* suggested, NSArray<id<Credential>>* all,
        BOOL showSearchBar, BOOL showNewPasswordOption) {
        ASSERT_EQ(suggested.count, 1u);
        ASSERT_EQ(all.count, 1u);
        EXPECT_NSEQ(suggested[0], credential);
        EXPECT_NSEQ(all[0], credential);
        EXPECT_TRUE(showSearchBar);
        EXPECT_EQ(showNewPasswordOption, IsPasswordCreationUserEnabled());
        blockWaitCompleted = YES;
      };

  [credentialListMediator fetchCredentials];
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForFileOperationTimeout, ^BOOL {
    return blockWaitCompleted;
  }));
}

// Tests that fetching a passkey credential works properly.
TEST_F(CredentialListMediatorTest, FetchPasskeyCredential) {
  MockCredentialResponseHandler* credentialResponseHandler =
      [[MockCredentialResponseHandler alloc] init];

  ArchivableCredential* credential = TestPasskeyCredential();

  id<CredentialListUIHandler> UIHandler = UIHandlerWithCredential(credential);

  NSArray<id<Credential>>* credentials = [NSArray arrayWithObject:credential];
  id<CredentialStore> credentialStore =
      [[MockCredentialStore alloc] initWithCredentials:credentials];

  MockCredentialListConsumer* consumer =
      [[MockCredentialListConsumer alloc] init];

  CredentialListMediator* credentialListMediator =
      [[CredentialListMediator alloc] initWithConsumer:consumer
                                             UIHandler:UIHandler
                                       credentialStore:credentialStore
                                    serviceIdentifiers:nil
                             credentialResponseHandler:credentialResponseHandler
                                       forTextToInsert:NO];

  __block BOOL blockWaitCompleted = NO;
  consumer.presentSuggestedCredentialsBlock =
      ^(NSArray<id<Credential>>* suggested, NSArray<id<Credential>>* all,
        BOOL showSearchBar, BOOL showNewPasswordOption) {
        ASSERT_EQ(suggested.count, 1u);
        ASSERT_EQ(all.count, 1u);
        EXPECT_NSEQ(suggested[0], credential);
        EXPECT_NSEQ(all[0], credential);
        EXPECT_TRUE(showSearchBar);
        EXPECT_FALSE(showNewPasswordOption);
        blockWaitCompleted = YES;
      };

  [credentialListMediator fetchCredentials];
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForFileOperationTimeout, ^BOOL {
    return blockWaitCompleted;
  }));
}

// Tests that fetching all credentials works properly.
TEST_F(CredentialListMediatorTest, FetchAllCredentials) {
  id<CredentialListUIHandler> UIHandler = UIHandlerWithCredential(nil);

  NSMutableArray<id<Credential>>* credentials = [NSMutableArray array];
  [credentials addObject:TestPasswordCredential()];
  [credentials addObject:TestPasskeyCredential()];
  id<CredentialStore> credentialStore =
      [[MockCredentialStore alloc] initWithCredentials:credentials];

  CredentialListMediator* credentialListMediator =
      [[CredentialListMediator alloc] initWithConsumer:nil
                                             UIHandler:UIHandler
                                       credentialStore:credentialStore
                                    serviceIdentifiers:nil
                             credentialResponseHandler:nil
                                       forTextToInsert:NO];

  NSArray<id<Credential>>* allCredentials =
      [credentialListMediator fetchAllCredentials];
  ASSERT_EQ(allCredentials.count, 1u);
  EXPECT_FALSE(allCredentials[0].isPasskey);

  UIHandler = UIHandlerWithCredential(credentials[1]);
  credentialListMediator =
      [[CredentialListMediator alloc] initWithConsumer:nil
                                             UIHandler:UIHandler
                                       credentialStore:credentialStore
                                    serviceIdentifiers:nil
                             credentialResponseHandler:nil
                                       forTextToInsert:NO];
  allCredentials = [credentialListMediator fetchAllCredentials];
  ASSERT_EQ(allCredentials.count, 1u);
  EXPECT_TRUE(allCredentials[0].isPasskey);
}

// Tests that fetching all credentials works properly when there are both
// passkeys and passwords available for the relying party/service identifiers.
TEST_F(CredentialListMediatorTest, FetchAllCredentialsPasskeysAndPasswords) {
  ArchivableCredential* password_credential_1 = TestPasswordCredential();
  ArchivableCredential* password_credential_2 = TestPasswordCredential2();
  ArchivableCredential* passkey_credential = TestPasskeyCredential();

  NSMutableArray<id<Credential>>* credentials = [NSMutableArray array];
  [credentials addObject:password_credential_1];
  [credentials addObject:password_credential_2];
  [credentials addObject:passkey_credential];
  id<CredentialStore> credential_store =
      [[MockCredentialStore alloc] initWithCredentials:credentials];

  id<CredentialListUIHandler> ui_handler =
      UIHandlerWithCredential(passkey_credential);

  CredentialListMediator* credential_list_mediator =
      [[CredentialListMediator alloc]
                   initWithConsumer:nil
                          UIHandler:ui_handler
                    credentialStore:credential_store
                 serviceIdentifiers:ServiceIdentifierWithName(
                                        password_credential_1.serviceName)
          credentialResponseHandler:nil
                    forTextToInsert:NO];

  NSArray<id<Credential>>* all_credentials =
      [credential_list_mediator fetchAllCredentials];

  ASSERT_EQ(all_credentials.count, 3u);
  EXPECT_NSEQ(all_credentials[0], password_credential_1);
  EXPECT_NSEQ(all_credentials[1], passkey_credential);
  EXPECT_NSEQ(all_credentials[2], password_credential_2);
}

// Tests that fetching all credentials sorts mixed passkeys and passwords by
// identifier when passwords are included in a passkey request.
TEST_F(CredentialListMediatorTest,
       FetchAllCredentialsPasskeysAndPasswordsIsSorted) {
  ArchivableCredential* password_z =
      TestPasswordCredentialWithService(@"z.com");
  ArchivableCredential* password_login_m =
      TestPasswordCredentialWithService(@"login.m.com", @"m.com");
  ArchivableCredential* password_a =
      TestPasswordCredentialWithService(@"a.com");
  ArchivableCredential* passkey_m =
      TestPasskeyCredential(TestPasskeyCredentialOverrides{.rp_id = @"m.com"});

  NSArray<id<Credential>>* credentials =
      @[ password_z, passkey_m, password_login_m, password_a ];
  NS_VALID_UNTIL_END_OF_SCOPE id<CredentialStore> credential_store =
      [[MockCredentialStore alloc] initWithCredentials:credentials];

  NS_VALID_UNTIL_END_OF_SCOPE id<CredentialListUIHandler> ui_handler =
      UIHandlerWithCredential(passkey_m);

  CredentialListMediator* credential_list_mediator =
      [[CredentialListMediator alloc]
                   initWithConsumer:nil
                          UIHandler:ui_handler
                    credentialStore:credential_store
                 serviceIdentifiers:ServiceIdentifierWithName(@"m.com")
          credentialResponseHandler:nil
                    forTextToInsert:NO];

  NSArray<id<Credential>>* all_credentials =
      [credential_list_mediator fetchAllCredentials];

  ASSERT_EQ(all_credentials.count, 4u);
  EXPECT_NSEQ(all_credentials[0], password_a);
  EXPECT_NSEQ(all_credentials[1], password_login_m);
  EXPECT_NSEQ(all_credentials[2], passkey_m);
  EXPECT_NSEQ(all_credentials[3], password_z);
}

// Tests that fetching all credentials works properly when there there are only
// passkeys available for the relying party (and no passwords matching the
// service identifiers).
TEST_F(CredentialListMediatorTest, FetchAllCredentialsPasskeysOnly) {
  ArchivableCredential* password_credential = TestPasswordCredential();
  ArchivableCredential* passkey_credential = TestPasskeyCredential();

  NSMutableArray<id<Credential>>* credentials = [NSMutableArray array];
  [credentials addObject:password_credential];
  [credentials addObject:passkey_credential];
  id<CredentialStore> credential_store =
      [[MockCredentialStore alloc] initWithCredentials:credentials];

  id<CredentialListUIHandler> ui_handler =
      UIHandlerWithCredential(passkey_credential);

  CredentialListMediator* credential_list_mediator =
      [[CredentialListMediator alloc] initWithConsumer:nil
                                             UIHandler:ui_handler
                                       credentialStore:credential_store
                                    serviceIdentifiers:nil
                             credentialResponseHandler:nil
                                       forTextToInsert:NO];

  NSArray<id<Credential>>* all_credentials =
      [credential_list_mediator fetchAllCredentials];
  ASSERT_EQ(all_credentials.count, 1u);
  EXPECT_NSEQ(all_credentials[0], passkey_credential);
}

// Tests that fetching all credentials filters out hidden passkeys.
TEST_F(CredentialListMediatorTest, FetchAllCredentialsWithHiddenPasskeys) {
  ArchivableCredential* passkey_credential = TestPasskeyCredential();
  ArchivableCredential* hidden_passkey =
      TestPasskeyCredential(TestPasskeyCredentialOverrides{.hidden = YES});

  NSMutableArray<id<Credential>>* credentials = [NSMutableArray array];
  [credentials addObject:passkey_credential];
  [credentials addObject:hidden_passkey];
  id<CredentialStore> credential_store =
      [[MockCredentialStore alloc] initWithCredentials:credentials];

  id<CredentialListUIHandler> ui_handler =
      UIHandlerWithCredential(passkey_credential);

  CredentialListMediator* credential_list_mediator =
      [[CredentialListMediator alloc] initWithConsumer:nil
                                             UIHandler:ui_handler
                                       credentialStore:credential_store
                                    serviceIdentifiers:nil
                             credentialResponseHandler:nil
                                       forTextToInsert:NO];

  NSArray<id<Credential>>* all_credentials =
      [credential_list_mediator fetchAllCredentials];
  ASSERT_EQ(all_credentials.count, 1u);
  EXPECT_NSEQ(all_credentials[0], passkey_credential);
}

// Tests that filtering passkey credentials works properly.
TEST_F(CredentialListMediatorTest, FilterPasskeyCredentials) {
  ArchivableCredential* credential = TestPasskeyCredential();
  ArchivableCredential* credential2 = TestPasskeyCredential2();

  id<CredentialListUIHandler> UIHandler = UIHandlerWithCredential(credential2);

  NSMutableArray<id<Credential>>* credentials = [NSMutableArray array];
  [credentials addObject:credential];
  [credentials addObject:credential2];
  id<CredentialStore> credentialStore =
      [[MockCredentialStore alloc] initWithCredentials:credentials];

  CredentialListMediator* credentialListMediator =
      [[CredentialListMediator alloc] initWithConsumer:nil
                                             UIHandler:UIHandler
                                       credentialStore:credentialStore
                                    serviceIdentifiers:nil
                             credentialResponseHandler:nil
                                       forTextToInsert:NO];

  credentialListMediator.allCredentials =
      [credentialListMediator fetchAllCredentials];

  NSArray<id<Credential>>* filteredCredentials =
      [credentialListMediator filterCredentials];
  ASSERT_EQ(filteredCredentials.count, 1u);
  EXPECT_NSEQ(filteredCredentials[0], credential2);
}

// Tests that filtering password credentials works properly.
TEST_F(CredentialListMediatorTest, FilterPasswordCredentials) {
  ArchivableCredential* credential = TestPasswordCredential();
  ArchivableCredential* credential2 = TestPasswordCredential2();

  NSMutableArray<id<Credential>>* credentials = [NSMutableArray array];
  [credentials addObject:credential];
  [credentials addObject:credential2];
  id<CredentialStore> credentialStore =
      [[MockCredentialStore alloc] initWithCredentials:credentials];

  CredentialListMediator* credentialListMediator =
      [[CredentialListMediator alloc]
                   initWithConsumer:nil
                          UIHandler:nil
                    credentialStore:credentialStore
                 serviceIdentifiers:ServiceIdentifierWithName(
                                        credential2.serviceName)
          credentialResponseHandler:nil
                    forTextToInsert:NO];

  credentialListMediator.allCredentials =
      [credentialListMediator fetchAllCredentials];

  NSArray<id<Credential>>* filteredCredentials =
      [credentialListMediator filterCredentials];
  ASSERT_EQ(filteredCredentials.count, 1u);
  EXPECT_NSEQ(filteredCredentials[0], credential2);
}

// Tests that filtering credentials works properly when both passkeys and
// passwords are available.
TEST_F(CredentialListMediatorTest, FilterPasskeyAndPasswordCredentials) {
  ArchivableCredential* password_credential_1 = TestPasswordCredential();
  ArchivableCredential* password_credential_2 = TestPasswordCredential2();
  ArchivableCredential* passkey_credential = TestPasskeyCredential();

  id<CredentialListUIHandler> ui_handler =
      UIHandlerWithCredential(passkey_credential);

  NSMutableArray<id<Credential>>* credentials = [NSMutableArray array];
  [credentials addObject:password_credential_1];
  [credentials addObject:password_credential_2];
  [credentials addObject:passkey_credential];
  id<CredentialStore> credentialStore =
      [[MockCredentialStore alloc] initWithCredentials:credentials];

  CredentialListMediator* credential_list_mediator =
      [[CredentialListMediator alloc]
                   initWithConsumer:nil
                          UIHandler:ui_handler
                    credentialStore:credentialStore
                 serviceIdentifiers:ServiceIdentifierWithName(
                                        password_credential_1.serviceName)
          credentialResponseHandler:nil
                    forTextToInsert:NO];

  credential_list_mediator.allCredentials =
      [credential_list_mediator fetchAllCredentials];

  NSArray<id<Credential>>* filtered_credentials =
      [credential_list_mediator filterCredentials];

  ASSERT_EQ(filtered_credentials.count, 2u);
  EXPECT_NSEQ(filtered_credentials[0], password_credential_1);
  EXPECT_NSEQ(filtered_credentials[1], passkey_credential);
}

// Tests that filtering password credentials works properly for subdomains.
TEST_F(CredentialListMediatorTest, FilterPasswordCredentialsSubdomain) {
  ArchivableCredential* credential =
      [[ArchivableCredential alloc] initWithFavicon:nil
                                               gaia:nil
                                           password:@"qwerty123"
                                               rank:1
                                   recordIdentifier:@"recordIdentifier"
                                  serviceIdentifier:@"http://example.com"
                                        serviceName:@"example.com"
                           registryControlledDomain:@"example.com"
                                           username:@"username_value"
                                               note:@"note"
                                       lastUsedTime:0];

  NSMutableArray<id<Credential>>* credentials = [NSMutableArray array];
  [credentials addObject:credential];
  id<CredentialStore> credentialStore =
      [[MockCredentialStore alloc] initWithCredentials:credentials];

  ASCredentialServiceIdentifier* serviceIdentifier =
      [[ASCredentialServiceIdentifier alloc]
          initWithIdentifier:@"login.example.com"
                        type:ASCredentialServiceIdentifierTypeDomain];
  NSArray* serviceIdentifiers = [NSArray arrayWithObject:serviceIdentifier];

  CredentialListMediator* credentialListMediator =
      [[CredentialListMediator alloc] initWithConsumer:nil
                                             UIHandler:nil
                                       credentialStore:credentialStore
                                    serviceIdentifiers:serviceIdentifiers
                             credentialResponseHandler:nil
                                       forTextToInsert:NO];

  credentialListMediator.allCredentials =
      [credentialListMediator fetchAllCredentials];

  NSArray<id<Credential>>* filteredCredentials =
      [credentialListMediator filterCredentials];
  ASSERT_EQ(filteredCredentials.count, 1u);
  EXPECT_NSEQ(filteredCredentials[0], credential);
}

// Tests that filtering password credentials rejects false matches.
TEST_F(CredentialListMediatorTest, FilterPasswordCredentialsNoFalseMatch) {
  ArchivableCredential* credential =
      [[ArchivableCredential alloc] initWithFavicon:nil
                                               gaia:nil
                                           password:@"qwerty123"
                                               rank:1
                                   recordIdentifier:@"recordIdentifier"
                                  serviceIdentifier:@"http://example.com"
                                        serviceName:@"example.com"
                           registryControlledDomain:@"example.com"
                                           username:@"username_value"
                                               note:@"note"
                                       lastUsedTime:0];

  NSMutableArray<id<Credential>>* credentials = [NSMutableArray array];
  [credentials addObject:credential];
  id<CredentialStore> credentialStore =
      [[MockCredentialStore alloc] initWithCredentials:credentials];

  ASCredentialServiceIdentifier* serviceIdentifier1 =
      [[ASCredentialServiceIdentifier alloc]
          initWithIdentifier:@"evil-example.com"
                        type:ASCredentialServiceIdentifierTypeDomain];

  ASCredentialServiceIdentifier* serviceIdentifier2 =
      [[ASCredentialServiceIdentifier alloc]
          initWithIdentifier:@"example.com.evil"
                        type:ASCredentialServiceIdentifierTypeDomain];

  ASCredentialServiceIdentifier* serviceIdentifier3 =
      [[ASCredentialServiceIdentifier alloc]
          initWithIdentifier:@"evil.com/login?target=example.com"
                        type:ASCredentialServiceIdentifierTypeDomain];

  NSArray* serviceIdentifiers =
      [NSArray arrayWithObjects:serviceIdentifier1, serviceIdentifier2,
                                serviceIdentifier3, nil];

  CredentialListMediator* credentialListMediator =
      [[CredentialListMediator alloc] initWithConsumer:nil
                                             UIHandler:nil
                                       credentialStore:credentialStore
                                    serviceIdentifiers:serviceIdentifiers
                             credentialResponseHandler:nil
                                       forTextToInsert:NO];

  credentialListMediator.allCredentials =
      [credentialListMediator fetchAllCredentials];

  NSArray<id<Credential>>* filteredCredentials =
      [credentialListMediator filterCredentials];
  ASSERT_EQ(filteredCredentials.count, 0u);
}

// Tests that an Android-app credential is not suggested to an unrelated
// web origin whose DNS hostname happens to be lexically equal to the Android
// package name, when there's no matching registry controlled domain.
TEST_F(CredentialListMediatorTest,
       FilterAndroidCredentialsRejectsCollidingWebOrigin) {
  ArchivableCredential* androidCredential = [[ArchivableCredential alloc]
               initWithFavicon:nil
                          gaia:nil
                      password:@"password"
                          rank:1
              recordIdentifier:@"android://hash@example.com"
             serviceIdentifier:@"android://hash@example.com"
                   serviceName:@"android://hash@example.com"
      registryControlledDomain:@""
                      username:@"username_value"
                          note:@""
                  lastUsedTime:0];

  NSMutableArray<id<Credential>>* credentials = [NSMutableArray array];
  [credentials addObject:androidCredential];
  id<CredentialStore> credentialStore =
      [[MockCredentialStore alloc] initWithCredentials:credentials];

  // iOS hands the CPE the *page origin's host* as the service identifier.
  // A request for example.com should not be matched.
  ASCredentialServiceIdentifier* requestedSite =
      [[ASCredentialServiceIdentifier alloc]
          initWithIdentifier:@"example.com"
                        type:ASCredentialServiceIdentifierTypeDomain];
  NSArray* serviceIdentifiers = @[ requestedSite ];

  CredentialListMediator* mediator =
      [[CredentialListMediator alloc] initWithConsumer:nil
                                             UIHandler:nil
                                       credentialStore:credentialStore
                                    serviceIdentifiers:serviceIdentifiers
                             credentialResponseHandler:nil
                                       forTextToInsert:NO];
  mediator.allCredentials = [mediator fetchAllCredentials];
  EXPECT_EQ([mediator filterCredentials].count, 0u);
}

// Tests that password credential matches registry controlled domain correctly.
TEST_F(CredentialListMediatorTest,
       PasswordCredentialMatchesRegistryControlledDomain) {
  ArchivableCredential* credential =
      [[ArchivableCredential alloc] initWithFavicon:nil
                                               gaia:nil
                                           password:@"qwerty123"
                                               rank:1
                                   recordIdentifier:@"recordIdentifier"
                                  serviceIdentifier:@"https://railway.app/"
                                        serviceName:@"railway.app"
                           registryControlledDomain:@"railway.app"
                                           username:@"username_value"
                                               note:@"note"
                                       lastUsedTime:0];

  CredentialListMediator* credentialListMediator =
      [[CredentialListMediator alloc] initWithConsumer:nil
                                             UIHandler:nil
                                       credentialStore:nil
                                    serviceIdentifiers:nil
                             credentialResponseHandler:nil
                                       forTextToInsert:NO];

  // Exact match.
  EXPECT_TRUE([credentialListMediator passwordCredential:credential
                         matchesRegistryControlledDomain:@"railway.app"]);

  // Subdomain match.
  EXPECT_TRUE([credentialListMediator passwordCredential:credential
                         matchesRegistryControlledDomain:@"login.railway.app"]);

  // Attacker website (e.g. attacker app hosted on private public suffix).
  // The test should expect the attacker website to fail to match.
  EXPECT_FALSE([credentialListMediator
                   passwordCredential:credential
      matchesRegistryControlledDomain:@"attacker.up.railway.app"]);

  // False matches.
  EXPECT_FALSE([credentialListMediator passwordCredential:credential
                          matchesRegistryControlledDomain:@"evil-railway.app"]);
  EXPECT_FALSE([credentialListMediator
                   passwordCredential:credential
      matchesRegistryControlledDomain:@"railway.app.evil.com"]);
  EXPECT_FALSE([credentialListMediator passwordCredential:credential
                          matchesRegistryControlledDomain:@"railway.app.evil"]);
  EXPECT_FALSE([credentialListMediator passwordCredential:credential
                          matchesRegistryControlledDomain:@"evil.com"]);

  // Empty registryControlledDomain should not match anything.
  ArchivableCredential* credentialWithEmptyDomain =
      [[ArchivableCredential alloc] initWithFavicon:nil
                                               gaia:nil
                                           password:@"qwerty123"
                                               rank:1
                                   recordIdentifier:@"recordIdentifier"
                                  serviceIdentifier:@"https://railway.app/"
                                        serviceName:@"railway.app"
                           registryControlledDomain:@""
                                           username:@"username_value"
                                               note:@"note"
                                       lastUsedTime:0];
  EXPECT_FALSE([credentialListMediator
                   passwordCredential:credentialWithEmptyDomain
      matchesRegistryControlledDomain:@"railway.app"]);

  // Nil registryControlledDomain should not match anything.
  ArchivableCredential* credentialWithNilDomain =
      [[ArchivableCredential alloc] initWithFavicon:nil
                                               gaia:nil
                                           password:@"qwerty123"
                                               rank:1
                                   recordIdentifier:@"recordIdentifier"
                                  serviceIdentifier:@"https://railway.app/"
                                        serviceName:@"railway.app"
                           registryControlledDomain:nil
                                           username:@"username_value"
                                               note:@"note"
                                       lastUsedTime:0];
  EXPECT_FALSE([credentialListMediator
                   passwordCredential:credentialWithNilDomain
      matchesRegistryControlledDomain:@"railway.app"]);
}

// Tests that fallback password credential matching (when
// registryControlledDomain is empty) matches domain subdomains correctly but
// rejects public suffix / private registry subdomains.
TEST_F(CredentialListMediatorTest,
       PasswordCredentialMatchesFallbackServiceIdentifiers) {
  ArchivableCredential* credential =
      [[ArchivableCredential alloc] initWithFavicon:nil
                                               gaia:nil
                                           password:@"qwerty123"
                                               rank:1
                                   recordIdentifier:@"recordIdentifier"
                                  serviceIdentifier:@"https://railway.app/"
                                        serviceName:@"railway.app"
                           registryControlledDomain:@""
                                           username:@"username_value"
                                               note:@"note"
                                       lastUsedTime:0];

  CredentialListMediator* credentialListMediator =
      [[CredentialListMediator alloc] initWithConsumer:nil
                                             UIHandler:nil
                                       credentialStore:nil
                                    serviceIdentifiers:nil
                             credentialResponseHandler:nil
                                       forTextToInsert:NO];

  // Exact matches.
  ASCredentialServiceIdentifier* serviceIdentifierExact =
      [[ASCredentialServiceIdentifier alloc]
          initWithIdentifier:@"railway.app"
                        type:ASCredentialServiceIdentifierTypeDomain];
  EXPECT_TRUE([credentialListMediator
             passwordCredential:credential
      matchesServiceIdentifiers:@[ serviceIdentifierExact ]]);

  // Subdomain matches.
  ASCredentialServiceIdentifier* serviceIdentifierSubdomain =
      [[ASCredentialServiceIdentifier alloc]
          initWithIdentifier:@"login.railway.app"
                        type:ASCredentialServiceIdentifierTypeDomain];
  EXPECT_TRUE([credentialListMediator
             passwordCredential:credential
      matchesServiceIdentifiers:@[ serviceIdentifierSubdomain ]]);

  // Attacker matches (should NOT match!).
  ASCredentialServiceIdentifier* serviceIdentifierAttacker =
      [[ASCredentialServiceIdentifier alloc]
          initWithIdentifier:@"attacker.up.railway.app"
                        type:ASCredentialServiceIdentifierTypeDomain];
  EXPECT_FALSE([credentialListMediator
             passwordCredential:credential
      matchesServiceIdentifiers:@[ serviceIdentifierAttacker ]]);

  // False matches.
  ASCredentialServiceIdentifier* serviceIdentifierEvilSuffix =
      [[ASCredentialServiceIdentifier alloc]
          initWithIdentifier:@"railway.app.evil.com"
                        type:ASCredentialServiceIdentifierTypeDomain];
  EXPECT_FALSE([credentialListMediator
             passwordCredential:credential
      matchesServiceIdentifiers:@[ serviceIdentifierEvilSuffix ]]);
}

// Tests that `forTextToInsert` suppresses `showNewPasswordOption` in both
// `presentCredentials` and `updateResultsWithFilter:` even when password
// creation is enabled and `serviceIdentifiers` is non-empty.
TEST_F(CredentialListMediatorTest, ForTextToInsertSuppressesNewPasswordOption) {
  NSUserDefaults* user_defaults = app_group::GetGroupUserDefaults();
  NSString* saving_enabled_key =
      AppGroupUserDefaultsCredentialProviderSavingPasswordsEnabled();
  id<NSObject> previous_value = [user_defaults objectForKey:saving_enabled_key];
  [user_defaults setObject:@YES forKey:saving_enabled_key];

  MockCredentialResponseHandler* credential_response_handler =
      [[MockCredentialResponseHandler alloc] init];
  ArchivableCredential* credential = TestPasswordCredential();
  id<CredentialListUIHandler> ui_handler = UIHandlerWithCredential(nil);
  id<CredentialStore> credential_store =
      [[MockCredentialStore alloc] initWithCredentials:@[ credential ]];
  MockCredentialListConsumer* consumer =
      [[MockCredentialListConsumer alloc] init];

  CredentialListMediator* mediator = [[CredentialListMediator alloc]
               initWithConsumer:consumer
                      UIHandler:ui_handler
                credentialStore:credential_store
             serviceIdentifiers:ServiceIdentifierWithName(
                                    credential.serviceName)
      credentialResponseHandler:credential_response_handler
                forTextToInsert:YES];

  __block bool block_wait_completed = false;
  __block bool received_show_new_password_option = true;
  consumer.presentSuggestedCredentialsBlock =
      ^(NSArray<id<Credential>>* suggested, NSArray<id<Credential>>* all,
        BOOL showSearchBar, BOOL showNewPasswordOption) {
        EXPECT_EQ(suggested.count, 1u);
        EXPECT_EQ(all.count, 1u);
        EXPECT_TRUE(showSearchBar);
        received_show_new_password_option = showNewPasswordOption;
        block_wait_completed = true;
      };

  [mediator fetchCredentials];
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForFileOperationTimeout, ^BOOL {
    return block_wait_completed;
  }));
  EXPECT_FALSE(received_show_new_password_option);

  // Verify `updateResultsWithFilter:` suppresses `showNewPasswordOption` for
  // both empty and non-empty filters.
  received_show_new_password_option = true;
  [consumer.delegate updateResultsWithFilter:@""];
  EXPECT_FALSE(received_show_new_password_option);

  received_show_new_password_option = true;
  [consumer.delegate updateResultsWithFilter:@"example"];
  EXPECT_FALSE(received_show_new_password_option);

  if (previous_value) {
    [user_defaults setObject:previous_value forKey:saving_enabled_key];
  } else {
    [user_defaults removeObjectForKey:saving_enabled_key];
  }
}

// Tests that `forTextToInsert` triggers `showEmptyCredentials` when the store
// has no saved passwords, even when password creation is enabled and
// `serviceIdentifiers` is non-empty.
TEST_F(CredentialListMediatorTest,
       ForTextToInsertShowsEmptyCredentialsWhenStoreIsEmpty) {
  NSUserDefaults* user_defaults = app_group::GetGroupUserDefaults();
  NSString* saving_enabled_key =
      AppGroupUserDefaultsCredentialProviderSavingPasswordsEnabled();
  id<NSObject> previous_value = [user_defaults objectForKey:saving_enabled_key];
  [user_defaults setObject:@YES forKey:saving_enabled_key];

  MockCredentialResponseHandler* credential_response_handler =
      [[MockCredentialResponseHandler alloc] init];
  MockCredentialListUIHandler* ui_handler =
      [[MockCredentialListUIHandler alloc] initWithAllowedCredentials:nil
                                               relyingPartyIdentifier:nil];
  id<CredentialStore> credential_store =
      [[MockCredentialStore alloc] initWithCredentials:@[]];
  MockCredentialListConsumer* consumer =
      [[MockCredentialListConsumer alloc] init];

  CredentialListMediator* mediator = [[CredentialListMediator alloc]
               initWithConsumer:consumer
                      UIHandler:ui_handler
                credentialStore:credential_store
             serviceIdentifiers:ServiceIdentifierWithName(@"example.com")
      credentialResponseHandler:credential_response_handler
                forTextToInsert:YES];

  [mediator fetchCredentials];
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForFileOperationTimeout, ^BOOL {
    return ui_handler.showEmptyCredentialsCalled;
  }));

  if (previous_value) {
    [user_defaults setObject:previous_value forKey:saving_enabled_key];
  } else {
    [user_defaults removeObjectForKey:saving_enabled_key];
  }
}

}  // namespace credential_provider_extension
