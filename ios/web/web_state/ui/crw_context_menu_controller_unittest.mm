// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/web_state/ui/crw_context_menu_controller.h"

#import <UIKit/UIKit.h>
#import <WebKit/WebKit.h>

#import <memory>
#import <string>
#import <utility>
#import <vector>

#import "base/apple/foundation_util.h"
#import "base/functional/bind.h"
#import "base/ios/block_types.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "ios/web/common/features.h"
#import "ios/web/js_features/context_menu/context_menu_constants.h"
#import "ios/web/js_features/context_menu/context_menu_java_script_feature.h"
#import "ios/web/js_messaging/java_script_feature_manager.h"
#import "ios/web/public/js_messaging/content_world.h"
#import "ios/web/public/js_messaging/script_message.h"
#import "ios/web/public/js_messaging/script_message_value.h"
#import "ios/web/public/test/fakes/fake_browser_state.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/fakes/fake_web_state_delegate.h"
#import "ios/web/public/ui/context_menu_params.h"
#import "ios/web/web_state/ui/buildflags.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace {

// `FakeWebState` subclass that retains the `WebStateDelegate` passed to
// `SetDelegate`.
class TestContextMenuWebState : public web::FakeWebState {
 public:
  web::WebStateDelegate* GetDelegate() override { return delegate_; }
  void SetDelegate(web::WebStateDelegate* delegate) override {
    delegate_ = delegate;
  }

 private:
  raw_ptr<web::WebStateDelegate> delegate_ = nullptr;
};

// Minimal `WebStateDelegate` recording context menu configuration callbacks.
class TestContextMenuWebStateDelegate : public web::FakeWebStateDelegate {
 public:
  void ContextMenuConfiguration(
      web::WebState* source,
      const web::ContextMenuParams& params,
      void (^completion_handler)(UIContextMenuConfiguration*)) override {
    ++context_menu_configuration_calls_;
    completion_handler(resolved_configuration_);
  }

  UIContextMenuConfiguration* GetCustomContextMenuConfiguration() override {
    return deferred_configuration_;
  }

  void ContextMenuConfigurationLoaded(
      UIContextMenuConfiguration* configuration,
      UIContextMenuConfiguration* update) override {
#if BUILDFLAG(IOS_USE_BE_DEFERRED_CONTEXT_MENU)
    loaded_updates_.emplace_back(configuration, update);
#endif
  }

  void set_deferred_configuration(UIContextMenuConfiguration* configuration) {
    deferred_configuration_ = configuration;
  }

  void set_resolved_configuration(UIContextMenuConfiguration* configuration) {
    resolved_configuration_ = configuration;
  }

  int context_menu_configuration_calls() const {
    return context_menu_configuration_calls_;
  }

#if BUILDFLAG(IOS_USE_BE_DEFERRED_CONTEXT_MENU)
  const std::vector<
      std::pair<UIContextMenuConfiguration*, UIContextMenuConfiguration*>>&
  loaded_updates() const {
    return loaded_updates_;
  }
#endif

 private:
  UIContextMenuConfiguration* deferred_configuration_ = nil;
  UIContextMenuConfiguration* resolved_configuration_ = nil;
  int context_menu_configuration_calls_ = 0;
#if BUILDFLAG(IOS_USE_BE_DEFERRED_CONTEXT_MENU)
  std::vector<
      std::pair<UIContextMenuConfiguration*, UIContextMenuConfiguration*>>
      loaded_updates_;
#endif
};

UIContextMenuConfiguration* CreateDummyConfiguration() {
  return [UIContextMenuConfiguration configurationWithIdentifier:nil
                                                 previewProvider:nil
                                                  actionProvider:nil];
}

// Test fixture for `CRWContextMenuController` lifecycle and menu dismissal.
class CRWContextMenuControllerTest : public PlatformTest {
 protected:
  CRWContextMenuControllerTest() {
    scoped_feature_list_.InitAndEnableFeature(
        web::features::kEnableBEContextMenuConfiguration);
  }

