// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/search_engines/template_url_fetcher.h"

#include <stddef.h>

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/search_engines/template_url_service_test_util.h"
#include "chrome/test/base/testing_profile.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/url_loader_interceptor.h"
#include "net/cookies/site_for_cookies.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {

constexpr int32_t kRequestID = 10;

bool GetTestFilePath(const std::string& file_name, base::FilePath* path) {
  if (!base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, path)) {
    return false;
  }
  *path = path->AppendASCII("components")
              .AppendASCII("test")
              .AppendASCII("data")
              .AppendASCII("search_engines")
              .AppendASCII(file_name);
  return true;
}

class TestTemplateUrlFetcher : public TemplateURLFetcher {
 public:
  TestTemplateUrlFetcher(
      TemplateURLService* template_url_service,
      const base::RepeatingClosure& request_completed_callback)
      : TemplateURLFetcher(template_url_service),
        callback_(request_completed_callback) {}

  TestTemplateUrlFetcher(const TestTemplateUrlFetcher&) = delete;
  TestTemplateUrlFetcher& operator=(const TestTemplateUrlFetcher&) = delete;

  ~TestTemplateUrlFetcher() override = default;

 protected:
  void RequestCompleted(RequestDelegate* request) override {
    callback_.Run();
    TemplateURLFetcher::RequestCompleted(request);
  }

 private:
  // Callback to be run when a request completes.
  base::RepeatingClosure callback_;
};

// Basic set-up for TemplateURLFetcher tests.
class TemplateURLFetcherTest : public testing::Test {
 public:
  TemplateURLFetcherTest();

  TemplateURLFetcherTest(const TemplateURLFetcherTest&) = delete;
  TemplateURLFetcherTest& operator=(const TemplateURLFetcherTest&) = delete;

  void SetUp() override {
    template_url_fetcher_ = std::make_unique<TestTemplateUrlFetcher>(
        test_util_.model(),
        base::BindRepeating(&TemplateURLFetcherTest::RequestCompletedCallback,
                            base::Unretained(this)));
  }

  // Called when a request completes.
  void RequestCompletedCallback();

  // Schedules the download of the url.
  void StartDownload(const std::u16string& keyword,
                     const std::string& osdd_file_name,
                     bool check_that_file_exists,
                     const GURL& favicon_url = GURL());
  void StartDownload(const std::u16string& keyword,
                     const std::string& osdd_file_name,
                     const url::Origin& initiator,
                     bool check_that_file_exists,
                     const GURL& favicon_url = GURL());

  // Handles an incoming request.
  bool HandleRequest(content::URLLoaderInterceptor::RequestParams* params) {
    base::FilePath path;
    CHECK(GetTestFilePath(params->url_request.url.ExtractFileName(), &path));
    content::URLLoaderInterceptor::WriteResponse(path, params->client.get());
    EXPECT_EQ(params->request_id, kRequestID);
    last_resource_request_ = params->url_request;
    return true;
  }

  // Waits for any downloads to finish.
  void WaitForDownloadToFinish();

  TemplateURLServiceTestUtil* test_util() { return &test_util_; }
  TemplateURLFetcher* template_url_fetcher() {
    return template_url_fetcher_.get();
  }
  int requests_completed() const { return requests_completed_; }
  const std::optional<network::ResourceRequest>& last_resource_request() const {
    return last_resource_request_;
  }

 private:
  content::BrowserTaskEnvironment
      task_environment_;  // To set up BrowserThreads.
  TemplateURLServiceTestUtil test_util_;
  std::unique_ptr<TemplateURLFetcher> template_url_fetcher_;
  content::URLLoaderInterceptor url_loader_interceptor_;

  // How many TemplateURKFetcher::RequestDelegate requests have completed.
  int requests_completed_;

  // The most recent request seen by `url_loader_interceptor_`.
  std::optional<network::ResourceRequest> last_resource_request_;

  // Is the code in WaitForDownloadToFinish in a message loop waiting for a
  // callback to finish?
  bool waiting_for_download_;
  base::RunLoop loop_;
};

TemplateURLFetcherTest::TemplateURLFetcherTest()
    : task_environment_(content::BrowserTaskEnvironment::IO_MAINLOOP),
      url_loader_interceptor_(
          base::BindRepeating(&TemplateURLFetcherTest::HandleRequest,
                              base::Unretained(this))),
      requests_completed_(0),
      waiting_for_download_(false) {}

void TemplateURLFetcherTest::RequestCompletedCallback() {
  requests_completed_++;
  if (waiting_for_download_)
    loop_.QuitWhenIdle();
}

void TemplateURLFetcherTest::StartDownload(const std::u16string& keyword,
                                           const std::string& osdd_file_name,
                                           bool check_that_file_exists,
                                           const GURL& favicon_url) {
  StartDownload(keyword, osdd_file_name, url::Origin::Create(GURL()),
                check_that_file_exists, favicon_url);
}

