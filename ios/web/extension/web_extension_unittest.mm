// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/extension/web_extension.h"

#import <WebKit/WebKit.h>

#import <memory>
#import <utility>

#import "base/apple/foundation_util.h"
#import "base/base_paths.h"
#import "base/files/file_path.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/path_service.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace web {

namespace {

// Returns the path to the dummy extension directory.
base::FilePath GetTestExtensionPath() {
  base::FilePath test_extension_path;
  base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &test_extension_path);
  return test_extension_path.AppendASCII("ios/web/test/data/dummy_extension");
}

}  // namespace

class WebExtensionTest : public PlatformTest {
 protected:
  base::test::TaskEnvironment task_environment_;
};

// Tests loading a valid web extension from a URL and caching the result.
TEST_F(WebExtensionTest, TestLoadExtensionSuccess) API_AVAILABLE(ios(18.4)) {
  NSURL* url = base::apple::FilePathToNSURL(GetTestExtensionPath());
  WebExtension extension(url);
  EXPECT_NSEQ(url, extension.GetExtensionURL());
  EXPECT_EQ(nil, extension.GetWKWebExtension());

  base::test::TestFuture<WKWebExtension*> future;
  extension.CreateWKWebExtension(future.GetCallback());
  WKWebExtension* result = future.Get();
  ASSERT_NE(nil, result);
  EXPECT_EQ(result, extension.GetWKWebExtension());

  // Calling CreateWKWebExtension again returns the cached instance.
  base::test::TestFuture<WKWebExtension*> cached_future;
  extension.CreateWKWebExtension(cached_future.GetCallback());
  EXPECT_EQ(result, cached_future.Get());
}

// Tests that concurrent calls to CreateWKWebExtension both receive the loaded
// extension.
TEST_F(WebExtensionTest, TestLoadExtensionConcurrentCalls)
API_AVAILABLE(ios(18.4)) {
  NSURL* url = base::apple::FilePathToNSURL(GetTestExtensionPath());
  WebExtension extension(url);

  base::test::TestFuture<WKWebExtension*> future1;
  base::test::TestFuture<WKWebExtension*> future2;
  extension.CreateWKWebExtension(future1.GetCallback());
  extension.CreateWKWebExtension(future2.GetCallback());

  WKWebExtension* result1 = future1.Get();
  WKWebExtension* result2 = future2.Get();
  ASSERT_NE(nil, result1);
  EXPECT_EQ(result1, result2);
  EXPECT_EQ(result1, extension.GetWKWebExtension());
}

// Tests loading a non-existent extension directory.
TEST_F(WebExtensionTest, TestLoadExtensionFailureInvalidDirectory)
API_AVAILABLE(ios(18.4)) {
  NSURL* invalid_url = [NSURL fileURLWithPath:@"/non/existent/path"
                                  isDirectory:YES];
  WebExtension extension(invalid_url);
  EXPECT_EQ(nil, extension.GetWKWebExtension());

  base::test::TestFuture<WKWebExtension*> future;
  extension.CreateWKWebExtension(future.GetCallback());
  WKWebExtension* result = future.Get();
  EXPECT_EQ(nil, result);
  EXPECT_EQ(nil, extension.GetWKWebExtension());

  // Calling CreateWKWebExtension again returns nil immediately.
  base::test::TestFuture<WKWebExtension*> failed_future;
  extension.CreateWKWebExtension(failed_future.GetCallback());
  EXPECT_EQ(nil, failed_future.Get());
}

// Tests that `OnExtensionLoadComplete` is invoked on both success and failure.
TEST_F(WebExtensionTest, TestOnExtensionLoadComplete) API_AVAILABLE(ios(18.4)) {
  class API_AVAILABLE(ios(18.4)) TestHookWebExtension : public WebExtension {
   public:
    explicit TestHookWebExtension(NSURL* url) : WebExtension(url) {}

    bool load_complete_called() const { return load_complete_called_; }
    bool last_success() const { return last_success_; }
    NSError* last_error() const { return last_error_; }

   protected:
    void OnExtensionLoadComplete(bool success, NSError* error) override {
      load_complete_called_ = true;
      last_success_ = success;
      last_error_ = error;
    }

   private:
    bool load_complete_called_ = false;
    bool last_success_ = false;
    NSError* last_error_ = nil;
  };

  NSURL* valid_url = base::apple::FilePathToNSURL(GetTestExtensionPath());
  TestHookWebExtension valid_extension(valid_url);
  base::test::TestFuture<WKWebExtension*> success_future;
  valid_extension.CreateWKWebExtension(success_future.GetCallback());
  EXPECT_NE(nil, success_future.Get());
  EXPECT_TRUE(valid_extension.load_complete_called());
  EXPECT_TRUE(valid_extension.last_success());
  EXPECT_EQ(nil, valid_extension.last_error());

  NSURL* invalid_url = [NSURL fileURLWithPath:@"/non/existent/path"
                                  isDirectory:YES];
  TestHookWebExtension invalid_extension(invalid_url);
  base::test::TestFuture<WKWebExtension*> failure_future;
  invalid_extension.CreateWKWebExtension(failure_future.GetCallback());
  EXPECT_EQ(nil, failure_future.Get());
  EXPECT_TRUE(invalid_extension.load_complete_called());
  EXPECT_FALSE(invalid_extension.last_success());
  EXPECT_NE(nil, invalid_extension.last_error());
}

// Tests that destroying `WebExtension` inside `OnExtensionLoadComplete` does
// not crash and still invokes pending callbacks.
TEST_F(WebExtensionTest, TestDestroyInOnExtensionLoadComplete)
API_AVAILABLE(ios(18.4)) {
  class API_AVAILABLE(ios(18.4)) SelfDestroyingWebExtension
      : public WebExtension {
   public:
    SelfDestroyingWebExtension(NSURL* url, base::OnceClosure on_complete)
        : WebExtension(url), on_complete_(std::move(on_complete)) {}

   protected:
    void OnExtensionLoadComplete(bool success, NSError* error) override {
      std::move(on_complete_).Run();
    }

   private:
    base::OnceClosure on_complete_;
  };

  NSURL* valid_url = base::apple::FilePathToNSURL(GetTestExtensionPath());
  std::unique_ptr<SelfDestroyingWebExtension> extension;
  extension = std::make_unique<SelfDestroyingWebExtension>(
      valid_url, base::BindOnce(
                     [](std::unique_ptr<SelfDestroyingWebExtension>* ext) {
                       ext->reset();
                     },
                     &extension));

  base::test::TestFuture<WKWebExtension*> future;
  extension->CreateWKWebExtension(future.GetCallback());
  EXPECT_NE(nil, future.Get());
  EXPECT_EQ(nullptr, extension);
}

}  // namespace web
