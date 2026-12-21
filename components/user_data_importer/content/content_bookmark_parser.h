// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_USER_DATA_IMPORTER_CONTENT_CONTENT_BOOKMARK_PARSER_H_
#define COMPONENTS_USER_DATA_IMPORTER_CONTENT_CONTENT_BOOKMARK_PARSER_H_

#include <cstdint>

#include "base/sequence_checker.h"
#include "components/user_data_importer/common/importer_data_types.h"
#include "components/user_data_importer/mojom/bookmark_html_parser.mojom.h"
#include "components/user_data_importer/utility/bookmark_parser.h"
#include "mojo/public/cpp/bindings/remote.h"

namespace base {
class File;
class FilePath;
}  // namespace base

namespace user_data_importer {
namespace mojom {
class BookmarkHtmlParser;
}

// Content implementation of the BookmarkParser interface. This class reads the
// bookmarks HTML file contents and then launches, on the utility process, the
// actual parsing of the file contents, which are from an untrusted data source.
//
// Can be created on any sequence (e.g. on a UI thread), but there after, must
// be used and destroyed on the same background sequence.
class ContentBookmarkParser : public BookmarkParser {
 public:
  // How the folder which holds Safari's Reading List, in bookmarks exported by
  // Safari, is parsed.
  enum class SafariReadingList {
    // Like any other folder: its entries are bookmarks.
    kAsBookmarks,
    // Its entries are returned in `ParsedBookmarks::reading_list` rather than
    // as bookmarks, and the folder itself is not returned.
    kSeparate,
  };

  explicit ContentBookmarkParser(
      SafariReadingList safari_reading_list = SafariReadingList::kAsBookmarks);
  ~ContentBookmarkParser() override;

  // BookmarkParser:
  // Reads the file contents and then launches the actual parsing on the utility
  // process. Preferably, this method should be called on the background thread.
  // Once the parse request is sent, `callback` runs with kParsingFailed if the
  // parser service disconnects before replying, or synchronously from the
  // destructor if `this` is destroyed before the reply arrives.
  void Parse(const base::FilePath& file,
             BookmarkParsingCallback callback) override;

  // Same as the Parse() above, including the `callback` contract, but reads
  // from a base::File.
  void Parse(base::File file, BookmarkParsingCallback callback);

  void SetServiceForTesting(
      mojo::PendingRemote<user_data_importer::mojom::BookmarkHtmlParser>
          parser);

  // Lowers the size cap so tests can cover inputs without a known length, such
  // as pipes, without writing 25 MiB through them.
  void SetMaxFileSizeForTesting(int64_t max_file_size_bytes);

 private:
  // `read_succeeded` is the result of reading the file into `raw_html`.
  void ParseImpl(bool read_succeeded,
                 std::string raw_html,
                 BookmarkParser::BookmarkParsingCallback callback);

  void OnParseFinished(
      BookmarkParser::BookmarkParsingCallback callback,
      user_data_importer::BookmarkParser::ParsedBookmarks parsed_bookmarks);

  const SafariReadingList safari_reading_list_;

  // The utility process host used to run the parser.
  mojo::Remote<mojom::BookmarkHtmlParser> html_parser_remote_;

  // HTML parser to use for testing. If set, `html_parser_remote_` will be bound
  // to this instead of being launched in a utility process.
  mojo::PendingRemote<mojom::BookmarkHtmlParser> html_parser_for_testing_;

  // Files larger than this are rejected with kTooBig.
  int64_t max_file_size_bytes_;

  SEQUENCE_CHECKER(sequence_checker_);

  base::WeakPtrFactory<ContentBookmarkParser> weak_ptr_factory_{this};
};

}  // namespace user_data_importer

#endif  // COMPONENTS_USER_DATA_IMPORTER_CONTENT_CONTENT_BOOKMARK_PARSER_H_