void TemplateURLFetcherTest::StartDownload(const std::u16string& keyword,
                                           const std::string& osdd_file_name,
                                           const url::Origin& initiator,
                                           bool check_that_file_exists,
                                           const GURL& favicon_url) {
  if (check_that_file_exists) {
    base::FilePath osdd_full_path;
    ASSERT_TRUE(GetTestFilePath(osdd_file_name, &osdd_full_path));
    ASSERT_TRUE(base::PathExists(osdd_full_path));
    ASSERT_FALSE(base::DirectoryExists(osdd_full_path));
  }

  // Start the fetch.
  GURL osdd_url("http://some.url/" + osdd_file_name);

  TestingProfile* profile = test_util_.profile();
  template_url_fetcher_->ScheduleDownload(
      keyword, osdd_url, favicon_url, initiator,
      profile->GetDefaultStoragePartition()
          ->GetURLLoaderFactoryForBrowserProcess()
          .get(),
      0 /* render_frame_id */, kRequestID);
}

void TemplateURLFetcherTest::WaitForDownloadToFinish() {
  ASSERT_FALSE(waiting_for_download_);
  waiting_for_download_ = true;
  loop_.Run();
  waiting_for_download_ = false;
}

TEST_F(TemplateURLFetcherTest, BasicAutodetectedTest) {
  std::u16string keyword(u"test");

  test_util()->ChangeModelToLoadState();
  ASSERT_FALSE(test_util()->model()->GetTemplateURLForKeyword(keyword));

  std::string osdd_file_name("simple_open_search.xml");
  StartDownload(keyword, osdd_file_name, true);
  EXPECT_EQ(0, requests_completed());

  WaitForDownloadToFinish();
  EXPECT_EQ(1, requests_completed());

  const TemplateURL* t_url = test_util()->model()->GetTemplateURLForKeyword(
      keyword);
  ASSERT_TRUE(t_url);
  EXPECT_EQ(
      u"http://example.com/%s/other_stuff",
      t_url->url_ref().DisplayURL(test_util()->model()->search_terms_data()));
  EXPECT_EQ(u"Simple Search", t_url->short_name());
  EXPECT_TRUE(t_url->safe_for_autoreplace());
}

// Verifies that OSDD fetches restrict credentials to same-origin requests.
TEST_F(TemplateURLFetcherTest, FetchesWithSameOriginCredentials) {
  std::u16string keyword(u"test");

  test_util()->ChangeModelToLoadState();
  ASSERT_FALSE(test_util()->model()->GetTemplateURLForKeyword(keyword));

  const url::Origin initiator =
      url::Origin::Create(GURL("https://initiator.example"));
  std::string osdd_file_name("simple_open_search.xml");
  StartDownload(keyword, osdd_file_name, initiator, true);
  WaitForDownloadToFinish();
  EXPECT_EQ(1, requests_completed());

  ASSERT_TRUE(last_resource_request().has_value());
  EXPECT_EQ(network::mojom::CredentialsMode::kSameOrigin,
            last_resource_request()->credentials_mode);
  EXPECT_EQ(initiator, last_resource_request()->request_initiator);
  EXPECT_TRUE(last_resource_request()->site_for_cookies.IsEquivalent(
      net::SiteForCookies::FromOrigin(initiator)));
}

// This test is similar to the BasicAutodetectedTest except the xml file
// provided doesn't include a short name for the search engine.  We should
// fall back to the hostname.
TEST_F(TemplateURLFetcherTest, InvalidShortName) {
  std::u16string keyword(u"test");

  test_util()->ChangeModelToLoadState();
  ASSERT_FALSE(test_util()->model()->GetTemplateURLForKeyword(keyword));

  std::string osdd_file_name("simple_open_search_no_name.xml");
  StartDownload(keyword, osdd_file_name, true);
  WaitForDownloadToFinish();

  const TemplateURL* t_url =
      test_util()->model()->GetTemplateURLForKeyword(keyword);
  ASSERT_TRUE(t_url);
  EXPECT_EQ(u"example.com", t_url->short_name());
}

TEST_F(TemplateURLFetcherTest, DuplicatesThrownAway) {
  std::u16string keyword(u"test");

  test_util()->ChangeModelToLoadState();
  ASSERT_FALSE(test_util()->model()->GetTemplateURLForKeyword(keyword));

  std::string osdd_file_name("simple_open_search.xml");
  StartDownload(keyword, osdd_file_name, true);
  EXPECT_EQ(0, requests_completed());

  struct TestCases {
    std::string description;
    std::string osdd_file_name;
    std::u16string keyword;
  };
  auto test_cases = std::to_array<TestCases>({
      {"Duplicate osdd url with autodetected provider.", osdd_file_name,
       keyword + u"1"},
      {"Duplicate keyword with autodetected provider.", osdd_file_name + "1",
       keyword},
  });

  for (size_t i = 0; i < std::size(test_cases); ++i) {
    StartDownload(test_cases[i].keyword, test_cases[i].osdd_file_name, false);
    EXPECT_EQ(1, template_url_fetcher()->requests_count())
        << test_cases[i].description;
  }

  WaitForDownloadToFinish();
  EXPECT_EQ(1, requests_completed());
}

