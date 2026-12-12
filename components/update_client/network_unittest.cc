// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/network.h"

#include <stdint.h>

#include <string>
#include <utility>

#include "base/containers/flat_map.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/test/test_future.h"
#include "net/base/net_errors.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace update_client {
namespace {

class FakeNetworkFetcher : public NetworkFetcher {
 public:
  FakeNetworkFetcher() = default;
  FakeNetworkFetcher(const FakeNetworkFetcher&) = delete;
  FakeNetworkFetcher& operator=(const FakeNetworkFetcher&) = delete;
  ~FakeNetworkFetcher() override = default;

  // NetworkFetcher:
  void PostRequest(
      const GURL& /*url*/,
      const std::string& /*post_data*/,
      const std::string& /*content_type*/,
      const base::flat_map<std::string, std::string>&
      /*post_additional_headers*/,
      ResponseStartedCallback /*response_started_callback*/,
      ProgressCallback /*progress_callback*/,
      PostRequestCompleteCallback /*post_request_complete_callback*/) override {
    ADD_FAILURE();
  }

  base::OnceClosure DownloadToFile(
      const GURL& url,
      const base::FilePath& file_path,
      ResponseStartedCallback response_started_callback,
      ProgressCallback progress_callback,
      DownloadToFileCompleteCallback download_to_file_complete_callback)
      override {
    last_url_ = url;
    last_file_path_ = file_path;
    response_started_callback_ = std::move(response_started_callback);
    progress_callback_ = std::move(progress_callback);
    complete_callback_ = std::move(download_to_file_complete_callback);
    // Safe because tests keep `this` alive until the cancel closure finishes.
    return base::BindOnce(&FakeNetworkFetcher::Cancel, base::Unretained(this));
  }

  void SimulateResponseStarted(int response_code, int64_t content_length) {
    response_started_callback_.Run(response_code, content_length);
  }

  void SimulateProgress(int64_t current) { progress_callback_.Run(current); }

  void Complete(int net_error, int64_t content_size) {
    std::move(complete_callback_).Run(net_error, content_size);
  }

  const GURL& last_url() const { return last_url_; }
  const base::FilePath& last_file_path() const { return last_file_path_; }
  bool cancelled() const { return cancelled_; }

 private:
  void Cancel() {
    cancelled_ = true;
    if (complete_callback_) {
      std::move(complete_callback_).Run(net::ERR_ABORTED, 0);
    }
  }

  GURL last_url_;
  base::FilePath last_file_path_;
  ResponseStartedCallback response_started_callback_;
  ProgressCallback progress_callback_;
  DownloadToFileCompleteCallback complete_callback_;
  bool cancelled_ = false;
};

TEST(NetworkFetcherTest, DownloadToFileResumableDefaultDelegates) {
  FakeNetworkFetcher fetcher;
  const GURL url("http://localhost/payload.bin");
  const base::FilePath file_path(FILE_PATH_LITERAL("/tmp/payload.bin"));
  base::test::TestFuture<int, int64_t> response_started;
  base::test::TestFuture<int64_t> progress;
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;

  base::OnceClosure cancel = fetcher.DownloadToFileResumable(
      url, file_path, /*initial_offset=*/128,
      response_started.GetRepeatingCallback(), progress.GetRepeatingCallback(),
      done.GetCallback());

  EXPECT_EQ(url, fetcher.last_url());
  EXPECT_EQ(file_path, fetcher.last_file_path());
  ASSERT_TRUE(cancel);

  fetcher.SimulateResponseStarted(200, 512);
  ASSERT_TRUE(response_started.IsReady());
  EXPECT_EQ(200, response_started.Get<0>());
  EXPECT_EQ(512, response_started.Get<1>());

  fetcher.SimulateProgress(256);
  ASSERT_TRUE(progress.IsReady());
  EXPECT_EQ(256, progress.Get());

  fetcher.Complete(net::OK, 512);
  ASSERT_TRUE(done.IsReady());
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::OK, result.net_error);
  EXPECT_EQ(512, result.content_size);
  EXPECT_FALSE(result.invalidate_partial_file);
  EXPECT_FALSE(result.is_disk_full);
}

TEST(NetworkFetcherTest, DownloadToFileResumableDefaultForwardsCancel) {
  FakeNetworkFetcher fetcher;
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;

  base::OnceClosure cancel = fetcher.DownloadToFileResumable(
      GURL("http://localhost/payload.bin"),
      base::FilePath(FILE_PATH_LITERAL("/tmp/payload.bin")),
      /*initial_offset=*/64, base::DoNothing(), base::DoNothing(),
      done.GetCallback());

  std::move(cancel).Run();
  EXPECT_TRUE(fetcher.cancelled());
  ASSERT_TRUE(done.IsReady());
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_ABORTED, result.net_error);
  EXPECT_EQ(0, result.content_size);
  EXPECT_TRUE(result.invalidate_partial_file);
  EXPECT_FALSE(result.is_disk_full);
}

TEST(NetworkFetcherTest,
     DownloadToFileResumableDefaultInvalidatesAndClampsOnError) {
  FakeNetworkFetcher fetcher;
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;

  base::OnceClosure cancel = fetcher.DownloadToFileResumable(
      GURL("http://localhost/payload.bin"),
      base::FilePath(FILE_PATH_LITERAL("/tmp/payload.bin")),
      /*initial_offset=*/64, base::DoNothing(), base::DoNothing(),
      done.GetCallback());

  fetcher.Complete(net::ERR_CONNECTION_RESET, -1);
  ASSERT_TRUE(done.IsReady());
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_CONNECTION_RESET, result.net_error);
  EXPECT_EQ(0, result.content_size);
  EXPECT_TRUE(result.invalidate_partial_file);
  EXPECT_FALSE(result.is_disk_full);
}

}  // namespace
}  // namespace update_client
