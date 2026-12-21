// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/user_data_importer/content/content_bookmark_parser.h"

#include <stdint.h>

#include <array>
#include <optional>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_file.h"
#include "base/files/scoped_temp_dir.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "components/user_data_importer/content/content_bookmark_parser_in_utility_process.h"
#include "components/user_data_importer/content/fake_bookmark_html_parser.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/favicon_size.h"

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID)
#include <poll.h>

#include "base/posix/eintr_wrapper.h"
#endif

namespace user_data_importer {

namespace {

// Bookmarks exported by Safari, with one entry in its Reading List.
constexpr char kSafariBookmarksWithReadingList[] =
    R"(<!DOCTYPE NETSCAPE-Bookmark-file-1>
<DT><H3 id="com.apple.ReadingList">Reading List</H3>
<DL><p>
  <DT><A HREF="https://www.example.com/article">Article</A>
</DL><p>
)";

}  // namespace

class ContentBookmarkParserTest : public testing::Test {
 public:
  ContentBookmarkParserTest() = default;
  ~ContentBookmarkParserTest() override = default;

  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    test_parser_ = std::make_unique<FakeBookmarkHtmlParser>();
    InitParser(ContentBookmarkParser::SafariReadingList::kAsBookmarks);
  }

  // Creates `parser_`, replacing the one which `SetUp()` created, and connects
  // it to `test_parser_`.
  void InitParser(
      ContentBookmarkParser::SafariReadingList safari_reading_list) {
    parser_.reset();
    receiver_.reset();
    parser_ = std::make_unique<ContentBookmarkParser>(safari_reading_list);
    mojo::PendingRemote<mojom::BookmarkHtmlParser> remote;
    receiver_ = std::make_unique<mojo::Receiver<mojom::BookmarkHtmlParser>>(
        test_parser_.get(), remote.InitWithNewPipeAndPassReceiver());
    parser_->SetServiceForTesting(std::move(remote));
  }

  void TearDown() override {
    // Reset the parser and receiver to allow the test parser to be deleted.
    parser_.reset();
    receiver_.reset();
    task_environment_.RunUntilIdle();
  }

 protected:
  base::test::TaskEnvironment task_environment_;
  base::ScopedTempDir temp_dir_;
  std::unique_ptr<ContentBookmarkParser> parser_;
  std::unique_ptr<FakeBookmarkHtmlParser> test_parser_;
  std::unique_ptr<mojo::Receiver<mojom::BookmarkHtmlParser>> receiver_;
};

TEST_F(ContentBookmarkParserTest, ParseFile) {
  base::FilePath file_path = temp_dir_.GetPath().AppendASCII("bookmarks.html");
  std::string file_content = "<html><body>...</body></html>";
  ASSERT_TRUE(base::WriteFile(file_path, file_content));

  base::test::TestFuture<BookmarkParser::BookmarkParsingResult> future;
  parser_->Parse(file_path, future.GetCallback());
  EXPECT_TRUE(future.Get().has_value());
}

// Tests that, by default, the entries of Safari's Reading List folder are
// parsed as bookmarks.
TEST_F(ContentBookmarkParserTest, SafariReadingListAsBookmarksByDefault) {
  base::FilePath file_path = temp_dir_.GetPath().AppendASCII("bookmarks.html");
  ASSERT_TRUE(base::WriteFile(file_path, kSafariBookmarksWithReadingList));

  base::test::TestFuture<BookmarkParser::BookmarkParsingResult> future;
  parser_->Parse(file_path, future.GetCallback());
  ASSERT_TRUE(future.Get().has_value());

  const BookmarkParser::ParsedBookmarks& result = future.Get().value();
  ASSERT_EQ(1u, result.bookmarks.size());
  EXPECT_EQ(u"Article", result.bookmarks[0].title);
  EXPECT_TRUE(result.reading_list.empty());
}

// Tests that the entries of Safari's Reading List folder are parsed as Reading
// List entries when the parser is created to separate them.
TEST_F(ContentBookmarkParserTest, SafariReadingListSeparated) {
  InitParser(ContentBookmarkParser::SafariReadingList::kSeparate);

  base::FilePath file_path = temp_dir_.GetPath().AppendASCII("bookmarks.html");
  ASSERT_TRUE(base::WriteFile(file_path, kSafariBookmarksWithReadingList));

  base::test::TestFuture<BookmarkParser::BookmarkParsingResult> future;
  parser_->Parse(file_path, future.GetCallback());
  ASSERT_TRUE(future.Get().has_value());

  const BookmarkParser::ParsedBookmarks& result = future.Get().value();
  EXPECT_TRUE(result.bookmarks.empty());
  ASSERT_EQ(1u, result.reading_list.size());
  EXPECT_EQ(u"Article", result.reading_list[0].title);
}

