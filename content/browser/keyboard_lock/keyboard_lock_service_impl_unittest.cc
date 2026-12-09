// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/keyboard_lock/keyboard_lock_service_impl.h"

#include <string>
#include <vector>

#include "base/test/test_future.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/test/test_render_view_host.h"
#include "content/test/test_web_contents.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/keyboard_lock/keyboard_lock.mojom.h"
#include "url/gurl.h"

using blink::mojom::KeyboardLockRequestResult;

namespace content {

namespace {

class TestKeyboardLockWebContentsDelegate : public WebContentsDelegate {
 public:
  void RequestKeyboardLock(WebContents* web_contents,
                           bool esc_key_locked) override {
    web_contents->GotResponseToKeyboardLockRequest(/*allowed=*/true);
  }
};

}  // namespace

class KeyboardLockServiceImplTest : public RenderViewHostImplTestHarness {
 public:
  void SetUp() override {
    RenderViewHostImplTestHarness::SetUp();
    web_contents()->SetDelegate(&delegate_);
    NavigateAndCommit(GURL("https://example.com"));
    KeyboardLockServiceImpl::CreateMojoService(
        main_rfh(), service_.BindNewPipeAndPassReceiver());
  }

  void TearDown() override {
    service_.reset();
    web_contents()->SetDelegate(nullptr);
    RenderViewHostImplTestHarness::TearDown();
  }

 protected:
  TestKeyboardLockWebContentsDelegate delegate_;
  mojo::Remote<blink::mojom::KeyboardLockService> service_;
};

TEST_F(KeyboardLockServiceImplTest, RejectsTooManyKeyCodes) {
  base::test::TestFuture<KeyboardLockRequestResult> future;
  std::vector<std::string> key_codes(blink::mojom::kMaxKeyboardLockKeyCodes + 1,
                                     "IntlRo");
  service_->RequestKeyboardLock(key_codes, future.GetCallback());
  EXPECT_EQ(future.Get(), KeyboardLockRequestResult::kNoValidKeyCodesError);
  EXPECT_EQ(contents()->GetKeyboardLockWidget(), nullptr);
}

TEST_F(KeyboardLockServiceImplTest, AcceptsUpToMaxKeyCodes) {
  base::test::TestFuture<KeyboardLockRequestResult> future;
  std::vector<std::string> key_codes(blink::mojom::kMaxKeyboardLockKeyCodes,
                                     "IntlRo");
  service_->RequestKeyboardLock(key_codes, future.GetCallback());
  EXPECT_EQ(future.Get(), KeyboardLockRequestResult::kSuccess);
  EXPECT_EQ(contents()->GetKeyboardLockWidget(),
            main_test_rfh()->GetRenderWidgetHost());
}

TEST_F(KeyboardLockServiceImplTest, TooManyKeyCodesCancelsExistingLock) {
  {
    base::test::TestFuture<KeyboardLockRequestResult> future;
    service_->RequestKeyboardLock({"KeyA"}, future.GetCallback());
    ASSERT_EQ(future.Get(), KeyboardLockRequestResult::kSuccess);
    ASSERT_EQ(contents()->GetKeyboardLockWidget(),
              main_test_rfh()->GetRenderWidgetHost());
  }

  {
    base::test::TestFuture<KeyboardLockRequestResult> future;
    std::vector<std::string> key_codes(
        blink::mojom::kMaxKeyboardLockKeyCodes + 1, "KeyA");
    service_->RequestKeyboardLock(key_codes, future.GetCallback());
    EXPECT_EQ(future.Get(), KeyboardLockRequestResult::kNoValidKeyCodesError);
    EXPECT_EQ(contents()->GetKeyboardLockWidget(), nullptr);
  }
}

TEST_F(KeyboardLockServiceImplTest, RejectsOverlongKeyCode) {
  {
    base::test::TestFuture<KeyboardLockRequestResult> future;
    service_->RequestKeyboardLock({"KeyA"}, future.GetCallback());
    ASSERT_EQ(future.Get(), KeyboardLockRequestResult::kSuccess);
    ASSERT_EQ(contents()->GetKeyboardLockWidget(),
              main_test_rfh()->GetRenderWidgetHost());
  }

  {
    base::test::TestFuture<KeyboardLockRequestResult> future;
    std::string overlong_code(100 * 1024, 'A');
    service_->RequestKeyboardLock({overlong_code}, future.GetCallback());
    EXPECT_EQ(future.Get(), KeyboardLockRequestResult::kNoValidKeyCodesError);
    EXPECT_EQ(contents()->GetKeyboardLockWidget(), nullptr);
  }
}

}  // namespace content