  void SetUp() override {
    PlatformTest::SetUp();

    web::JavaScriptFeatureManager::FromBrowserState(&browser_state_)
        ->ConfigureFeatures(
            {web::ContextMenuJavaScriptFeature::FromBrowserState(
                &browser_state_)});

    web_state_ = std::make_unique<TestContextMenuWebState>();
    web_state_->SetBrowserState(&browser_state_);
    web_state_->SetDelegate(&delegate_);

    auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
    auto main_frame =
        web::FakeWebFrame::CreateMainWebFrame(GURL("https://example.test/"));
    main_frame->set_browser_state(&browser_state_);
    main_frame_ = main_frame.get();
    frames_manager->AddWebFrame(std::move(main_frame));
    web_state_->SetWebFramesManager(web::ContentWorld::kIsolatedWorld,
                                    std::move(frames_manager));

    container_view_ = [[UIView alloc] init];
    controller_ = [[CRWContextMenuController alloc]
        initWithWebView:[[WKWebView alloc] init]
               webState:web_state_.get()
          containerView:container_view_];

    for (id<UIInteraction> candidate in container_view_.interactions) {
      interaction_ = base::apple::ObjCCast<UIContextMenuInteraction>(candidate);
      if (interaction_) {
        break;
      }
    }
    ASSERT_TRUE(interaction_);
    mock_interaction_ = OCMPartialMock(interaction_);
  }

  void TearDown() override {
    main_frame_ = nullptr;
    [mock_interaction_ stopMocking];
    [controller_ close];
    controller_ = nil;
    PlatformTest::TearDown();
  }

  // Finishes a navigation on `web_state_` with the given state.
  void FinishNavigation(bool has_committed, bool is_same_document) {
    web::FakeNavigationContext context;
    context.SetHasCommitted(has_committed);
    context.SetIsSameDocument(is_same_document);
    web_state_->OnNavigationFinished(&context);
  }

  // Triggers `contextMenuInteraction:configurationForMenuAtLocation:` on
  // `controller_`.
  UIContextMenuConfiguration* RequestContextMenuConfiguration() {
    return [interaction_.delegate contextMenuInteraction:interaction_
                          configurationForMenuAtLocation:CGPointZero];
  }

  // Extracts the `requestID` argument from the last `findElementAtPoint` JS
  // call recorded on `main_frame_`.
  std::string ExtractLastFetchRequestID() const {
    const std::string call =
        base::UTF16ToUTF8(main_frame_->GetLastJavaScriptCall());
    const size_t start = call.find("[\"");
    if (start == std::string::npos) {
      return std::string();
    }
    const size_t id_start = start + 2;
    const size_t id_end = call.find('"', id_start);
    if (id_end == std::string::npos) {
      return std::string();
    }
    return call.substr(id_start, id_end - id_start);
  }

  // Simulates a JS element-fetch response for `request_id`.
  void DeliverElementFetchResponse(const std::string& request_id) {
    NSDictionary* dict = @{
      @"requestId" : base::SysUTF8ToNSString(request_id),
      @(web::kContextMenuElementFrameIdName) : @(web::kMainFakeFrameId),
      @(web::kContextMenuElementHyperlink) : @"https://example.test/link",
    };

    const GURL origin_url("https://example.test/");
    web::ScriptMessage message(web::ScriptMessageValue(dict),
                               /*is_user_interacting=*/true,
                               /*is_main_frame=*/true, origin_url,
                               url::Origin::Create(origin_url));
    web::ContextMenuJavaScriptFeature::FromBrowserState(&browser_state_)
        ->ScriptMessageReceived(web_state_.get(), message);
  }

#if BUILDFLAG(IOS_USE_BE_DEFERRED_CONTEXT_MENU)
  // Verifies that running `trigger` during an in-flight deferred fetch aborts
  // the pending configuration with nil and ignores a late JS response.
  void VerifyDeferredFetchCancelledBy(ProceduralBlock trigger) {
    if (@available(iOS 17.4, *)) {
      UIContextMenuConfiguration* deferred_config = CreateDummyConfiguration();
      delegate_.set_deferred_configuration(deferred_config);
      delegate_.set_resolved_configuration(CreateDummyConfiguration());

      EXPECT_EQ(deferred_config, RequestContextMenuConfiguration());
      const std::string request_id = ExtractLastFetchRequestID();
      ASSERT_FALSE(request_id.empty());

      trigger();
      ASSERT_EQ(1u, delegate_.loaded_updates().size());
      EXPECT_EQ(deferred_config, delegate_.loaded_updates()[0].first);
      EXPECT_EQ(nil, delegate_.loaded_updates()[0].second);

      DeliverElementFetchResponse(request_id);
      EXPECT_EQ(0, delegate_.context_menu_configuration_calls());
      EXPECT_EQ(1u, delegate_.loaded_updates().size());
    }
  }