TEST_F(ContentBookmarkParserTest, ParseBaseFile) {
  base::FilePath file_path = temp_dir_.GetPath().AppendASCII("bookmarks.html");
  std::string file_content = "<html><body>...</body></html>";
  ASSERT_TRUE(base::WriteFile(file_path, file_content));

  base::File file(file_path, base::File::FLAG_OPEN | base::File::FLAG_READ);
  ASSERT_TRUE(file.IsValid());

  base::test::TestFuture<BookmarkParser::BookmarkParsingResult> future;
  parser_->Parse(std::move(file), future.GetCallback());
  EXPECT_TRUE(future.Get().has_value());
}

TEST_F(ContentBookmarkParserTest, ParseNonExistentFile) {
  base::FilePath file_path =
      temp_dir_.GetPath().AppendASCII("non_existent.html");
  base::test::TestFuture<BookmarkParser::BookmarkParsingResult> future;
  parser_->Parse(file_path, future.GetCallback());
  const auto& result = future.Get();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(BookmarkParser::BookmarkParsingError::kFailedToReadFile,
            result.error());
}

TEST_F(ContentBookmarkParserTest, ParseEmptyFile) {
  base::FilePath file_path = temp_dir_.GetPath().AppendASCII("bookmarks.html");
  std::string file_content;
  ASSERT_TRUE(base::WriteFile(file_path, file_content));
  base::test::TestFuture<BookmarkParser::BookmarkParsingResult> future;
  parser_->Parse(file_path, future.GetCallback());
  const auto& result = future.Get();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(BookmarkParser::BookmarkParsingError::kFailedToReadFile,
            result.error());
}

TEST_F(ContentBookmarkParserTest, ParseInvalidBaseFile) {
  base::File file;
  ASSERT_FALSE(file.IsValid());

  base::test::TestFuture<BookmarkParser::BookmarkParsingResult> future;
  parser_->Parse(std::move(file), future.GetCallback());
  const auto& result = future.Get();
  EXPECT_FALSE(result.has_value());
  EXPECT_EQ(BookmarkParser::BookmarkParsingError::kFailedToReadFile,
            result.error());
}

TEST_F(ContentBookmarkParserTest, ParseTooBigFile) {
  // One byte over the 25 MiB cap in content_bookmark_parser.cc. SetLength()
  // extends the file without writing data, so this stays fast.
  constexpr int64_t kOversizeBytes = 25 * 1024 * 1024 + 1;
  base::FilePath file_path = temp_dir_.GetPath().AppendASCII("bookmarks.html");
  {
    base::File file(file_path,
                    base::File::FLAG_CREATE | base::File::FLAG_WRITE);
    ASSERT_TRUE(file.IsValid());
    ASSERT_TRUE(file.SetLength(kOversizeBytes));
  }

  base::test::TestFuture<BookmarkParser::BookmarkParsingResult> path_future;
  parser_->Parse(file_path, path_future.GetCallback());
  ASSERT_FALSE(path_future.Get().has_value());
  EXPECT_EQ(BookmarkParser::BookmarkParsingError::kTooBig,
            path_future.Get().error());

  base::File file(file_path, base::File::FLAG_OPEN | base::File::FLAG_READ);
  ASSERT_TRUE(file.IsValid());
  base::test::TestFuture<BookmarkParser::BookmarkParsingResult> file_future;
  parser_->Parse(std::move(file), file_future.GetCallback());
  ASSERT_FALSE(file_future.Get().has_value());
  EXPECT_EQ(BookmarkParser::BookmarkParsingError::kTooBig,
            file_future.Get().error());
}

TEST_F(ContentBookmarkParserTest, ParseFileAtExactCap) {
  base::FilePath file_path = temp_dir_.GetPath().AppendASCII("bookmarks.html");
  std::string file_content = "<html><body>...</body></html>";
  ASSERT_TRUE(base::WriteFile(file_path, file_content));
  parser_->SetMaxFileSizeForTesting(static_cast<int64_t>(file_content.size()));

  base::test::TestFuture<BookmarkParser::BookmarkParsingResult> path_future;
  parser_->Parse(file_path, path_future.GetCallback());
  EXPECT_TRUE(path_future.Get().has_value());

  base::File file(file_path, base::File::FLAG_OPEN | base::File::FLAG_READ);
  ASSERT_TRUE(file.IsValid());
  base::test::TestFuture<BookmarkParser::BookmarkParsingResult> file_future;
  parser_->Parse(std::move(file), file_future.GetCallback());
  EXPECT_TRUE(file_future.Get().has_value());
}

