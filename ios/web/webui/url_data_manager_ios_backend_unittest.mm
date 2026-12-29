// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/webui/url_data_manager_ios_backend.h"

#import <memory>
#import <string>
#import <string_view>
#import <utility>

#import "base/functional/callback_helpers.h"
#import "base/location.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/ref_counted_memory.h"
#import "base/memory/scoped_refptr.h"
#import "base/run_loop.h"
#import "base/task/single_thread_task_runner.h"
#import "ios/web/public/browser_state.h"
#import "ios/web/public/test/fakes/fake_browser_state.h"
#import "ios/web/public/test/fakes/fake_web_client.h"
#import "ios/web/public/test/scoped_testing_web_client.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/thread/web_task_traits.h"
#import "ios/web/public/webui/url_data_source_ios.h"
#import "ios/web/test/test_url_constants.h"
#import "net/base/net_errors.h"
#import "net/base/network_handle.h"
#import "net/base/request_priority.h"
#import "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#import "net/url_request/url_request.h"
#import "net/url_request/url_request_context.h"
#import "net/url_request/url_request_context_getter.h"
#import "net/url_request/url_request_test_util.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

namespace web {

namespace {

// Name of the test data source, i.e. the host of the URLs it serves.
constexpr char kTestSourceName[] = "test-source";

// Data served by the test data source.
constexpr char kTestData[] = "test data";

// A URLDataSourceIOS serving `kTestData`, and reporting its destruction.
class TestDataSource : public URLDataSourceIOS {
 public:
  // `destroyed` is set to true when this object is destroyed. It must outlive
  // this object. If `reply` is false, the requests for data are never answered.
  TestDataSource(bool* destroyed, bool reply)
      : destroyed_(destroyed), reply_(reply) {}

  ~TestDataSource() override { *destroyed_ = true; }

  // URLDataSourceIOS:
  std::string GetSource() const override { return kTestSourceName; }

  void StartDataRequest(std::string_view path,
                        GotDataCallback callback) override {
    if (!reply_) {
      return;
    }
    scoped_refptr<base::RefCountedMemory> bytes =
        base::MakeRefCounted<base::RefCountedString>(std::string(kTestData));
    std::move(callback).Run(std::move(bytes));
  }

  std::string GetMimeType(std::string_view path) const override {
    return "text/plain";
  }

 private:
  const raw_ptr<bool> destroyed_;
  const bool reply_;
};

}  // namespace

// Test fixture for URLDataManagerIOSBackend, which is owned by the
// URLDataManagerIOS of a BrowserState. By default, the UI and IO threads share
// the main thread.
class URLDataManagerIOSBackendTest : public PlatformTest {
 protected:
  explicit URLDataManagerIOSBackendTest(
      WebTaskEnvironment::IOThreadType io_thread_type =
          WebTaskEnvironment::IOThreadType::DEFAULT)
      : web_client_(std::make_unique<FakeWebClient>()),
        task_environment_(io_thread_type) {}

  // Adds a data source which sets `source_destroyed_` on destruction to
  // `browser_state`. If `reply` is false, the data source never answers the
  // requests for data.
  void AddDataSource(BrowserState* browser_state, bool reply = true) {
    // URLDataSourceIOS::Add() takes ownership of the data source.
    URLDataSourceIOS::Add(browser_state,
                          new TestDataSource(&source_destroyed_, reply));
  }

  // Returns a request for a URL served by the data source added by
  // AddDataSource(), using the URLRequestContext of `context_getter`.
  std::unique_ptr<net::URLRequest> CreateRequest(
      net::URLRequestContextGetter* context_getter,
      net::URLRequest::Delegate* delegate) {
    const GURL url(std::string(kTestWebUIScheme) + "://" + kTestSourceName +
                   "/path");
    return context_getter->GetURLRequestContext()->CreateRequest(
        url, net::DEFAULT_PRIORITY, delegate, TRAFFIC_ANNOTATION_FOR_TESTS,
        net::handles::kInvalidNetworkHandle);
  }

  // Runs the tasks pending on the IO thread, then the ones pending on the UI
  // thread (including those posted from the IO thread in the meantime).
  void RunPendingTasks() {
    base::RunLoop run_loop;
    GetIOThreadTaskRunner({})->PostTaskAndReply(FROM_HERE, base::DoNothing(),
                                                run_loop.QuitClosure());
    run_loop.Run();
    task_environment_.RunUntilIdle();
  }

  // Whether the data source added by AddDataSource() has been destroyed.
  // Declared before `task_environment_`, whose destructor runs pending tasks.
  bool source_destroyed_ = false;

