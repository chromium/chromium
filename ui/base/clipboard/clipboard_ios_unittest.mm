// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/clipboard/clipboard_ios.h"

#import <UIKit/UIKit.h>
#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/apple/foundation_util.h"
#include "base/apple/scoped_objc_class_swizzler.h"
#include "base/strings/sys_string_conversions.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/gtest_mac.h"
#include "testing/platform_test.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/clipboard_constants.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/gfx/codec/png_codec.h"
#include "url/gurl.h"

namespace ui {

namespace {

// Sample text written to the clipboard in tests.
constexpr char16_t kSampleText[] = u"sample_clipboard_text";

// Dimensions of the sample bitmap written in tests.
constexpr int kSampleBitmapSize = 2;

// Recorded arguments and swizzler reference for `-[UIPasteboard
// setItems:options:]`.
struct RecordedPasteboardWrite {
  int call_count = 0;
  NSArray<NSDictionary<NSString*, id>*>* last_items = nil;
  NSDictionary<UIPasteboardOption, id>* last_options = nil;
  std::unique_ptr<base::apple::ScopedObjCClassSwizzler> swizzler;
};

RecordedPasteboardWrite* g_recorded_write = nullptr;

// Creates a solid `kSampleBitmapSize` x `kSampleBitmapSize` N32 `SkBitmap`.
SkBitmap CreateTestBitmap() {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(kSampleBitmapSize, kSampleBitmapSize);
  bitmap.eraseColor(SK_ColorBLACK);
  return bitmap;
}

}  // namespace

}  // namespace ui

// Swizzle donor that records `-[UIPasteboard setItems:options:]` arguments for
// `generalPasteboard` and forwards every write to the original implementation.
@interface ClipboardIOSTestPasteboardSwizzler : NSObject
@end

@implementation ClipboardIOSTestPasteboardSwizzler

// Records `items` and `options` for `generalPasteboard` and forwards to the
// original `UIPasteboard` implementation.
- (void)setItems:(NSArray<NSDictionary<NSString*, id>*>*)items
         options:(NSDictionary<UIPasteboardOption, id>*)options {
  ASSERT_TRUE(ui::g_recorded_write && ui::g_recorded_write->swizzler);
  if (static_cast<id>(self) == UIPasteboard.generalPasteboard) {
    ui::g_recorded_write->call_count++;
    ui::g_recorded_write->last_items = [items copy];
    ui::g_recorded_write->last_options = [options copy];
  }
  ui::g_recorded_write->swizzler->InvokeOriginal<void>(self, _cmd, items,
                                                       options);
}

@end

namespace ui {

// Tests for `ClipboardIOS` pasteboard batching and privacy option handling.
class ClipboardIOSTest : public PlatformTest {
 protected:
  // PlatformTest:
  void SetUp() override {
    PlatformTest::SetUp();
    UIPasteboard.generalPasteboard.items = @[];
    g_recorded_write = &recorded_write_;
    recorded_write_.swizzler =
        std::make_unique<base::apple::ScopedObjCClassSwizzler>(
            [UIPasteboard.generalPasteboard class],
            [ClipboardIOSTestPasteboardSwizzler class],
            @selector(setItems:options:));
  }

  void TearDown() override {
    recorded_write_.swizzler.reset();
    g_recorded_write = nullptr;
    Clipboard::DestroyClipboardForCurrentThread();
    UIPasteboard.generalPasteboard.items = @[];
    PlatformTest::TearDown();
  }

  // Invokes `WritePortableAndPlatformRepresentations()` directly on the current
  // thread's `ClipboardIOS` with `objects` and `privacy_types`.
  void WriteObjectsWithPrivacyTypes(ClipboardIOS::ObjectMap objects,
                                    uint32_t privacy_types) {
    auto* clipboard =
        static_cast<ClipboardIOS*>(Clipboard::GetForCurrentThread());
    clipboard->WritePortableAndPlatformRepresentations(
        ClipboardBuffer::kCopyPaste, objects, /*raw_objects=*/{},
        /*platform_representations=*/{}, /*data_src=*/nullptr, privacy_types);
  }

