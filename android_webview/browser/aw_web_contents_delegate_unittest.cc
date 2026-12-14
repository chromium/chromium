// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/aw_web_contents_delegate.h"

#include <memory>
#include <utility>

#include "android_webview/browser/aw_contents_io_thread_client.h"
#include "android_webview/common/aw_features.h"
#include "base/android/jni_android.h"
#include "base/android/scoped_java_ref.h"
#include "base/callback_list.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/network_service_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/mock_navigation_handle.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_content_client_initializer.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

using base::android::AttachCurrentThread;

namespace android_webview {

namespace {

class AwWebContentsDelegateTest : public testing::Test {
 protected:
  void SetUp() override {
    JNIEnv* env = AttachCurrentThread();
    delegate_ = std::make_unique<AwWebContentsDelegate>(
        env, base::android::ScopedJavaLocalRef<jobject>());
  }

  void TearDown() override {
    delegate_.reset();
    if (browser_context_) {
      browser_context_.reset();
      DrainNetworkServiceAndTasks();
    }
    content_client_initializer_.reset();
  }

  std::unique_ptr<content::WebContents> CreateTestWebContents() {
    if (!content_client_initializer_) {
      content_client_initializer_ =
          std::make_unique<content::TestContentClientInitializer>();
    }
    if (!browser_context_) {
      browser_context_ = std::make_unique<content::TestBrowserContext>();
      // Keep storage partitions in memory so `NetworkContext` uses
      // `SharedDictionaryManagerInMemory` instead of posting `BLOCK_SHUTDOWN`
      // SQLite cleanup tasks from the persistent `NetworkService` thread.
      browser_context_->set_is_off_the_record(true);
    }
    return content::WebContentsTester::CreateTestWebContents(
        browser_context_.get(), nullptr);
  }

  void DrainNetworkServiceAndTasks() {
    // Drain multi-hop Mojo setup/disconnect and background tasks across the
    // persistent `NetworkService` thread, `ThreadPool`, and UI thread before
    // tearing down `content_client_initializer_`, `task_environment_`, and
    // `feature_list_`.
    constexpr int kMaxDrainRounds = 4;
    for (int i = 0; i < kMaxDrainRounds; ++i) {
      if (content::GetNetworkTaskRunner()) {
        base::RunLoop network_run_loop;
        content::GetNetworkTaskRunner()->PostTaskAndReply(
            FROM_HERE, base::DoNothing(), network_run_loop.QuitClosure());
        network_run_loop.Run();
      }
      if (auto* thread_pool = base::ThreadPoolInstance::Get()) {
        thread_pool->FlushForTesting();
      }
      base::RunLoop ui_run_loop;
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, ui_run_loop.QuitClosure());
      ui_run_loop.Run();
    }
  }

  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<content::TestContentClientInitializer>
      content_client_initializer_;
  std::unique_ptr<content::TestBrowserContext> browser_context_;
  std::unique_ptr<AwWebContentsDelegate> delegate_;
};

}  // namespace

// `WebView.loadUrl()` always issues a browser-initiated navigation with the
// `ui::PAGE_TRANSITION_FROM_API` qualifier set. The relaxed prerender
// activation match should apply to such navigations.
TEST_F(AwWebContentsDelegateTest,
       ShouldAllowPartialParamMismatchForBrowserInitiatedLoadUrl) {
  content::MockNavigationHandle handle;
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_TYPED | ui::PAGE_TRANSITION_FROM_API));
  EXPECT_TRUE(delegate_->ShouldAllowPartialParamMismatchOfPrerender2(handle));
}

// A browser-initiated navigation that does not originate from
// `WebView.loadUrl()` (e.g., a reload) should not relax prerender activation
// matching.
TEST_F(AwWebContentsDelegateTest,
       ShouldNotAllowPartialParamMismatchForBrowserInitiatedNonLoadUrl) {
  content::MockNavigationHandle handle;
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(ui::PAGE_TRANSITION_RELOAD);
  EXPECT_FALSE(delegate_->ShouldAllowPartialParamMismatchOfPrerender2(handle));
}

