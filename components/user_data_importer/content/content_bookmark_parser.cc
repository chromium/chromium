// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/user_data_importer/content/content_bookmark_parser.h"

#include <cstddef>
#include <cstdint>
#include <optional>

#include "base/files/file.h"
#include "base/files/file_util.h"
#include "base/files/scoped_file.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/numerics/safe_conversions.h"
#include "base/task/bind_post_task.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/types/expected.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/service_process_host.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"

namespace user_data_importer {

namespace {

// Matches the Safari import bookmarks cap (`MAX_BOOKMARKS_FILE_SIZE_BYTES` in
// components/user_data_importer/utility/parsing_ffi/zip_archive.rs). The file
// is read in the browser process and sent to the parser in one Mojo message.
constexpr int64_t kMaxFileSizeBytes = 25 * 1024 * 1024;

}  // namespace

// Declared in bookmark_parser.h. Like the parser which this creates on iOS,
// the parser returns the entries of Safari's Reading List separately.
std::unique_ptr<BookmarkParser> MakeBookmarkParser() {
  return std::make_unique<ContentBookmarkParser>(
      ContentBookmarkParser::SafariReadingList::kSeparate);
}

ContentBookmarkParser::ContentBookmarkParser(
    SafariReadingList safari_reading_list)
    : safari_reading_list_(safari_reading_list),
      max_file_size_bytes_(kMaxFileSizeBytes) {
  // This class is created on the UI thread, but is used forever after from the
  // background thread.
  DETACH_FROM_SEQUENCE(sequence_checker_);
}

ContentBookmarkParser::~ContentBookmarkParser() = default;

void ContentBookmarkParser::SetServiceForTesting(
    mojo::PendingRemote<user_data_importer::mojom::BookmarkHtmlParser> parser) {
  CHECK(!html_parser_remote_);
  html_parser_for_testing_ = std::move(parser);
}

void ContentBookmarkParser::SetMaxFileSizeForTesting(
    int64_t max_file_size_bytes) {
  CHECK_GE(max_file_size_bytes, 0);
  max_file_size_bytes_ = max_file_size_bytes;
}

void ContentBookmarkParser::Parse(
    const base::FilePath& file_path,
    BookmarkParser::BookmarkParsingCallback callback) {
  CHECK(!content::BrowserThread::CurrentlyOn(content::BrowserThread::UI));
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (std::optional<int64_t> file_size = base::GetFileSize(file_path);
      file_size.has_value() && *file_size > max_file_size_bytes_) {
    std::move(callback).Run(
        base::unexpected(BookmarkParser::BookmarkParsingError::kTooBig));
    return;
  }

  std::string raw_html;
  bool read_succeeded = base::ReadFileToStringWithMaxSize(
      file_path, &raw_html, base::checked_cast<size_t>(max_file_size_bytes_));

  ParseImpl(read_succeeded, std::move(raw_html), std::move(callback));
}

void ContentBookmarkParser::Parse(base::File file,
                                  BookmarkParsingCallback callback) {
  CHECK(!content::BrowserThread::CurrentlyOn(content::BrowserThread::UI));
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (!file.IsValid()) {
    std::move(callback).Run(base::unexpected(
        BookmarkParser::BookmarkParsingError::kFailedToReadFile));
    return;
  }

  if (int64_t length = file.GetLength(); length > max_file_size_bytes_) {
    std::move(callback).Run(
        base::unexpected(BookmarkParser::BookmarkParsingError::kTooBig));
    return;
  }

  std::string raw_html;
  // Read through a duplicate descriptor so `file.Close()` still runs: on
  // Android it also closes the content:// ParcelFileDescriptor, which
  // FileToFILE(std::move(file)) would leave open.
  base::ScopedFILE stream(base::FileToFILE(file.Duplicate(), "rb"));
  const bool read_succeeded = base::ReadStreamToStringWithMaxSize(
      stream.get(), base::checked_cast<size_t>(max_file_size_bytes_),
      &raw_html);
  stream.reset();
  file.Close();

  ParseImpl(read_succeeded, std::move(raw_html), std::move(callback));
}

void ContentBookmarkParser::ParseImpl(
    bool read_succeeded,
    std::string raw_html,
    BookmarkParser::BookmarkParsingCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // An oversize read fails with `raw_html` truncated to the limit.
  if (!read_succeeded &&
      base::checked_cast<int64_t>(raw_html.size()) >= max_file_size_bytes_) {
    std::move(callback).Run(
        base::unexpected(BookmarkParser::BookmarkParsingError::kTooBig));
    return;
  }

  // Other failed reads may still have read some data; try to parse it. Only an
  // empty read is reported as a read failure.
  if (raw_html.empty()) {
    std::move(callback).Run(base::unexpected(
        BookmarkParser::BookmarkParsingError::kFailedToReadFile));
    return;
  }

  if (!html_parser_remote_) {
    if (html_parser_for_testing_) {
      html_parser_remote_.Bind(std::move(html_parser_for_testing_));
    } else {
      html_parser_remote_ = content::ServiceProcessHost::Launch<
          user_data_importer::mojom::BookmarkHtmlParser>(
          content::ServiceProcessHost::Options()
              .WithDisplayName(IDS_CONTENT_BOOKMARK_PARSER_SERVICE_DISPLAY_NAME)
              .Pass());
    }
    html_parser_remote_.reset_on_disconnect();
  }

  // The remote destroys the reply without running it when it disconnects or is
  // destroyed. `callback` then runs with kParsingFailed, synchronously on this
  // sequence.
  callback = mojo::WrapCallbackWithDefaultInvokeIfNotRun(
      std::move(callback),
      base::unexpected(BookmarkParser::BookmarkParsingError::kParsingFailed));

  html_parser_remote_->Parse(
      std::move(raw_html),
      /*separate_safari_reading_list=*/safari_reading_list_ ==
          SafariReadingList::kSeparate,
      base::BindOnce(&ContentBookmarkParser::OnParseFinished,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void ContentBookmarkParser::OnParseFinished(
    user_data_importer::BookmarkParser::BookmarkParsingCallback callback,
    user_data_importer::BookmarkParser::ParsedBookmarks parsed_bookmarks) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  std::move(callback).Run(std::move(parsed_bookmarks));
}

}  // namespace user_data_importer