  // Verifies that running `trigger` during an in-flight deferred fetch allows
  // the fetch to complete and fulfill the pending configuration.
  void VerifyDeferredFetchKeptBy(ProceduralBlock trigger) {
    if (@available(iOS 17.4, *)) {
      UIContextMenuConfiguration* deferred_config = CreateDummyConfiguration();
      UIContextMenuConfiguration* resolved_config = CreateDummyConfiguration();
      delegate_.set_deferred_configuration(deferred_config);
      delegate_.set_resolved_configuration(resolved_config);

      EXPECT_EQ(deferred_config, RequestContextMenuConfiguration());
      const std::string request_id = ExtractLastFetchRequestID();
      ASSERT_FALSE(request_id.empty());

      trigger();
      EXPECT_TRUE(delegate_.loaded_updates().empty());

      DeliverElementFetchResponse(request_id);
      EXPECT_EQ(1, delegate_.context_menu_configuration_calls());
      ASSERT_EQ(1u, delegate_.loaded_updates().size());
      EXPECT_EQ(deferred_config, delegate_.loaded_updates()[0].first);
      EXPECT_EQ(resolved_config, delegate_.loaded_updates()[0].second);
    }
  }
#endif

  // Finishes a navigation on the main queue while
  // `ContextMenuNestedCFRunLoop()` is spinning for a synchronous element fetch,
  // then delivers the fetched element response afterwards.
  UIContextMenuConfiguration* RunNestedRunLoopFetchWithNavigation(
      bool has_committed,
      bool is_same_document) {
    delegate_.set_deferred_configuration(nil);

    base::WeakPtr<CRWContextMenuControllerTest> weak_self =
        weak_ptr_factory_.GetWeakPtr();
    main_frame_->SetJavaScriptFunctionCallback(
        "contextMenu.findElementAtPoint",
        base::BindRepeating(
            [](base::WeakPtr<CRWContextMenuControllerTest> weak_test,
               bool committed, bool same_document) {
              // Post to GCD so the block runs inside `CFRunLoopRun()`.
              dispatch_async(dispatch_get_main_queue(), ^{
                CRWContextMenuControllerTest* test = weak_test.get();
                if (!test) {
                  return;
                }
                const std::string request_id =
                    test->ExtractLastFetchRequestID();
                test->FinishNavigation(committed, same_document);
                if (!request_id.empty()) {
                  test->DeliverElementFetchResponse(request_id);
                }
              });
            },
            weak_self, has_committed, is_same_document));

    return RequestContextMenuConfiguration();
  }

  // `scoped_feature_list_` must outlive `task_environment_`.
  base::test::ScopedFeatureList scoped_feature_list_;
  base::test::TaskEnvironment task_environment_;
  web::FakeBrowserState browser_state_;
  TestContextMenuWebStateDelegate delegate_;
  std::unique_ptr<TestContextMenuWebState> web_state_;
  raw_ptr<web::FakeWebFrame> main_frame_ = nullptr;
  UIView* container_view_;
  UIContextMenuInteraction* interaction_;
  CRWContextMenuController* controller_;
  id mock_interaction_;
  base::WeakPtrFactory<CRWContextMenuControllerTest> weak_ptr_factory_{this};
};