#if BUILDFLAG(IS_POSIX)
TEST_F(ContentBookmarkParserTest, ParsePipeAtExactCap) {
  std::string file_content = "<html><body>...</body></html>";
  base::ScopedFD read_fd, write_fd;
  ASSERT_TRUE(base::CreatePipe(&read_fd, &write_fd));
  ASSERT_TRUE(base::WriteFileDescriptor(write_fd.get(), file_content));
  // Close the write end so the read sees EOF right after the last byte.
  write_fd.reset();
  parser_->SetMaxFileSizeForTesting(static_cast<int64_t>(file_content.size()));

  base::test::TestFuture<BookmarkParser::BookmarkParsingResult> future;
  parser_->Parse(base::File(std::move(read_fd)), future.GetCallback());
  EXPECT_TRUE(future.Get().has_value());
}

TEST_F(ContentBookmarkParserTest, ParseTooBigPipe) {
  // A pipe has no length, so only the bounded read can detect the overflow.
  // `write_fd` stays open: the read stops once it has one byte more than the
  // cap, before it would wait for EOF.
  std::string file_content = "<html><body>...</body></html>";
  base::ScopedFD read_fd, write_fd;
  ASSERT_TRUE(base::CreatePipe(&read_fd, &write_fd));
  ASSERT_TRUE(base::WriteFileDescriptor(write_fd.get(), file_content));
  parser_->SetMaxFileSizeForTesting(static_cast<int64_t>(file_content.size()) -
                                    1);

  base::test::TestFuture<BookmarkParser::BookmarkParsingResult> future;
  parser_->Parse(base::File(std::move(read_fd)), future.GetCallback());
  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(BookmarkParser::BookmarkParsingError::kTooBig,
            future.Get().error());

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID)
  // `Parse()` must close the read end, which reports an error on the writer.
  pollfd write_poll = {.fd = write_fd.get(), .events = POLLOUT};
  ASSERT_EQ(1, HANDLE_EINTR(poll(&write_poll, 1, /*timeout=*/0)));
  EXPECT_TRUE(write_poll.revents & (POLLERR | POLLHUP));
#endif
}
#endif  // BUILDFLAG(IS_POSIX)

// Tests the implementation of `mojom::BookmarkHtmlParser::Parse()` which runs
// in the utility process, which the tests above replace with a fake.
TEST_F(ContentBookmarkParserTest, ParseInUtilityProcess) {
  mojo::Remote<mojom::BookmarkHtmlParser> remote;
  ContentBookmarkParserInUtilityProcess parser_in_utility(
      remote.BindNewPipeAndPassReceiver());

  {
    base::test::TestFuture<BookmarkParser::ParsedBookmarks> future;
    remote->Parse(kSafariBookmarksWithReadingList,
                  /*separate_safari_reading_list=*/false, future.GetCallback());
    const BookmarkParser::ParsedBookmarks& result = future.Get();
    ASSERT_EQ(1u, result.bookmarks.size());
    EXPECT_EQ(u"Article", result.bookmarks[0].title);
    EXPECT_TRUE(result.reading_list.empty());
  }

  {
    base::test::TestFuture<BookmarkParser::ParsedBookmarks> future;
    remote->Parse(kSafariBookmarksWithReadingList,
                  /*separate_safari_reading_list=*/true, future.GetCallback());
    const BookmarkParser::ParsedBookmarks& result = future.Get();
    EXPECT_TRUE(result.bookmarks.empty());
    ASSERT_EQ(1u, result.reading_list.size());
    EXPECT_EQ(u"Article", result.reading_list[0].title);
  }
}