  // Required to serve requests for URLs using `kTestWebUIScheme`.
  ScopedTestingWebClient web_client_;
  WebTaskEnvironment task_environment_;
};

// Test fixture running the tests both with the IO thread sharing the main
// thread with the UI thread, and with a real IO thread.
class URLDataManagerIOSBackendThreadedTest
    : public URLDataManagerIOSBackendTest,
      public testing::WithParamInterface<WebTaskEnvironment::IOThreadType> {
 protected:
  URLDataManagerIOSBackendThreadedTest()
      : URLDataManagerIOSBackendTest(GetParam()) {}
};

INSTANTIATE_TEST_SUITE_P(
    All,
    URLDataManagerIOSBackendThreadedTest,
    testing::Values(WebTaskEnvironment::IOThreadType::FAKE_THREAD,
                    WebTaskEnvironment::IOThreadType::REAL_THREAD));

// Tests that the backend, and thus the data sources it owns, is destroyed
// along with the BrowserState.
TEST_P(URLDataManagerIOSBackendThreadedTest, BackendDestroyedWithBrowserState) {
  auto browser_state = std::make_unique<FakeBrowserState>();
  AddDataSource(browser_state.get());
  RunPendingTasks();
  // The data source is owned by the backend.
  EXPECT_FALSE(source_destroyed_);

  browser_state.reset();
  RunPendingTasks();
  EXPECT_TRUE(source_destroyed_);
}

// Tests that a BrowserState can be destroyed while one of its data sources is
// still being added on the IO thread: this must not access the BrowserState,
// and the data source must be destroyed along with the backend as nothing else
// uses it. Regression test for crbug.com/446105534.
TEST_P(URLDataManagerIOSBackendThreadedTest,
       BrowserStateDestroyedWhileAddingDataSource) {
  auto browser_state = std::make_unique<FakeBrowserState>();
  AddDataSource(browser_state.get());
  browser_state.reset();
  // Data sources are destroyed on the UI thread, which has not run any task
  // since the data source was added.
  EXPECT_FALSE(source_destroyed_);

  RunPendingTasks();
  EXPECT_TRUE(source_destroyed_);
}

// Tests that a request is served by the data source of its BrowserState.
TEST_F(URLDataManagerIOSBackendTest, RequestServed) {
  FakeBrowserState browser_state;
  AddDataSource(&browser_state);

  net::TestDelegate delegate;
  std::unique_ptr<net::URLRequest> request =
      CreateRequest(browser_state.GetRequestContext(), &delegate);
  request->Start();
  delegate.RunUntilComplete();
  EXPECT_EQ(net::OK, delegate.request_status());
  EXPECT_EQ(kTestData, delegate.data_received());
}

// Tests that a request started after the destruction of the BrowserState fails:
// the protocol handler and its jobs are owned by the URLRequestContext, which
// outlives the BrowserState, so they must not access the BrowserState nor its
// backend, which is destroyed along with it. Regression test for
// crbug.com/446105534.
TEST_F(URLDataManagerIOSBackendTest, RequestStartedAfterBrowserStateDestroyed) {
  auto browser_state = std::make_unique<FakeBrowserState>();
  // The URLRequestContext owns the protocol handler for `kTestWebUIScheme`.
  scoped_refptr<net::URLRequestContextGetter> context_getter =
      browser_state->GetRequestContext();
  AddDataSource(browser_state.get());
  browser_state.reset();
  RunPendingTasks();
  EXPECT_TRUE(source_destroyed_);

  net::TestDelegate delegate;
  std::unique_ptr<net::URLRequest> request =
      CreateRequest(context_getter.get(), &delegate);
  request->Start();
  delegate.RunUntilComplete();
  EXPECT_EQ(net::ERR_CONTEXT_SHUT_DOWN, delegate.request_status());
}

// Tests that a BrowserState, and thus its backend, can be destroyed while a
// request is waiting for the data from one of its data sources: the request
// must not access the backend when it is later destroyed.
TEST_F(URLDataManagerIOSBackendTest, BrowserStateDestroyedWhileServingRequest) {
  auto browser_state = std::make_unique<FakeBrowserState>();
  scoped_refptr<net::URLRequestContextGetter> context_getter =
      browser_state->GetRequestContext();
  AddDataSource(browser_state.get(), /*reply=*/false);

  net::TestDelegate delegate;
  std::unique_ptr<net::URLRequest> request =
      CreateRequest(context_getter.get(), &delegate);
  request->Start();
  RunPendingTasks();
  // The request got its headers, and is waiting for the data.
  EXPECT_EQ(1, delegate.response_started_count());
  EXPECT_FALSE(delegate.response_completed());

  browser_state.reset();
  RunPendingTasks();
  EXPECT_TRUE(source_destroyed_);
  EXPECT_FALSE(delegate.response_completed());

  request.reset();
}

// Tests that replacing a data source while a request is in flight against the
// previous source does not drop the in-flight response.
TEST_F(URLDataManagerIOSBackendTest,
       InFlightRequestCompletesAfterDataSourceReplaced) {
  class DeferredDataSource : public URLDataSourceIOS {
   public:
    explicit DeferredDataSource(GotDataCallback* captured_callback)
        : captured_callback_(captured_callback) {}

    // URLDataSourceIOS:
    std::string GetSource() const override { return kTestSourceName; }
    void StartDataRequest(std::string_view path,
                          GotDataCallback callback) override {
      *captured_callback_ = std::move(callback);
    }
    std::string GetMimeType(std::string_view path) const override {
      return "text/plain";
    }

   private:
    raw_ptr<GotDataCallback> captured_callback_;
  };

  URLDataSourceIOS::GotDataCallback pending_callback;
  FakeBrowserState browser_state;
  URLDataSourceIOS::Add(&browser_state,
                        new DeferredDataSource(&pending_callback));

  net::TestDelegate delegate;
  std::unique_ptr<net::URLRequest> request =
      CreateRequest(browser_state.GetRequestContext(), &delegate);
  request->Start();
  RunPendingTasks();
  ASSERT_TRUE(pending_callback);
  EXPECT_FALSE(delegate.response_completed());

  // Replace the data source with a new instance for the same host while the
  // request on the first instance is still in flight.
  AddDataSource(&browser_state, /*reply=*/true);
  RunPendingTasks();

  // Completing the original data source's callback must still deliver the
  // response rather than hanging `ERR_IO_PENDING`.
  constexpr char kInFlightData[] = "in-flight response";
  std::move(pending_callback)
      .Run(base::MakeRefCounted<base::RefCountedString>(
          std::string(kInFlightData)));
  delegate.RunUntilComplete();
  EXPECT_EQ(net::OK, delegate.request_status());
  EXPECT_EQ(kInFlightData, delegate.data_received());
}

}  // namespace web