  // Invokes `WritePortableAndPlatformRepresentations()` directly on the current
  // thread's `ClipboardIOS` with `text` and `privacy_types`.
  void WriteTextWithPrivacyTypes(std::string text, uint32_t privacy_types) {
    ClipboardIOS::Data data = ClipboardIOS::TextData{.data = std::move(text)};
    const size_t index = data.index();
    ClipboardIOS::ObjectMap objects;
    objects[index] = ClipboardIOS::ObjectMapParams(std::move(data));
    WriteObjectsWithPrivacyTypes(std::move(objects), privacy_types);
  }

  // Reads UTF-16 text synchronously from the current thread's `Clipboard`.
  std::u16string ReadTextSync() {
    base::test::TestFuture<std::u16string> future;
    Clipboard::GetForCurrentThread()->ReadText(ClipboardBuffer::kCopyPaste,
                                               /*data_dst=*/std::nullopt,
                                               future.GetCallback());
    return future.Get();
  }

  // Reads HTML markup synchronously from the current thread's `Clipboard`.
  std::u16string ReadHtmlSync() {
    base::test::TestFuture<std::u16string, GURL, uint32_t, uint32_t> future;
    Clipboard::GetForCurrentThread()->ReadHTML(ClipboardBuffer::kCopyPaste,
                                               /*data_dst=*/std::nullopt,
                                               future.GetCallback());
    return std::get<0>(future.Get());
  }

  // Reads PNG bytes synchronously from the current thread's `Clipboard`.
  std::vector<uint8_t> ReadPngSync() {
    base::test::TestFuture<const std::vector<uint8_t>&> future;
    Clipboard::GetForCurrentThread()->ReadPng(ClipboardBuffer::kCopyPaste,
                                              /*data_dst=*/std::nullopt,
                                              future.GetCallback());
    return future.Get();
  }

  // Verifies that the recorded write passed `UIPasteboardOptionLocalOnly` set
  // to `@YES` and `UIPasteboardOptionExpirationDate` matching
  // `ClipboardIOS::kPrivacyExpiration` relative to `[before_write, Now()]`.
  void ExpectPrivateOptions(base::Time before_write) const {
    ASSERT_TRUE(recorded_write_.last_options);
    EXPECT_EQ(2u, recorded_write_.last_options.count);
    EXPECT_NSEQ(@YES,
                recorded_write_.last_options[UIPasteboardOptionLocalOnly]);
    ExpectExpirationDate(
        recorded_write_.last_options[UIPasteboardOptionExpirationDate],
        before_write);
  }

  // Verifies that `value` is an `NSDate` matching `kPrivacyExpiration` relative
  // to `[before_write, Now()]`.
  void ExpectExpirationDate(id value, base::Time before_write) const {
    // Tolerance for floating-point rounding when converting `base::Time` to and
    // from `NSDate`.
    constexpr base::TimeDelta kExpirationRoundingTolerance = base::Seconds(1);
    NSDate* expiration_date = base::apple::ObjCCast<NSDate>(value);
    ASSERT_TRUE(expiration_date);
    const base::Time expiration = base::Time::FromNSDate(expiration_date);
    const base::Time after_write = base::Time::Now();
    EXPECT_GE(expiration, before_write + ClipboardIOS::kPrivacyExpiration -
                              kExpirationRoundingTolerance);
    EXPECT_LE(expiration, after_write + ClipboardIOS::kPrivacyExpiration +
                              kExpirationRoundingTolerance);
  }