TEST_F(TemplateURLFetcherTest, AutodetectedBeforeLoadTest) {
  std::u16string keyword(u"test");
  EXPECT_FALSE(test_util()->model()->GetTemplateURLForKeyword(keyword));

  // This should bail because the model isn't loaded yet.
  std::string osdd_file_name("simple_open_search.xml");
  StartDownload(keyword, osdd_file_name, true);
  EXPECT_EQ(0, template_url_fetcher()->requests_count());
  EXPECT_EQ(0, requests_completed());
}

TEST_F(TemplateURLFetcherTest, DuplicateKeywordsTest) {
  std::u16string keyword(u"test");
  TemplateURLData data;
  data.SetShortName(keyword);
  data.SetKeyword(keyword);
  data.SetURL("http://example.com/");
  test_util()->model()->Add(std::make_unique<TemplateURL>(data));
  test_util()->ChangeModelToLoadState();

  EXPECT_TRUE(test_util()->model()->GetTemplateURLForKeyword(keyword));

  // This should bail because the keyword already exists.
  std::string osdd_file_name("simple_open_search.xml");
  StartDownload(keyword, osdd_file_name, true);
  EXPECT_EQ(0, template_url_fetcher()->requests_count());
  EXPECT_EQ(0, requests_completed());
}

TEST_F(TemplateURLFetcherTest, DuplicateDownloadTest) {
  test_util()->ChangeModelToLoadState();

  std::u16string keyword(u"test");
  std::string osdd_file_name("simple_open_search.xml");
  StartDownload(keyword, osdd_file_name, true);
  EXPECT_EQ(1, template_url_fetcher()->requests_count());
  EXPECT_EQ(0, requests_completed());

  // This should bail because the keyword already has a pending download.
  StartDownload(keyword, osdd_file_name, true);
  EXPECT_EQ(1, template_url_fetcher()->requests_count());
  EXPECT_EQ(0, requests_completed());

  WaitForDownloadToFinish();
  EXPECT_EQ(1, requests_completed());
}

TEST_F(TemplateURLFetcherTest, UnicodeTest) {
  std::u16string keyword(u"test");

  test_util()->ChangeModelToLoadState();
  ASSERT_FALSE(test_util()->model()->GetTemplateURLForKeyword(keyword));

  std::string osdd_file_name("unicode_open_search.xml");
  StartDownload(keyword, osdd_file_name, true);
  WaitForDownloadToFinish();
  const TemplateURL* t_url =
      test_util()->model()->GetTemplateURLForKeyword(keyword);
  EXPECT_EQ(u"тест", t_url->short_name());
}

TEST_F(TemplateURLFetcherTest, FaviconUrlHttpAllowed) {
  test_util()->ChangeModelToLoadState();

  const std::u16string http_keyword(u"test_http");
  const GURL http_favicon("http://example.com/favicon.ico");
  StartDownload(http_keyword, "simple_open_search.xml", true, http_favicon);
  WaitForDownloadToFinish();
  const TemplateURL* http_turl =
      test_util()->model()->GetTemplateURLForKeyword(http_keyword);
  ASSERT_TRUE(http_turl);
  EXPECT_EQ(http_favicon, http_turl->favicon_url());
}

TEST_F(TemplateURLFetcherTest, FaviconUrlHttpsAllowed) {
  test_util()->ChangeModelToLoadState();

  const std::u16string https_keyword(u"test_https");
  const GURL https_favicon("https://example.com/favicon.ico");
  StartDownload(https_keyword, "simple_open_search.xml", true, https_favicon);
  WaitForDownloadToFinish();
  const TemplateURL* https_turl =
      test_util()->model()->GetTemplateURLForKeyword(https_keyword);
  ASSERT_TRUE(https_turl);
  EXPECT_EQ(https_favicon, https_turl->favicon_url());
}

TEST_F(TemplateURLFetcherTest, FaviconUrlNonHttpIgnored) {
  test_util()->ChangeModelToLoadState();

  const std::u16string data_keyword(u"test_data");
  const GURL data_favicon("data:image/png;base64,iVBORw0KGgo=");
  StartDownload(data_keyword, "simple_open_search.xml", true, data_favicon);
  WaitForDownloadToFinish();
  const TemplateURL* data_turl =
      test_util()->model()->GetTemplateURLForKeyword(data_keyword);
  ASSERT_TRUE(data_turl);
  EXPECT_TRUE(data_turl->favicon_url().is_empty());
}

}  // namespace
