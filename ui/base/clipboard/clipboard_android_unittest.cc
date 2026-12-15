// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/clipboard/clipboard_android.h"

#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/containers/flat_set.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/pickle.h"
#include "base/run_loop.h"
#include "base/synchronization/waitable_event.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/threading/thread_restrictions.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_format_type.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/data_transfer_policy/data_transfer_endpoint.h"
#include "url/gurl.h"

namespace ui {

class ClipboardAndroidTest : public testing::Test {
 protected:
  void SetUp() override {
    clipboard_ = Clipboard::GetForCurrentThread();
    ASSERT_TRUE(clipboard_);
  }

  raw_ptr<Clipboard> clipboard_;
};

TEST_F(ClipboardAndroidTest, EraseCustomDataTest) {
  std::string test_data = "test_custom_data";
  std::string encoded_data = base::Base64Encode(test_data);
  SetCustomClipDataForTesting(encoded_data);
  std::u16string type = u"text/custom";

  clipboard_->ReadDataTransferCustomData(ClipboardBuffer::kCopyPaste, type,
                                         /*data_dst=*/std::nullopt,
                                         base::DoNothing());

  // Verify the clipboard map now contains the custom data type.
  base::flat_set<ClipboardFormatType> formats;
  clipboard_->GetAllAvailableFormats(
      ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      base::BindOnce(
          [](base::flat_set<ClipboardFormatType>* out,
             base::flat_set<ClipboardFormatType> f) { *out = std::move(f); },
          &formats));
  EXPECT_TRUE(formats.contains(ClipboardFormatType::DataTransferCustomType()));

  // Clear the custom clip data and notify the clipboard of the change.
  SetCustomClipDataForTesting(std::nullopt);
  static_cast<ClipboardAndroid*>(clipboard_)->OnPrimaryClipChanged(nullptr);

  clipboard_->ReadDataTransferCustomData(ClipboardBuffer::kCopyPaste, type,
                                         /*data_dst=*/std::nullopt,
                                         base::DoNothing());

  formats.clear();
  clipboard_->GetAllAvailableFormats(
      ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      base::BindOnce(
          [](base::flat_set<ClipboardFormatType>* out,
             base::flat_set<ClipboardFormatType> f) { *out = std::move(f); },
          &formats));
  EXPECT_FALSE(formats.contains(ClipboardFormatType::DataTransferCustomType()));
}

TEST_F(ClipboardAndroidTest, GetAvailableFormats) {
  // Clear the clipboard to ensure a clean state.
  clipboard_->Clear(ClipboardBuffer::kCopyPaste);

  // Write some text to the clipboard.
  {
    ScopedClipboardWriter writer(ClipboardBuffer::kCopyPaste);
    writer.WriteText(u"test text");
  }

  std::vector<ClipboardFormatType> requested_formats = {
      ClipboardFormatType::PlainTextType(),
      ClipboardFormatType::UrlType(),
      ClipboardFormatType::HtmlType(),
  };

  base::flat_set<ClipboardFormatType> formats;
  clipboard_->GetAvailableFormats(
      ClipboardBuffer::kCopyPaste, requested_formats, /*data_dst=*/std::nullopt,
      base::BindOnce(
          [](base::flat_set<ClipboardFormatType>* out,
             base::flat_set<ClipboardFormatType> f) { *out = std::move(f); },
          &formats));

  // Verify that GetAvailableFormats correctly filters down to just the
  // requested formats that are actually present.
  EXPECT_TRUE(formats.contains(ClipboardFormatType::PlainTextType()));
  EXPECT_FALSE(formats.contains(ClipboardFormatType::UrlType()));
  EXPECT_FALSE(formats.contains(ClipboardFormatType::HtmlType()));
  EXPECT_FALSE(formats.contains(ClipboardFormatType::FilenamesType()));
}

TEST_F(ClipboardAndroidTest, StaleImageFormatsClearedOnPrimaryClipChanged) {
  clipboard_->Clear(ClipboardBuffer::kCopyPaste);
  {
    ScopedClipboardWriter writer(ClipboardBuffer::kCopyPaste);
    SkBitmap bitmap;
    bitmap.allocN32Pixels(1, 1);
    writer.WriteImage(bitmap);
  }

  auto get_all_formats = [&]() {
    base::flat_set<ClipboardFormatType> formats;
    clipboard_->GetAllAvailableFormats(
        ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
        base::BindOnce(
            [](base::flat_set<ClipboardFormatType>* out,
               base::flat_set<ClipboardFormatType> f) { *out = std::move(f); },
            &formats));
    return formats;
  };

  base::flat_set<ClipboardFormatType> formats = get_all_formats();
  EXPECT_TRUE(formats.contains(ClipboardFormatType::PngType()));
  EXPECT_TRUE(formats.contains(ClipboardFormatType::BitmapType()));

  static_cast<ClipboardAndroid*>(clipboard_)->OnPrimaryClipChanged(nullptr);

  // Stale PngType/BitmapType must not be reported while map_ is out of date.
  formats = get_all_formats();
  EXPECT_FALSE(formats.contains(ClipboardFormatType::PngType()));
  EXPECT_FALSE(formats.contains(ClipboardFormatType::BitmapType()));

  // Trigger UpdateFromAndroidClipboard() and verify PngType was erased.
  clipboard_->ReadText(ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
                       base::DoNothing());
  formats = get_all_formats();
  EXPECT_FALSE(formats.contains(ClipboardFormatType::PngType()));
  EXPECT_FALSE(formats.contains(ClipboardFormatType::BitmapType()));
}

TEST_F(ClipboardAndroidTest, ClearLocalOnlyFormats) {
  {
    ScopedClipboardWriter writer(ClipboardBuffer::kCopyPaste);
    writer.WriteSvg(u"<svg></svg>");
  }
  auto read_svg = [&]() {
    std::u16string svg;
    clipboard_->ReadSvg(
        ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
        base::BindLambdaForTesting([&](std::u16string s) { svg = s; }));
    return svg;
  };
  EXPECT_EQ(u"<svg></svg>", read_svg());

  static_cast<ClipboardAndroid*>(clipboard_)->ClearLocalOnlyFormats();
  EXPECT_EQ(u"", read_svg());
}

TEST_F(ClipboardAndroidTest, OnPrimaryClipUnavailableInvalidatesCache) {
  clipboard_->Clear(ClipboardBuffer::kCopyPaste);
  {
    ScopedClipboardWriter writer(
        ClipboardBuffer::kCopyPaste,
        std::make_unique<DataTransferEndpoint>(GURL("https://example.com")));
    SkBitmap bitmap;
    bitmap.allocN32Pixels(1, 1);
    writer.WriteImage(bitmap);
  }
  auto* android_clipboard = static_cast<ClipboardAndroid*>(clipboard_);
  const auto seq_before =
      clipboard_->GetSequenceNumber(ClipboardBuffer::kCopyPaste);

  android_clipboard->OnPrimaryClipUnavailable(/*clip_changed=*/false);
  const auto seq_after =
      clipboard_->GetSequenceNumber(ClipboardBuffer::kCopyPaste);
  EXPECT_NE(seq_before, seq_after);

  // Empty read clears stale source metadata and keeps the cache out of date.
  clipboard_->ReadText(ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
                       base::DoNothing());
  clipboard_->GetSource(
      ClipboardBuffer::kCopyPaste,
      base::BindLambdaForTesting([](std::optional<DataTransferEndpoint> src) {
        EXPECT_FALSE(src.has_value());
      }));
  android_clipboard->OnPrimaryClipUnavailable(/*clip_changed=*/false);
  EXPECT_EQ(seq_after,
            clipboard_->GetSequenceNumber(ClipboardBuffer::kCopyPaste));
}

TEST_F(ClipboardAndroidTest, OnPrimaryClipUnavailableClipChanged) {
  clipboard_->Clear(ClipboardBuffer::kCopyPaste);
  {
    ScopedClipboardWriter writer(ClipboardBuffer::kCopyPaste);
    writer.WriteText(u"hello");
  }
  auto* android_clipboard = static_cast<ClipboardAndroid*>(clipboard_);
  const base::Time last_modified = clipboard_->GetLastModifiedTime();
  const auto seq0 = clipboard_->GetSequenceNumber(ClipboardBuffer::kCopyPaste);

  // A clip-change with null description bumps sequence number without advancing
  // last_modified_time_, even when already out of date.
  android_clipboard->OnPrimaryClipUnavailable(/*clip_changed=*/true);
  const auto seq1 = clipboard_->GetSequenceNumber(ClipboardBuffer::kCopyPaste);
  EXPECT_NE(seq0, seq1);
  EXPECT_EQ(last_modified, clipboard_->GetLastModifiedTime());

  android_clipboard->OnPrimaryClipUnavailable(/*clip_changed=*/true);
  EXPECT_NE(seq1, clipboard_->GetSequenceNumber(ClipboardBuffer::kCopyPaste));
  EXPECT_EQ(last_modified, clipboard_->GetLastModifiedTime());
}

TEST_F(ClipboardAndroidTest, OnPrimaryClipUnavailablePreservesSvg) {
  {
    ScopedClipboardWriter writer(ClipboardBuffer::kCopyPaste);
    writer.WriteSvg(u"<svg></svg>");
  }
  static_cast<ClipboardAndroid*>(clipboard_)
      ->OnPrimaryClipUnavailable(/*clip_changed=*/false);
  std::u16string svg;
  clipboard_->ReadSvg(
      ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      base::BindLambdaForTesting([&](std::u16string s) { svg = s; }));
  EXPECT_EQ(u"<svg></svg>", svg);
}

TEST_F(ClipboardAndroidTest, OnNativeImageClipWrittenFailureInvalidatesCache) {
  clipboard_->Clear(ClipboardBuffer::kCopyPaste);
  {
    ScopedClipboardWriter writer(
        ClipboardBuffer::kCopyPaste,
        std::make_unique<DataTransferEndpoint>(GURL("https://example.com")));
    SkBitmap bitmap;
    bitmap.allocN32Pixels(1, 1);
    writer.WriteImage(bitmap);
  }
  static_cast<ClipboardAndroid*>(clipboard_)
      ->OnNativeImageClipWritten(/*j_timestamp_ms=*/0);

  clipboard_->GetAllAvailableFormats(
      ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      base::BindLambdaForTesting([](base::flat_set<ClipboardFormatType> fmts) {
        EXPECT_FALSE(fmts.contains(ClipboardFormatType::PngType()));
      }));
  clipboard_->ReadText(ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
                       base::DoNothing());
  clipboard_->GetSource(
      ClipboardBuffer::kCopyPaste,
      base::BindLambdaForTesting([](std::optional<DataTransferEndpoint> src) {
        EXPECT_FALSE(src.has_value());
      }));
}

TEST_F(ClipboardAndroidTest, ReentrantReadInsideGetSourceCallback) {
  const ClipboardFormatType test_format =
      ClipboardFormatType::CustomPlatformType("chromium/x-test-token");

  // First, verify when clipboard is cleared.
  clipboard_->Clear(ClipboardBuffer::kCopyPaste);
  bool first_callback_ran = false;
  clipboard_->GetSource(
      ClipboardBuffer::kCopyPaste,
      base::BindLambdaForTesting(
          [&](std::optional<DataTransferEndpoint> source) {
            first_callback_ran = true;
            EXPECT_FALSE(source.has_value());

            std::string read_data = "initial";
            clipboard_->ReadData(
                test_format, /*data_dst=*/std::nullopt,
                base::BindLambdaForTesting(
                    [&](std::string data) { read_data = std::move(data); }));
            EXPECT_TRUE(read_data.empty());

            std::u16string read_text = u"initial";
            clipboard_->ReadText(
                ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
                base::BindLambdaForTesting(
                    [&](std::u16string text) { read_text = std::move(text); }));
            EXPECT_TRUE(read_text.empty());
          }));
  EXPECT_TRUE(first_callback_ran);

  // Second, write text, pickled custom data, and a URL DataTransferEndpoint.
  base::Pickle pickle;
  pickle.WriteString("test_payload");
  std::string expected_pickle_bytes(pickle.AsStringView());

  {
    ScopedClipboardWriter writer(
        ClipboardBuffer::kCopyPaste,
        std::make_unique<DataTransferEndpoint>(GURL("https://example.com")));
    writer.WriteText(u"hello");
    writer.WritePickledData(pickle, test_format);
  }

  bool second_callback_ran = false;
  clipboard_->GetSource(
      ClipboardBuffer::kCopyPaste,
      base::BindLambdaForTesting(
          [&](std::optional<DataTransferEndpoint> source) {
            second_callback_ran = true;
            ASSERT_TRUE(source.has_value());
            EXPECT_TRUE(source->IsUrlType());
            ASSERT_TRUE(source->GetURL());
            EXPECT_EQ(*source->GetURL(), GURL("https://example.com"));

            std::string read_data;
            clipboard_->ReadData(
                test_format, /*data_dst=*/std::nullopt,
                base::BindLambdaForTesting(
                    [&](std::string data) { read_data = std::move(data); }));
            EXPECT_EQ(read_data, expected_pickle_bytes);

            std::u16string read_text;
            clipboard_->ReadText(
                ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
                base::BindLambdaForTesting(
                    [&](std::u16string text) { read_text = std::move(text); }));
            EXPECT_EQ(read_text, u"hello");
          }));
  EXPECT_TRUE(second_callback_ran);
}

TEST_F(ClipboardAndroidTest, GetSourcePreservesOffTheRecord) {
  auto get_source = [&]() {
    std::optional<DataTransferEndpoint> result;
    clipboard_->GetSource(ClipboardBuffer::kCopyPaste,
                          base::BindLambdaForTesting(
                              [&](std::optional<DataTransferEndpoint> src) {
                                result = std::move(src);
                              }));
    return result;
  };

  clipboard_->Clear(ClipboardBuffer::kCopyPaste);
  EXPECT_FALSE(get_source().has_value());

  {
    ScopedClipboardWriter writer(
        ClipboardBuffer::kCopyPaste,
        std::make_unique<DataTransferEndpoint>(
            GURL("https://incognito.example.com"),
            DataTransferEndpointOptions{.off_the_record = true}));
    writer.WriteText(u"secret");
  }
  std::optional<DataTransferEndpoint> otr_source = get_source();
  ASSERT_TRUE(otr_source.has_value());
  ASSERT_TRUE(otr_source->IsUrlType());
  ASSERT_TRUE(otr_source->GetURL());
  EXPECT_EQ(*otr_source->GetURL(), GURL("https://incognito.example.com"));
  EXPECT_TRUE(otr_source->off_the_record());

  // Subsequent regular write must reset `off_the_record` to false.
  {
    ScopedClipboardWriter writer(
        ClipboardBuffer::kCopyPaste,
        std::make_unique<DataTransferEndpoint>(
            GURL("https://regular.example.com"),
            DataTransferEndpointOptions{.off_the_record = false}));
    writer.WriteText(u"public");
  }
  std::optional<DataTransferEndpoint> regular_source = get_source();
  ASSERT_TRUE(regular_source.has_value());
  ASSERT_TRUE(regular_source->IsUrlType());
  ASSERT_TRUE(regular_source->GetURL());
  EXPECT_EQ(*regular_source->GetURL(), GURL("https://regular.example.com"));
  EXPECT_FALSE(regular_source->off_the_record());

  // Write without a data source must clear the stored source metadata.
  {
    ScopedClipboardWriter writer(ClipboardBuffer::kCopyPaste);
    writer.WriteText(u"no source");
  }
  EXPECT_FALSE(get_source().has_value());

  // Clear() after an off-the-record write must also clear source metadata.
  {
    ScopedClipboardWriter writer(
        ClipboardBuffer::kCopyPaste,
        std::make_unique<DataTransferEndpoint>(
            GURL("https://incognito2.example.com"),
            DataTransferEndpointOptions{.off_the_record = true}));
    writer.WriteText(u"secret 2");
  }
  EXPECT_TRUE(get_source().has_value());
  clipboard_->Clear(ClipboardBuffer::kCopyPaste);
  EXPECT_FALSE(get_source().has_value());
}

TEST_F(ClipboardAndroidTest, CoalescesConcurrentReadPngForSameSequenceNumber) {
  base::test::TaskEnvironment task_environment;
  base::ScopedClosureRunner reset_callback(base::BindOnce(
      []() { SetGetPngDataCallbackForTesting(base::NullCallback()); }));

  base::WaitableEvent started;
  base::WaitableEvent release;
  std::atomic<int> call_count{0};
  const std::vector<uint8_t> kExpectedPng = {0x89, 'P', 'N', 'G'};

  SetGetPngDataCallbackForTesting(base::BindLambdaForTesting([&]() {
    call_count.fetch_add(1);
    started.Signal();
    base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
    release.Wait();
    return kExpectedPng;
  }));

  std::vector<std::vector<uint8_t>> results(3);
  int completed = 0;
  base::RunLoop run_loop;
  for (size_t i = 0; i < results.size(); ++i) {
    clipboard_->ReadPng(
        ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
        base::BindLambdaForTesting([&, i](const std::vector<uint8_t>& png) {
          results[i] = png;
          if (++completed == static_cast<int>(results.size())) {
            run_loop.Quit();
          }
        }));
  }

  started.Wait();
  release.Signal();
  run_loop.Run();

  EXPECT_EQ(call_count.load(), 1);
  for (const auto& result : results) {
    EXPECT_EQ(result, kExpectedPng);
  }
}

TEST_F(ClipboardAndroidTest, DoesNotCoalesceReadPngAcrossSequenceNumbers) {
  base::test::TaskEnvironment task_environment;
  base::ScopedClosureRunner reset_callback(base::BindOnce(
      []() { SetGetPngDataCallbackForTesting(base::NullCallback()); }));

  base::WaitableEvent first_started;
  base::WaitableEvent release_first;
  std::atomic<int> call_count{0};
  std::atomic<int> in_flight{0};
  const std::vector<uint8_t> kFirstPng = {1, 2, 3};
  const std::vector<uint8_t> kSecondPng = {4, 5, 6};

  SetGetPngDataCallbackForTesting(base::BindLambdaForTesting([&]() {
    EXPECT_EQ(in_flight.fetch_add(1), 0);
    int n = call_count.fetch_add(1) + 1;
    if (n == 1) {
      first_started.Signal();
      base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
      release_first.Wait();
      in_flight.fetch_sub(1);
      return kFirstPng;
    }
    in_flight.fetch_sub(1);
    return kSecondPng;
  }));

  std::vector<uint8_t> first_result;
  std::vector<uint8_t> second_result;
  int completed = 0;
  base::RunLoop run_loop;

  clipboard_->ReadPng(
      ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      base::BindLambdaForTesting([&](const std::vector<uint8_t>& png) {
        first_result = png;
        if (++completed == 2) {
          run_loop.Quit();
        }
      }));

  first_started.Wait();
  static_cast<ClipboardAndroid*>(clipboard_)->OnPrimaryClipChanged(nullptr);

  clipboard_->ReadPng(
      ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      base::BindLambdaForTesting([&](const std::vector<uint8_t>& png) {
        second_result = png;
        if (++completed == 2) {
          run_loop.Quit();
        }
      }));

  release_first.Signal();
  run_loop.Run();

  EXPECT_EQ(call_count.load(), 2);
  EXPECT_EQ(first_result, kFirstPng);
  EXPECT_EQ(second_result, kSecondPng);
}

TEST_F(ClipboardAndroidTest,
       DoesNotCoalesceReadPngAcrossOnNativeImageClipWritten) {
  base::test::TaskEnvironment task_environment;
  base::ScopedClosureRunner reset_callback(base::BindOnce(
      []() { SetGetPngDataCallbackForTesting(base::NullCallback()); }));

  base::WaitableEvent first_started;
  base::WaitableEvent release_first;
  std::atomic<int> call_count{0};
  std::atomic<int> in_flight{0};
  const std::vector<uint8_t> kFirstPng = {1, 2, 3};
  const std::vector<uint8_t> kSecondPng = {4, 5, 6};

  SetGetPngDataCallbackForTesting(base::BindLambdaForTesting([&]() {
    EXPECT_EQ(in_flight.fetch_add(1), 0);
    int n = call_count.fetch_add(1) + 1;
    if (n == 1) {
      first_started.Signal();
      base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
      release_first.Wait();
      in_flight.fetch_sub(1);
      return kFirstPng;
    }
    in_flight.fetch_sub(1);
    return kSecondPng;
  }));

  std::vector<uint8_t> first_result;
  std::vector<uint8_t> second_result;
  int completed = 0;
  base::RunLoop run_loop;

  clipboard_->ReadPng(
      ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      base::BindLambdaForTesting([&](const std::vector<uint8_t>& png) {
        first_result = png;
        if (++completed == 2) {
          run_loop.Quit();
        }
      }));

  first_started.Wait();
  // OnNativeImageClipWritten() marks the cache out of date without changing
  // sequence_number_; a subsequent ReadPng() must still dispatch a fresh read.
  static_cast<ClipboardAndroid*>(clipboard_)
      ->OnNativeImageClipWritten(/*j_timestamp_ms=*/0);

  clipboard_->ReadPng(
      ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      base::BindLambdaForTesting([&](const std::vector<uint8_t>& png) {
        second_result = png;
        if (++completed == 2) {
          run_loop.Quit();
        }
      }));

  release_first.Signal();
  run_loop.Run();

  EXPECT_EQ(call_count.load(), 2);
  EXPECT_EQ(first_result, kFirstPng);
  EXPECT_EQ(second_result, kSecondPng);
}

}  // namespace ui
