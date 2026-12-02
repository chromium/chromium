// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/extension/extension_controller_impl.h"

#import <WebKit/WebKit.h>

#import "base/functional/bind.h"
#import "base/test/test_future.h"
#import "ios/web/extension/gpc_web_extension/gpc_web_extension.h"
#import "ios/web/public/extension/extension_controller.h"
#import "ios/web/public/test/web_test.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"

namespace web {

class ExtensionControllerImplTest : public WebTest {
 public:
  ExtensionControllerImplTest() = default;
  ~ExtensionControllerImplTest() override = default;

 protected:
  bool LoadTrustedExtension(ExtensionControllerImpl* impl,
                            WKWebExtension* wk_extension,
                            NSArray<NSString*>* restrict_to_url_patterns,
                            bool allow_in_off_the_record)
      API_AVAILABLE(ios(18.4)) {
    return impl->LoadTrustedExtension(wk_extension, restrict_to_url_patterns,
                                      allow_in_off_the_record);
  }
};

// Tests that a newly created ExtensionController has no built-in extension
// loaded.
TEST_F(ExtensionControllerImplTest, TestInitialState) API_AVAILABLE(ios(18.4)) {
  std::unique_ptr<ExtensionController> controller =
      ExtensionController::Create();
  ASSERT_TRUE(controller);
  EXPECT_FALSE(controller->IsBuiltInExtensionLoaded(BuiltInExtension::kGPC));
}

// Tests loading and unloading a built-in extension into
// ExtensionControllerImpl.
TEST_F(ExtensionControllerImplTest, TestLoadAndUnloadBuiltInExtension)
API_AVAILABLE(ios(18.4)) {
  std::unique_ptr<ExtensionController> controller =
      ExtensionController::Create();
  ASSERT_TRUE(controller);

  base::test::TestFuture<bool> load_future;
  controller->LoadBuiltInExtension(BuiltInExtension::kGPC,
                                   load_future.GetCallback());
  EXPECT_TRUE(load_future.Get());
  EXPECT_TRUE(controller->IsBuiltInExtensionLoaded(BuiltInExtension::kGPC));

  // Test unloading the built-in extension.
  base::test::TestFuture<bool> unload_future;
  controller->UnloadBuiltInExtension(BuiltInExtension::kGPC,
                                     unload_future.GetCallback());
  EXPECT_TRUE(unload_future.Get());
  EXPECT_FALSE(controller->IsBuiltInExtensionLoaded(BuiltInExtension::kGPC));

  // Test unloading when the extension is not loaded returns false.
  base::test::TestFuture<bool> unload_not_loaded_future;
  controller->UnloadBuiltInExtension(BuiltInExtension::kGPC,
                                     unload_not_loaded_future.GetCallback());
  EXPECT_FALSE(unload_not_loaded_future.Get());
}

// Tests that GPCWebExtension singleton returns the same instance and can load
// and cache the WKWebExtension.
TEST_F(ExtensionControllerImplTest, TestGPCWebExtensionSingleton)
API_AVAILABLE(ios(18.4)) {
  GPCWebExtension* extension_mgr = GPCWebExtension::GetInstance();
  ASSERT_TRUE(extension_mgr);
  EXPECT_EQ(extension_mgr, GPCWebExtension::GetInstance());

  base::test::TestFuture<WKWebExtension*> future;
  extension_mgr->CreateWKWebExtension(future.GetCallback());
  WKWebExtension* extension = future.Get();
  EXPECT_TRUE(extension != nil);
  EXPECT_EQ(extension, extension_mgr->GetWKWebExtension());
}

// Tests that loading the GPC built-in extension grants access to private data.
TEST_F(ExtensionControllerImplTest, TestGPCExtensionHasAccessToPrivateData)
API_AVAILABLE(ios(18.4)) {
  std::unique_ptr<ExtensionController> controller =
      ExtensionController::Create();
  ASSERT_TRUE(controller);

  base::test::TestFuture<bool> load_future;
  controller->LoadBuiltInExtension(BuiltInExtension::kGPC,
                                   load_future.GetCallback());
  EXPECT_TRUE(load_future.Get());
  EXPECT_TRUE(controller->IsBuiltInExtensionLoaded(BuiltInExtension::kGPC));

  auto* impl = static_cast<ExtensionControllerImpl*>(controller.get());
  WKWebExtension* wk_extension =
      GPCWebExtension::GetInstance()->GetWKWebExtension();
  ASSERT_TRUE(wk_extension != nil);
  WKWebExtensionContext* context = [impl->GetWKWebExtensionController()
      extensionContextForExtension:wk_extension];
  ASSERT_TRUE(context != nil);
  EXPECT_TRUE(context.hasAccessToPrivateData);

  base::test::TestFuture<bool> unload_future;
  controller->UnloadBuiltInExtension(BuiltInExtension::kGPC,
                                     unload_future.GetCallback());
  EXPECT_TRUE(unload_future.Get());
}

// Tests that loading `BuiltInExtension::kGPCTest` scopes host access to the
// test match pattern.
TEST_F(ExtensionControllerImplTest, TestLoadGPCTestRestrictsMatchPatterns)
API_AVAILABLE(ios(18.4)) {
  std::unique_ptr<ExtensionController> controller =
      ExtensionController::Create();
  ASSERT_TRUE(controller);

  base::test::TestFuture<bool> load_future;
  controller->LoadBuiltInExtension(BuiltInExtension::kGPCTest,
                                   load_future.GetCallback());
  ASSERT_TRUE(load_future.Get());

  auto* impl = static_cast<ExtensionControllerImpl*>(controller.get());
  WKWebExtension* wk_extension =
      GPCWebExtension::GetInstance()->GetWKWebExtension();
  ASSERT_NE(nil, wk_extension);
  WKWebExtensionContext* context = [impl->GetWKWebExtensionController()
      extensionContextForExtension:wk_extension];
  ASSERT_NE(nil, context);
  EXPECT_TRUE([context
      hasAccessToURL:[NSURL
                         URLWithString:@"https://browsingtest.appspot.com/"]]);
  EXPECT_FALSE(
      [context hasAccessToURL:[NSURL URLWithString:@"https://example.com/"]]);
}

// Tests that `LoadTrustedExtension` with `restrict_to_url_patterns` grants
// only the specified match pattern and respects `allow_in_off_the_record =
// false`.
TEST_F(ExtensionControllerImplTest,
       TestLoadTrustedExtensionRestrictsPatternsAndNoPrivateData)
API_AVAILABLE(ios(18.4)) {
  base::test::TestFuture<WKWebExtension*> extension_future;
  GPCWebExtension::GetInstance()->CreateWKWebExtension(
      extension_future.GetCallback());
  WKWebExtension* wk_extension = extension_future.Get();
  ASSERT_NE(nil, wk_extension);

  std::unique_ptr<ExtensionController> controller =
      ExtensionController::Create();
  ASSERT_TRUE(controller);
  auto* impl = static_cast<ExtensionControllerImpl*>(controller.get());

  EXPECT_TRUE(LoadTrustedExtension(impl, wk_extension,
                                   @[ @"https://example.com/*" ],
                                   /*allow_in_off_the_record=*/false));
  WKWebExtensionContext* context = [impl->GetWKWebExtensionController()
      extensionContextForExtension:wk_extension];
  ASSERT_NE(nil, context);
  EXPECT_FALSE(context.hasAccessToPrivateData);
  ASSERT_EQ(1u, context.grantedPermissionMatchPatterns.count);
  WKWebExtensionMatchPattern* granted_pattern =
      context.grantedPermissionMatchPatterns.allKeys.firstObject;
  EXPECT_NSEQ(@"https://example.com/*", granted_pattern.string);
  EXPECT_FALSE(granted_pattern.matchesAllURLs);
  EXPECT_TRUE(
      [context hasAccessToURL:[NSURL URLWithString:@"https://example.com/"]]);
  EXPECT_FALSE([context
      hasAccessToURL:[NSURL
                         URLWithString:@"https://browsingtest.appspot.com/"]]);
}

}  // namespace web