TEST_F(ContentBookmarkParserTest, ReencodeFaviconsInUtilityProcess) {
  mojo::Remote<mojom::BookmarkHtmlParser> remote;
  ContentBookmarkParserInUtilityProcess parser_in_utility(
      remote.BindNewPipeAndPassReceiver());

  // 32x32 PNG that should be resized down to `gfx::kFaviconSize` (16x16).
  SkBitmap oversized_bitmap;
  oversized_bitmap.allocN32Pixels(32, 32);
  oversized_bitmap.eraseColor(SK_ColorGREEN);
  std::optional<std::vector<uint8_t>> oversized_png =
      gfx::PNGCodec::EncodeBGRASkBitmap(oversized_bitmap,
                                        /*discard_transparency=*/false);
  ASSERT_TRUE(oversized_png.has_value());

  // Minimal 1x1 24-bit BMP image to exercise non-PNG Blink decoding.
  constexpr auto kBmpImage = std::to_array<uint8_t>({
      0x42, 0x4D,              // Signature 'BM'
      0x1E, 0x00, 0x00, 0x00,  // File size (30 bytes)
      0x00, 0x00, 0x00, 0x00,  // Reserved
      0x1A, 0x00, 0x00, 0x00,  // Pixel data offset (26)
      0x0C, 0x00, 0x00, 0x00,  // BITMAPCOREHEADER size (12)
      0x01, 0x00, 0x01, 0x00,  // Width 1, Height 1
      0x01, 0x00,              // Planes (1)
      0x18, 0x00,              // Bits per pixel (24)
      0x00, 0xFF, 0x00, 0x00,  // Pixel + row padding
  });

  base::flat_map<uint32_t, std::vector<uint8_t>> raw_favicons;
  raw_favicons[0] = std::move(*oversized_png);
  raw_favicons[1] = {0xDE, 0xAD, 0xBE, 0xEF};
  raw_favicons[2] = {};
  raw_favicons[7] = std::vector<uint8_t>(kBmpImage.begin(), kBmpImage.end());

  base::test::TestFuture<const base::flat_map<uint32_t, std::vector<uint8_t>>&>
      future;
  remote->ReencodeFavicons(raw_favicons, future.GetCallback());

  const base::flat_map<uint32_t, std::vector<uint8_t>>& png_favicons =
      future.Get();
  ASSERT_EQ(2u, png_favicons.size());
  ASSERT_TRUE(png_favicons.contains(0));
  EXPECT_FALSE(png_favicons.contains(1));
  EXPECT_FALSE(png_favicons.contains(2));
  ASSERT_TRUE(png_favicons.contains(7));

  SkBitmap decoded_resized = gfx::PNGCodec::Decode(png_favicons.at(0));
  ASSERT_FALSE(decoded_resized.isNull());
  EXPECT_EQ(gfx::kFaviconSize, decoded_resized.width());
  EXPECT_EQ(gfx::kFaviconSize, decoded_resized.height());

  SkBitmap decoded_bmp = gfx::PNGCodec::Decode(png_favicons.at(7));
  ASSERT_FALSE(decoded_bmp.isNull());
  EXPECT_EQ(1, decoded_bmp.width());
  EXPECT_EQ(1, decoded_bmp.height());
}

TEST_F(ContentBookmarkParserTest, ParseFailsWhenParserDisconnects) {
  base::FilePath file_path = temp_dir_.GetPath().AppendASCII("bookmarks.html");
  std::string file_content = "<html><body>...</body></html>";
  ASSERT_TRUE(base::WriteFile(file_path, file_content));

  // Close the service end of the pipe so the request is never answered.
  receiver_.reset();

  base::test::TestFuture<BookmarkParser::BookmarkParsingResult> future;
  parser_->Parse(file_path, future.GetCallback());
  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(BookmarkParser::BookmarkParsingError::kParsingFailed,
            future.Get().error());
}

TEST_F(ContentBookmarkParserTest, ParseFailsWhenParserDestroyedMidRequest) {
  base::FilePath file_path = temp_dir_.GetPath().AppendASCII("bookmarks.html");
  std::string file_content = "<html><body>...</body></html>";
  ASSERT_TRUE(base::WriteFile(file_path, file_content));

  base::test::TestFuture<BookmarkParser::BookmarkParsingResult> future;
  parser_->Parse(file_path, future.GetCallback());
  // The request is sent but unanswered: the fake cannot reply until its
  // receiver gets a chance to run.
  EXPECT_FALSE(future.IsReady());

  parser_.reset();

  // Checked without running a loop, so this verifies the callback ran
  // synchronously from the destructor.
  ASSERT_TRUE(future.IsReady());
  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(BookmarkParser::BookmarkParsingError::kParsingFailed,
            future.Get().error());
}

}  // namespace user_data_importer