// Tests that the menu is dismissed when a cross-document navigation commits.
TEST_F(CRWContextMenuControllerTest, DismissesOnCrossDocumentNavigation) {
  OCMExpect([mock_interaction_ dismissMenu]);
  FinishNavigation(/*has_committed=*/true, /*is_same_document=*/false);
  EXPECT_OCMOCK_VERIFY(mock_interaction_);
}

// Tests that the menu stays open for same-document navigations.
TEST_F(CRWContextMenuControllerTest, KeepsMenuOnSameDocumentNavigation) {
  OCMReject([mock_interaction_ dismissMenu]);
  FinishNavigation(/*has_committed=*/true, /*is_same_document=*/true);
  EXPECT_OCMOCK_VERIFY(mock_interaction_);
}

// Tests that the menu stays open for navigations that do not commit.
TEST_F(CRWContextMenuControllerTest, KeepsMenuOnUncommittedNavigation) {
  OCMReject([mock_interaction_ dismissMenu]);
  FinishNavigation(/*has_committed=*/false, /*is_same_document=*/false);
  EXPECT_OCMOCK_VERIFY(mock_interaction_);
}

// Tests that the menu is dismissed when the `WebState` is hidden.
TEST_F(CRWContextMenuControllerTest, DismissesWhenHidden) {
  OCMExpect([mock_interaction_ dismissMenu]);
  web_state_->WasHidden();
  EXPECT_OCMOCK_VERIFY(mock_interaction_);
}

// Tests that the menu is dismissed when the web content process crashes.
TEST_F(CRWContextMenuControllerTest, DismissesWhenRenderProcessGone) {
  OCMExpect([mock_interaction_ dismissMenu]);
  web_state_->OnRenderProcessGone();
  EXPECT_OCMOCK_VERIFY(mock_interaction_);
}

// Tests that the menu is dismissed when the `WebState` is destroyed, and that
// the controller stops observing it before it goes away.
TEST_F(CRWContextMenuControllerTest, DismissesWhenWebStateDestroyed) {
  OCMExpect([mock_interaction_ dismissMenu]);
  main_frame_ = nullptr;
  web_state_.reset();
  EXPECT_OCMOCK_VERIFY(mock_interaction_);
}

// Tests that calling `-close` dismisses the menu and stops observing the
// `WebState` so deallocating the controller before the `WebState` is safe.
TEST_F(CRWContextMenuControllerTest, CloseStopsObservingBeforeWebState) {
  OCMExpect([mock_interaction_ dismissMenu]);
  [controller_ close];
  EXPECT_OCMOCK_VERIFY(mock_interaction_);

  [mock_interaction_ stopMocking];
  mock_interaction_ = nil;
  interaction_ = nil;
  controller_ = nil;
  container_view_ = nil;
  main_frame_ = nullptr;
  web_state_.reset();
}

// Tests that no element fetch starts when the render process has crashed or
// after `-close`.
TEST_F(CRWContextMenuControllerTest, SkipsFetchWhenCrashedOrClosed) {
  delegate_.set_deferred_configuration(CreateDummyConfiguration());
  web_state_->SetIsCrashed(true);
  EXPECT_EQ(nil, RequestContextMenuConfiguration());

  web_state_->SetIsCrashed(false);
  [controller_ close];
  EXPECT_EQ(nil, RequestContextMenuConfiguration());

  EXPECT_TRUE(main_frame_->GetLastJavaScriptCall().empty());
  EXPECT_EQ(0, delegate_.context_menu_configuration_calls());
}

#if BUILDFLAG(IOS_USE_BE_DEFERRED_CONTEXT_MENU)
// Tests that a cross-document navigation cancels an in-flight deferred fetch.
TEST_F(CRWContextMenuControllerTest,
       CancelsDeferredFetchOnCrossDocumentNavigation) {
  VerifyDeferredFetchCancelledBy(^{
    FinishNavigation(/*has_committed=*/true, /*is_same_document=*/false);
  });
}