// A renderer-initiated navigation never originates from `WebView.loadUrl()`,
// so the relaxed prerender activation match should not apply regardless of the
// transition qualifier supplied by the renderer.
TEST_F(AwWebContentsDelegateTest,
       ShouldNotAllowPartialParamMismatchForRendererInitiated) {
  content::MockNavigationHandle handle;
  handle.set_is_renderer_initiated(true);
  handle.set_page_transition(ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_FROM_API));
  EXPECT_FALSE(delegate_->ShouldAllowPartialParamMismatchOfPrerender2(handle));
}

TEST_F(AwWebContentsDelegateTest,
       AddNewContentsDeletesRejectedPopupSynchronously) {
  std::unique_ptr<content::WebContents> new_contents = CreateTestWebContents();
  ASSERT_TRUE(new_contents);
  base::WeakPtr<content::WebContents> weak_new_contents =
      new_contents->GetWeakPtr();

  bool was_blocked = false;
  delegate_->AddNewContents(
      /*source=*/nullptr, std::move(new_contents), GURL(),
      ui::mojom::WindowOpenDisposition::kNewPopup,
      blink::mojom::WindowFeatures(), /*user_gesture=*/true, &was_blocked);

  EXPECT_TRUE(was_blocked);
  // With synchronous deletion enabled by default, the rejected `WebContents`
  // is destroyed before `AddNewContents()` returns rather than via
  // `DeleteSoon()`.
  EXPECT_FALSE(weak_new_contents);
}

TEST_F(AwWebContentsDelegateTest, AddNewContentsKillSwitchUsesDeleteSoon) {
  feature_list_.InitAndDisableFeature(
      features::kWebViewSynchronouslyDeleteRejectedPopups);

  std::unique_ptr<content::WebContents> new_contents = CreateTestWebContents();
  ASSERT_TRUE(new_contents);
  base::WeakPtr<content::WebContents> weak_new_contents =
      new_contents->GetWeakPtr();

  bool was_blocked = false;
  delegate_->AddNewContents(
      /*source=*/nullptr, std::move(new_contents), GURL(),
      ui::mojom::WindowOpenDisposition::kNewPopup,
      blink::mojom::WindowFeatures(), /*user_gesture=*/true, &was_blocked);

  EXPECT_TRUE(was_blocked);
  EXPECT_TRUE(weak_new_contents);

  EXPECT_TRUE(base::test::RunUntil([&]() { return !weak_new_contents; }));
}

TEST_F(AwWebContentsDelegateTest, WebContentsCreatedMarksPendingPopup) {
  std::unique_ptr<content::WebContents> new_contents = CreateTestWebContents();
  delegate_->WebContentsCreated(/*source_contents=*/nullptr, {}, "", GURL(),
                                new_contents.get());

  scoped_refptr<AwContentsIoThreadClient::PendingPopupState> state =
      AwContentsIoThreadClient::GetPendingPopupState(new_contents.get());
  ASSERT_TRUE(state);

  bool resolved = false;
  base::CallbackListSubscription subscription;
  base::RunLoop resolved_loop;
  base::RunLoop register_loop;
  content::GetIOThreadTaskRunner({})->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        subscription = state->AddCallback(base::BindLambdaForTesting([&]() {
          resolved = true;
          subscription = {};
          resolved_loop.Quit();
        }));
        EXPECT_TRUE(subscription);
        register_loop.Quit();
      }));
  register_loop.Run();
  EXPECT_FALSE(resolved);

  new_contents.reset();
  resolved_loop.Run();
  EXPECT_TRUE(resolved);
}

TEST_F(AwWebContentsDelegateTest,
       WebContentsCreatedKillSwitchDoesNotMarkPendingPopup) {
  feature_list_.InitAndDisableFeature(
      features::kWebViewDeferPendingPopupRequests);

  std::unique_ptr<content::WebContents> new_contents = CreateTestWebContents();
  delegate_->WebContentsCreated(/*source_contents=*/nullptr, {}, "", GURL(),
                                new_contents.get());

  EXPECT_EQ(nullptr,
            AwContentsIoThreadClient::GetPendingPopupState(new_contents.get()));
}

}  // namespace android_webview