  // Verifies that `ReadPngSync()` decodes to a `kSampleBitmapSize` square.
  void ExpectDecodedSamplePng() {
    std::vector<uint8_t> png_bytes = ReadPngSync();
    ASSERT_FALSE(png_bytes.empty());
    SkBitmap decoded = gfx::PNGCodec::Decode(png_bytes);
    ASSERT_FALSE(decoded.isNull());
    EXPECT_EQ(kSampleBitmapSize, decoded.width());
    EXPECT_EQ(kSampleBitmapSize, decoded.height());
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::UI};
  RecordedPasteboardWrite recorded_write_;
};

// Tests that a standard write passes empty options and stores text.
TEST_F(ClipboardIOSTest, WriteTextStandardOptions) {
  {
    ScopedClipboardWriter writer(ClipboardBuffer::kCopyPaste);
    writer.WriteText(kSampleText);
  }

  EXPECT_EQ(1, recorded_write_.call_count);
  ASSERT_TRUE(recorded_write_.last_options);
  EXPECT_EQ(0u, recorded_write_.last_options.count);
  EXPECT_FALSE(
      Clipboard::GetForCurrentThread()->IsMarkedByOriginatorAsConfidential());
  EXPECT_NSEQ(base::SysUTF16ToNSString(kSampleText),
              UIPasteboard.generalPasteboard.string);
  EXPECT_EQ(kSampleText, ReadTextSync());
}

// Tests that `MarkAsOffTheRecord()` sets local-only and expiration options
// without marking the item as confidential.
TEST_F(ClipboardIOSTest, WriteTextOffTheRecordSetsLocalOnlyAndExpiration) {
  const base::Time before_write = base::Time::Now();
  {
    ScopedClipboardWriter writer(ClipboardBuffer::kCopyPaste);
    writer.WriteText(kSampleText);
    writer.MarkAsOffTheRecord();
  }

  EXPECT_EQ(1, recorded_write_.call_count);
  ExpectPrivateOptions(before_write);
  EXPECT_FALSE(
      Clipboard::GetForCurrentThread()->IsMarkedByOriginatorAsConfidential());
  EXPECT_EQ(kSampleText, ReadTextSync());
}

// Tests that `MarkAsConfidential()` sets local-only, expiration, and the
// concealed pasteboard type.
TEST_F(ClipboardIOSTest,
       WriteTextConfidentialSetsLocalOnlyExpirationAndConcealedType) {
  const base::Time before_write = base::Time::Now();
  {
    ScopedClipboardWriter writer(ClipboardBuffer::kCopyPaste);
    writer.WriteText(kSampleText);
    writer.MarkAsConfidential();
  }

  EXPECT_EQ(1, recorded_write_.call_count);
  ExpectPrivateOptions(before_write);
  EXPECT_TRUE(
      Clipboard::GetForCurrentThread()->IsMarkedByOriginatorAsConfidential());
  EXPECT_EQ(kSampleText, ReadTextSync());
}

// Tests that `kNoCloudClipboard` and `kNoLocalClipboardHistory` each control
// their own `UIPasteboardOption` independently.
TEST_F(ClipboardIOSTest, WritePrivacyFlagsIndividually) {
  WriteTextWithPrivacyTypes("cloud_only",
                            Clipboard::PrivacyTypes::kNoCloudClipboard);
  EXPECT_EQ(1, recorded_write_.call_count);
  ASSERT_TRUE(recorded_write_.last_options);
  EXPECT_EQ(1u, recorded_write_.last_options.count);
  EXPECT_NSEQ(@YES, recorded_write_.last_options[UIPasteboardOptionLocalOnly]);
  EXPECT_FALSE(
      Clipboard::GetForCurrentThread()->IsMarkedByOriginatorAsConfidential());

  const base::Time before_write = base::Time::Now();
  WriteTextWithPrivacyTypes("history_only",
                            Clipboard::PrivacyTypes::kNoLocalClipboardHistory);
  EXPECT_EQ(2, recorded_write_.call_count);
  ASSERT_TRUE(recorded_write_.last_options);
  EXPECT_EQ(1u, recorded_write_.last_options.count);
  ExpectExpirationDate(
      recorded_write_.last_options[UIPasteboardOptionExpirationDate],
      before_write);
  EXPECT_FALSE(
      Clipboard::GetForCurrentThread()->IsMarkedByOriginatorAsConfidential());
}

// Tests that `kNoDisplay` alone marks non-empty writes confidential without
// setting pasteboard options, and empty writes clear without options or tags.
TEST_F(ClipboardIOSTest, WriteNoDisplayOnlyAndEmptyWrite) {
  WriteTextWithPrivacyTypes("concealed_only",
                            Clipboard::PrivacyTypes::kNoDisplay);
  EXPECT_EQ(1, recorded_write_.call_count);
  ASSERT_TRUE(recorded_write_.last_options);
  EXPECT_EQ(0u, recorded_write_.last_options.count);
  EXPECT_TRUE(
      Clipboard::GetForCurrentThread()->IsMarkedByOriginatorAsConfidential());

  WriteObjectsWithPrivacyTypes(
      {}, Clipboard::PrivacyTypes::kNoDisplay |
              Clipboard::PrivacyTypes::kNoCloudClipboard |
              Clipboard::PrivacyTypes::kNoLocalClipboardHistory);
  EXPECT_EQ(2, recorded_write_.call_count);
  ASSERT_TRUE(recorded_write_.last_items);
  EXPECT_EQ(0u, recorded_write_.last_items.count);
  ASSERT_TRUE(recorded_write_.last_options);
  EXPECT_EQ(0u, recorded_write_.last_options.count);
  EXPECT_FALSE(
      Clipboard::GetForCurrentThread()->IsMarkedByOriginatorAsConfidential());
}

// Tests that writing both text and a bitmap merges both representations into a
// single pasteboard item so first-item reads (`string` and `image`) both work.
TEST_F(ClipboardIOSTest, WriteBitmapAndTextOffTheRecordPreservesAllItems) {
  const base::Time before_write = base::Time::Now();
  {
    ScopedClipboardWriter writer(ClipboardBuffer::kCopyPaste);
    writer.WriteText(kSampleText);
    writer.WriteImage(CreateTestBitmap());
    writer.MarkAsOffTheRecord();
  }

  EXPECT_EQ(1, recorded_write_.call_count);
  ASSERT_TRUE(recorded_write_.last_items);
  EXPECT_EQ(1u, recorded_write_.last_items.count);
  ExpectPrivateOptions(before_write);
  EXPECT_NSEQ(base::SysUTF16ToNSString(kSampleText),
              UIPasteboard.generalPasteboard.string);
  EXPECT_NE(nil, UIPasteboard.generalPasteboard.image);
  EXPECT_EQ(kSampleText, ReadTextSync());
  ExpectDecodedSamplePng();
}

// Tests that writing both a bitmap and HTML merges them into item 0 so both
// `ReadHTML()` (which checks item 0 types) and `ReadPng()` succeed.
TEST_F(ClipboardIOSTest, WriteBitmapAndHtmlPreservesBothFirstItemReads) {
  constexpr char16_t kSampleHtml[] = u"<b>sample_html</b>";
  const base::Time before_write = base::Time::Now();
  {
    ScopedClipboardWriter writer(ClipboardBuffer::kCopyPaste);
    writer.WriteImage(CreateTestBitmap());
    writer.WriteHTML(kSampleHtml, /*source_url=*/"");
    writer.MarkAsOffTheRecord();
  }

  EXPECT_EQ(1, recorded_write_.call_count);
  ASSERT_TRUE(recorded_write_.last_items);
  EXPECT_EQ(1u, recorded_write_.last_items.count);
  ExpectPrivateOptions(before_write);
  EXPECT_NE(std::u16string::npos, ReadHtmlSync().find(kSampleHtml));
  ExpectDecodedSamplePng();
}

// Tests that writing multiple files splits colliding filename keys across
// separate pasteboard items and tags every item confidential when requested.
TEST_F(ClipboardIOSTest, WriteMultipleFilenamesConfidentialTagsEveryItem) {
  constexpr char kSampleTwoFilesUriList[] =
      "file:///tmp/first.txt\r\nfile:///tmp/second.txt";
  const base::Time before_write = base::Time::Now();
  {
    ScopedClipboardWriter writer(ClipboardBuffer::kCopyPaste);
    writer.WriteFilenames(kSampleTwoFilesUriList);
    writer.MarkAsConfidential();
  }

  EXPECT_EQ(1, recorded_write_.call_count);
  ASSERT_TRUE(recorded_write_.last_items);
  ASSERT_EQ(2u, recorded_write_.last_items.count);
  EXPECT_NE(nil, recorded_write_.last_items[0][kUTTypeConfidentialData]);
  EXPECT_NE(nil, recorded_write_.last_items[1][kUTTypeConfidentialData]);
  ExpectPrivateOptions(before_write);
  EXPECT_TRUE(
      Clipboard::GetForCurrentThread()->IsMarkedByOriginatorAsConfidential());
}

}  // namespace ui
