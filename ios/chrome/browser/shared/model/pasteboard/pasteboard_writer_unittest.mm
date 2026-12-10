// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_writer.h"

#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import "base/apple/foundation_util.h"
#import "base/run_loop.h"
#import "base/test/task_environment.h"
#import "base/time/time.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {

// Expiration duration used in options tests.
constexpr base::TimeDelta kExpiration = base::Minutes(5);

// Tolerance for comparing computed expiration timestamps against now.
constexpr base::TimeDelta kExpirationTolerance = base::Seconds(10);

// Verifies `options` contains an expiration date within tolerance of
// `expected_expiration` from real wall-clock now.
void ExpectExpirationDateNear(NSDictionary<UIPasteboardOption, id>* options,
                              base::TimeDelta expected_expiration) {
  NSDate* expiration_date =
      base::apple::ObjCCast<NSDate>(options[UIPasteboardOptionExpirationDate]);
  ASSERT_TRUE(expiration_date);
  base::TimeDelta remaining =
      base::Seconds([expiration_date timeIntervalSinceNow]);
  EXPECT_LE((remaining - expected_expiration).magnitude(),
            kExpirationTolerance);
}

class PasteboardWriterTest : public PlatformTest {
 protected:
  // Clears the general pasteboard synchronously.
  void ClearGeneralPasteboard() {
    base::RunLoop run_loop;
    WriteItemsToGeneralPasteboard(
        @ [], { .local_only = true }, run_loop.QuitClosure());
    run_loop.Run();
  }

 private:
  base::test::TaskEnvironment task_environment_;
};

// Tests that `WriteItemsToPasteboard` writes directly to a given pasteboard.
TEST_F(PasteboardWriterTest, WriteItemsToPasteboardWritesToGivenPasteboard) {
  UIPasteboard* pasteboard = [UIPasteboard pasteboardWithUniqueName];
  ASSERT_TRUE(pasteboard);

  NSArray<NSDictionary<NSString*, id>*>* items =
      @[ @{UTTypeUTF8PlainText.identifier : @"unique-text"} ];
  WriteItemsToPasteboard(items, PasteboardWriteOptions{}, pasteboard);
  EXPECT_NSEQ(@"unique-text", pasteboard.string);

  [UIPasteboard removePasteboardWithName:pasteboard.name];
}

// Tests that `WriteItemsToGeneralPasteboard` writes to the general pasteboard
// and runs its completion callback.
TEST_F(PasteboardWriterTest,
       WriteItemsToGeneralPasteboardWritesAndRunsCompletion) {
  ClearGeneralPasteboard();

  base::RunLoop run_loop;
  // Keep the write local-only to avoid syncing test data to the host
  // pasteboard.
  WriteItemsToGeneralPasteboard(
      @ [@{UTTypeUTF8PlainText.identifier : @"general-text"}],
      { .local_only = true }, run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_NSEQ(@"general-text", UIPasteboard.generalPasteboard.string);
  ClearGeneralPasteboard();
}

// Tests that default `PasteboardWriteOptions` produces an empty options
// dictionary.
TEST_F(PasteboardWriterTest, BuildUIPasteboardOptionsEmpty) {
  NSDictionary<UIPasteboardOption, id>* options =
      BuildUIPasteboardOptions(PasteboardWriteOptions{});
  EXPECT_NSEQ(@{}, options);
}

// Tests that `local_only` populates `UIPasteboardOptionLocalOnly`.
TEST_F(PasteboardWriterTest, BuildUIPasteboardOptionsLocalOnly) {
  NSDictionary<UIPasteboardOption, id>* options =
      BuildUIPasteboardOptions({.local_only = true});
  EXPECT_EQ(1u, options.count);
  EXPECT_NSEQ(@YES, options[UIPasteboardOptionLocalOnly]);
}

// Tests that `expiration` populates `UIPasteboardOptionExpirationDate`.
TEST_F(PasteboardWriterTest, BuildUIPasteboardOptionsExpirationOnly) {
  NSDictionary<UIPasteboardOption, id>* options =
      BuildUIPasteboardOptions({.expiration = kExpiration});
  EXPECT_EQ(1u, options.count);
  ExpectExpirationDateNear(options, kExpiration);
}

// Tests that setting both `local_only` and `expiration` populates both keys.
TEST_F(PasteboardWriterTest, BuildUIPasteboardOptionsLocalOnlyAndExpiration) {
  NSDictionary<UIPasteboardOption, id>* options =
      BuildUIPasteboardOptions({.local_only = true, .expiration = kExpiration});
  EXPECT_EQ(2u, options.count);
  EXPECT_NSEQ(@YES, options[UIPasteboardOptionLocalOnly]);
  ExpectExpirationDateNear(options, kExpiration);
}

class PasteboardWriterMockTimeTest : public PlatformTest {};

// Tests that `BuildUIPasteboardOptions` uses real wall-clock time even when
// `base::Time::Now()` is mocked.
TEST_F(PasteboardWriterMockTimeTest, ExpirationUsesWallClockUnderMockTime) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  NSDictionary<UIPasteboardOption, id>* options =
      BuildUIPasteboardOptions({.expiration = kExpiration});
  EXPECT_EQ(1u, options.count);
  ExpectExpirationDateNear(options, kExpiration);
}

}  // namespace
