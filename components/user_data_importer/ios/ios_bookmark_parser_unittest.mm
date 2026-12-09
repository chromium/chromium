// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/user_data_importer/ios/ios_bookmark_parser.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/synchronization/lock.h"
#include "base/test/test_future.h"
#include "base/thread_annotations.h"
#include "components/user_data_importer/common/imported_bookmark_entry.h"
#include "components/user_data_importer/utility/bookmark_parser.h"
#include "ios/web/public/test/web_task_environment.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/platform_test.h"
#include "url/gurl.h"

namespace user_data_importer {

class IOSBookmarkParserTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    server_.RegisterRequestHandler(base::BindRepeating(
        &IOSBookmarkParserTest::HandleRequest, base::Unretained(this)));
    ASSERT_TRUE(server_.Start());
  }

  void TearDown() override {
    ASSERT_TRUE(server_.ShutdownAndWaitUntilComplete());
    PlatformTest::TearDown();
  }

  // Writes `html` to a temporary file and parses it with `IOSBookmarkParser`.
  BookmarkParser::BookmarkParsingResult ParseHtml(std::string_view html) {
    base::FilePath file_path = temp_dir_.GetPath().Append("Bookmarks.html");
    EXPECT_TRUE(base::WriteFile(file_path, html));
    return ParseFile(file_path);
  }

  // Parses `file_path` with `IOSBookmarkParser`.
  BookmarkParser::BookmarkParsingResult ParseFile(
      const base::FilePath& file_path) {
    IOSBookmarkParser parser;
    base::test::TestFuture<BookmarkParser::BookmarkParsingResult> future;
    parser.Parse(file_path, future.GetCallback());
    return future.Take();
  }

  // Simulates a WebContent process termination on `parser`'s underlying
  // `WKWebView`.
  void SimulateWebContentProcessTermination(IOSBookmarkParser& parser) {
    parser.SimulateWebContentProcessTerminationForTesting();
  }

  const base::FilePath& temp_dir_path() const { return temp_dir_.GetPath(); }

  // Returns all relative URLs requested from the test HTTP server.
  std::vector<std::string> requested_paths() {
    base::AutoLock lock(requests_lock_);
    return requested_paths_;
  }

  const net::EmbeddedTestServer& server() const { return server_; }

 private:
  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) {
    {
      base::AutoLock lock(requests_lock_);
      requested_paths_.push_back(request.relative_url);
    }
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_code(net::HTTP_OK);
    response->set_content_type("text/plain");
    response->set_content("ok");
    return response;
  }

  web::WebTaskEnvironment task_environment_;
  base::ScopedTempDir temp_dir_;
  net::EmbeddedTestServer server_;
  base::Lock requests_lock_;
  std::vector<std::string> requested_paths_ GUARDED_BY(requests_lock_);
};

namespace {

using ::testing::IsEmpty;

// Tests that a valid Netscape bookmarks HTML file is parsed accurately.
TEST_F(IOSBookmarkParserTest, ParsesValidBookmarks) {
  BookmarkParser::BookmarkParsingResult result = ParseHtml(R"html(
<!DOCTYPE NETSCAPE-Bookmark-file-1>
<DL>
  <DT><A HREF="https://example.com/">Example</A>
</DL>
)html");

  ASSERT_TRUE(result.has_value());
  ASSERT_EQ(result->bookmarks.size(), 1u);
  EXPECT_EQ(result->bookmarks[0].url, GURL("https://example.com/"));
  EXPECT_EQ(result->bookmarks[0].title, u"Example");
  EXPECT_THAT(result->reading_list, IsEmpty());
}

// Tests that inline `<script>` inside an imported bookmarks HTML file cannot
// execute and rewrite the DOM before `bookmark_parser.js` extracts entries.
TEST_F(IOSBookmarkParserTest, BlocksInlineScriptFromRewritingDom) {
  BookmarkParser::BookmarkParsingResult result = ParseHtml(R"html(
<!DOCTYPE NETSCAPE-Bookmark-file-1>
<DL>
  <DT><A HREF="https://legit.example.com/">Legit</A>
</DL>
<script>
  const link = document.querySelector('a');
  link.setAttribute('HREF', 'https://attacker.example.com/');
  link.textContent = 'Rewritten';
</script>
)html");

  ASSERT_TRUE(result.has_value());
  ASSERT_EQ(result->bookmarks.size(), 1u);
  EXPECT_EQ(result->bookmarks[0].url, GURL("https://legit.example.com/"));
  EXPECT_EQ(result->bookmarks[0].title, u"Legit");
}

// Tests that remote subresources in an imported bookmarks HTML file cannot
// phone home over the network (leaking the user's IP and import activity).
TEST_F(IOSBookmarkParserTest, BlocksRemoteNetworkRequests) {
  const std::string img_url = server().GetURL("/img-leak").spec();
  const std::string css_url = server().GetURL("/css-leak").spec();
  const std::string iframe_url = server().GetURL("/iframe-leak").spec();

  const std::string html = base::StrCat({
      "<!DOCTYPE NETSCAPE-Bookmark-file-1>\n"
      "<link rel=\"stylesheet\" href=\"",
      css_url,
      "\">\n"
      "<DL>\n"
      "  <DT><A HREF=\"https://example.com/\">Example</A>\n"
      "</DL>\n"
      "<img src=\"",
      img_url,
      "\">\n"
      "<iframe src=\"",
      iframe_url,
      "\"></iframe>\n",
  });

  BookmarkParser::BookmarkParsingResult result = ParseHtml(html);

  ASSERT_TRUE(result.has_value());
  ASSERT_EQ(result->bookmarks.size(), 1u);
  EXPECT_EQ(result->bookmarks[0].url, GURL("https://example.com/"));
  EXPECT_THAT(requested_paths(), IsEmpty());
}

// Tests that a local file load failure returns `kParsingFailed` instead of
// hitting `NOTREACHED()` in `WKNavigationDelegate`.
TEST_F(IOSBookmarkParserTest, ReturnsParsingFailedOnMissingFile) {
  BookmarkParser::BookmarkParsingResult result =
      ParseFile(temp_dir_path().Append("nonexistent.html"));
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(),
            BookmarkParser::BookmarkParsingError::kParsingFailed);
}

// Tests that a WebContent process termination during parsing returns
// `kParsingFailed` instead of hanging or hitting `NOTREACHED()`.
TEST_F(IOSBookmarkParserTest,
       ReturnsParsingFailedOnWebContentProcessTermination) {
  base::FilePath file_path = temp_dir_path().Append("Bookmarks.html");
  ASSERT_TRUE(base::WriteFile(file_path, R"html(
<!DOCTYPE NETSCAPE-Bookmark-file-1>
<DL>
  <DT><A HREF="https://example.com/">Example</A>
</DL>
)html"));

  IOSBookmarkParser parser;

  // Prime the parser so `WKContentRuleList` compilation has already completed
  // before starting the load that will be interrupted.
  {
    base::test::TestFuture<BookmarkParser::BookmarkParsingResult> warmup;
    parser.Parse(file_path, warmup.GetCallback());
    ASSERT_TRUE(warmup.Take().has_value());
  }

  base::test::TestFuture<BookmarkParser::BookmarkParsingResult> future;
  parser.Parse(file_path, future.GetCallback());
  SimulateWebContentProcessTermination(parser);

  BookmarkParser::BookmarkParsingResult result = future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(),
            BookmarkParser::BookmarkParsingError::kParsingFailed);
}

}  // namespace
}  // namespace user_data_importer
