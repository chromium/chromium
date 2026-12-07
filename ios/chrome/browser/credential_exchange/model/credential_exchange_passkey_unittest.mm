// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/credential_exchange/model/credential_exchange_passkey.h"

#import <string_view>

#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {

using CredentialExchangePasskeyTest = PlatformTest;

NSData* ToNSData(std::string_view str) {
  return [NSData dataWithBytes:str.data() length:str.size()];
}

CredentialExchangePasskey* CreateTestPasskey(
    NSNumber* large_blob_uncompressed_size) {
  return [[CredentialExchangePasskey alloc]
           initWithCredentialId:ToNSData("credential_id")
                           rpId:@"example.com"
                       userName:@"username"
                userDisplayName:@"User Display Name"
                         userId:ToNSData("user_id")
                     privateKey:ToNSData("private_key")
                   creationDate:nil
                     hmacSecret:nil
            hmacSecretAlgorithm:nil
                      largeBlob:ToNSData("large_blob")
      largeBlobUncompressedSize:large_blob_uncompressed_size];
}

// Tests that `isEqual:` compares `largeBlobUncompressedSize` safely when either
// or both sides are `nil`, equal, or different.
TEST_F(CredentialExchangePasskeyTest, LargeBlobUncompressedSizeEquality) {
  CredentialExchangePasskey* passkey_nil = CreateTestPasskey(nil);
  CredentialExchangePasskey* passkey_nil_copy = CreateTestPasskey(nil);
  CredentialExchangePasskey* passkey_size_0 = CreateTestPasskey(@0);
  CredentialExchangePasskey* passkey_size_100 = CreateTestPasskey(@100);
  CredentialExchangePasskey* passkey_size_100_ull = CreateTestPasskey(@100ULL);

  EXPECT_NSEQ(passkey_nil, passkey_nil_copy);
  EXPECT_EQ(passkey_nil.hash, passkey_nil_copy.hash);
  EXPECT_NSEQ(passkey_size_100, passkey_size_100_ull);
  EXPECT_EQ(passkey_size_100.hash, passkey_size_100_ull.hash);

  EXPECT_NSNE(passkey_size_0, passkey_nil);
  EXPECT_NSNE(passkey_nil, passkey_size_0);
  EXPECT_NSNE(passkey_size_100, passkey_nil);
  EXPECT_NSNE(passkey_nil, passkey_size_100);
  EXPECT_NSNE(passkey_size_0, passkey_size_100);
  EXPECT_NSNE(passkey_size_100, passkey_size_0);
}

}  // namespace