// Tests that a same-document navigation keeps an in-flight deferred fetch.
TEST_F(CRWContextMenuControllerTest,
       KeepsDeferredFetchOnSameDocumentNavigation) {
  VerifyDeferredFetchKeptBy(^{
    FinishNavigation(/*has_committed=*/true, /*is_same_document=*/true);
  });
}

// Tests that an uncommitted navigation keeps an in-flight deferred fetch.
TEST_F(CRWContextMenuControllerTest,
       KeepsDeferredFetchOnUncommittedNavigation) {
  VerifyDeferredFetchKeptBy(^{
    FinishNavigation(/*has_committed=*/false, /*is_same_document=*/false);
  });
}

// Tests that hiding the `WebState` cancels an in-flight deferred fetch.
TEST_F(CRWContextMenuControllerTest, CancelsDeferredFetchWhenHidden) {
  VerifyDeferredFetchCancelledBy(^{
    web_state_->WasHidden();
  });
}

// Tests that a render process crash cancels an in-flight deferred fetch.
TEST_F(CRWContextMenuControllerTest,
       CancelsDeferredFetchWhenRenderProcessGone) {
  VerifyDeferredFetchCancelledBy(^{
    web_state_->OnRenderProcessGone();
  });
}

// Tests that `-close` cancels an in-flight deferred fetch.
TEST_F(CRWContextMenuControllerTest, CancelsDeferredFetchOnClose) {
  VerifyDeferredFetchCancelledBy(^{
    [controller_ close];
  });
}

// Tests that destroying the `WebState` cancels an in-flight deferred fetch.
TEST_F(CRWContextMenuControllerTest,
       CancelsDeferredFetchWhenWebStateDestroyed) {
  if (@available(iOS 17.4, *)) {
    UIContextMenuConfiguration* deferred_config = CreateDummyConfiguration();
    delegate_.set_deferred_configuration(deferred_config);
    delegate_.set_resolved_configuration(CreateDummyConfiguration());

    EXPECT_EQ(deferred_config, RequestContextMenuConfiguration());
    const std::string request_id = ExtractLastFetchRequestID();
    ASSERT_FALSE(request_id.empty());

    OCMExpect([mock_interaction_ dismissMenu]);
    main_frame_ = nullptr;
    web_state_.reset();
    EXPECT_OCMOCK_VERIFY(mock_interaction_);

    DeliverElementFetchResponse(request_id);
    EXPECT_EQ(0, delegate_.context_menu_configuration_calls());
    // `~TestContextMenuWebState` clears `delegate_` before `~FakeWebState`
    // notifies `WebStateDestroyed`, so no `ContextMenuConfigurationLoaded`
    // callback can fire on the detached delegate.
    EXPECT_TRUE(delegate_.loaded_updates().empty());
  }
}
#endif

// Tests that a cross-document navigation aborts a synchronous nested-runloop
// element fetch without presenting a menu.
TEST_F(CRWContextMenuControllerTest,
       CancelsNestedRunLoopFetchOnCrossDocumentNavigation) {
  delegate_.set_resolved_configuration(CreateDummyConfiguration());
  UIContextMenuConfiguration* config = RunNestedRunLoopFetchWithNavigation(
      /*has_committed=*/true, /*is_same_document=*/false);
  EXPECT_EQ(nil, config);
  EXPECT_EQ(0, delegate_.context_menu_configuration_calls());
}

// Tests that a same-document navigation allows a synchronous nested-runloop
// element fetch to complete and present the menu.
TEST_F(CRWContextMenuControllerTest,
       KeepsNestedRunLoopFetchOnSameDocumentNavigation) {
  UIContextMenuConfiguration* expected_config = CreateDummyConfiguration();
  delegate_.set_resolved_configuration(expected_config);
  UIContextMenuConfiguration* config = RunNestedRunLoopFetchWithNavigation(
      /*has_committed=*/true, /*is_same_document=*/true);
  EXPECT_EQ(expected_config, config);
  EXPECT_EQ(1, delegate_.context_menu_configuration_calls());
}

}  // namespace
