// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/web_contents/file_chooser_impl.h"

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/test/test_web_contents.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using ::testing::_;

namespace content {

class MockWebContentsDelegateForFileChooser : public WebContentsDelegate {
 public:
  // Mock the method to inspect the parameters it receives.
  MOCK_METHOD(void,
              RunFileChooser,
              (RenderFrameHost* render_frame_host,
               scoped_refptr<FileSelectListener> listener,
               const blink::mojom::FileChooserParams& params),
              (override));
};

class FileChooserImplTest : public RenderViewHostTestHarness {
 public:
  void SetUp() override {
    RenderViewHostTestHarness::SetUp();
    mock_web_contents_delegate_ =
        std::make_unique<MockWebContentsDelegateForFileChooser>();
    auto test_web_contents =
        TestWebContents::Create(browser_context(), nullptr);
    test_web_contents->SetDelegate(mock_web_contents_delegate_.get());
    SetContents(std::move(test_web_contents));

    // Navigate to page, otherwise OpenFileChooser() returns early.
    NavigateAndCommit(GURL(url::kAboutBlankURL));
  }

  void TearDown() override {
    mock_web_contents_delegate_.reset();
    RenderViewHostTestHarness::TearDown();
  }

 protected:
  std::unique_ptr<MockWebContentsDelegateForFileChooser>
      mock_web_contents_delegate_;
};

TEST_F(FileChooserImplTest, DefaultFileNameClearedWhenModeIsNotSave) {
  FileChooserImpl* file_chooser_impl =
      FileChooserImpl::CreateForTesting(
          static_cast<RenderFrameHostImpl*>(main_rfh()))
          .first;

  auto params = blink::mojom::FileChooserParams::New();
  params->mode = blink::mojom::FileChooserParams::Mode::kOpen;
  const base::FilePath kInitialFile =
      base::FilePath(FILE_PATH_LITERAL("file.txt"));
  params->default_file_name = kInitialFile;

  blink::mojom::FileChooserParamsPtr captured_params;
  EXPECT_CALL(*mock_web_contents_delegate_, RunFileChooser(_, _, _))
      .WillOnce(
          [&](RenderFrameHost* rfh, scoped_refptr<FileSelectListener> listener,
              const blink::mojom::FileChooserParams& passed_params) {
            // Capture the arguments for later inspection.
            captured_params = passed_params.Clone();

            // Avoid logging error on destruction in test.
            static_cast<FileChooserImpl::FileSelectListenerImpl*>(
                listener.get())
                ->SetListenerFunctionCalledTrueForTesting();
          });

  file_chooser_impl->OpenFileChooser(std::move(params), base::DoNothing());

  // Verify the default file name was cleared.
  ASSERT_TRUE(captured_params);
  EXPECT_EQ(captured_params->default_file_name, base::FilePath());
}

TEST_F(FileChooserImplTest, SaveModeBlocked) {
  auto chooser_and_remote = FileChooserImpl::CreateForTesting(
      static_cast<RenderFrameHostImpl*>(main_rfh()));
  // We keep the remote to send the message via mojo, which enables
  // ReportBadMessage to work properly.
  auto& chooser = chooser_and_remote.second;

  auto params = blink::mojom::FileChooserParams::New();
  params->mode = blink::mojom::FileChooserParams::Mode::kSave;
  params->default_file_name = base::FilePath(FILE_PATH_LITERAL("file.txt"));

  EXPECT_CALL(*mock_web_contents_delegate_, RunFileChooser(_, _, _)).Times(0);

  mojo::test::BadMessageObserver bad_message_observer;
  chooser->OpenFileChooser(std::move(params), base::DoNothing());
  chooser.FlushForTesting();
  EXPECT_EQ("FileChooser: Save mode is not allowed.",
            bad_message_observer.WaitForBadMessage());
}

TEST_F(FileChooserImplTest, OpenDirectoryModeBlocked) {
  auto chooser_and_remote = FileChooserImpl::CreateForTesting(
      static_cast<RenderFrameHostImpl*>(main_rfh()));
  // We keep the remote to send the message via mojo, which enables
  // ReportBadMessage to work properly.
  auto& chooser = chooser_and_remote.second;

  auto params = blink::mojom::FileChooserParams::New();
  params->mode = blink::mojom::FileChooserParams::Mode::kOpenDirectory;

  EXPECT_CALL(*mock_web_contents_delegate_, RunFileChooser(_, _, _)).Times(0);

  mojo::test::BadMessageObserver bad_message_observer;
  chooser->OpenFileChooser(std::move(params), base::DoNothing());
  chooser.FlushForTesting();
  EXPECT_EQ("FileChooser: Open directory mode is not allowed.",
            bad_message_observer.WaitForBadMessage());
}

TEST_F(FileChooserImplTest, SetCancelDevToolsInterceptionAfterComplete) {
  auto [impl, remote] = FileChooserImpl::CreateForTesting(
      static_cast<RenderFrameHostImpl*>(main_rfh()));

  auto params = blink::mojom::FileChooserParams::New();
  params->mode = blink::mojom::FileChooserParams::Mode::kOpen;

  EXPECT_CALL(*mock_web_contents_delegate_, RunFileChooser(_, _, _))
      .WillOnce([](RenderFrameHost*, scoped_refptr<FileSelectListener> listener,
                   const blink::mojom::FileChooserParams&) {
        listener->FileSelectionCanceled();
      });

  impl->OpenFileChooser(std::move(params), base::DoNothing());

  bool cancel_called = false;
  impl->SetCancelDevToolsInterception(
      base::BindOnce([](bool* called) { *called = true; }, &cancel_called));
  EXPECT_TRUE(impl->is_intercepted_by_devtools());

  // Reusing the same FileChooser pipe resets `is_intercepted_by_devtools()`.
  auto next_params = blink::mojom::FileChooserParams::New();
  next_params->mode = blink::mojom::FileChooserParams::Mode::kOpen;
  EXPECT_CALL(*mock_web_contents_delegate_, RunFileChooser(_, _, _))
      .WillOnce([](RenderFrameHost*, scoped_refptr<FileSelectListener> listener,
                   const blink::mojom::FileChooserParams&) {
        listener->FileSelectionCanceled();
      });
  impl->OpenFileChooser(std::move(next_params), base::DoNothing());
  EXPECT_FALSE(impl->is_intercepted_by_devtools());

  remote.reset();
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(cancel_called);
}

TEST_F(FileChooserImplTest,
       SetCancelDevToolsInterceptionClearedOnCompleteAndAllowsNextChooser) {
  auto [impl1, remote1] = FileChooserImpl::CreateForTesting(
      static_cast<RenderFrameHostImpl*>(main_rfh()));

  auto params1 = blink::mojom::FileChooserParams::New();
  params1->mode = blink::mojom::FileChooserParams::Mode::kOpen;

  scoped_refptr<FileSelectListener> captured_listener;
  EXPECT_CALL(*mock_web_contents_delegate_, RunFileChooser(_, _, _))
      .WillOnce([&](RenderFrameHost*,
                    scoped_refptr<FileSelectListener> listener,
                    const blink::mojom::FileChooserParams&) {
        captured_listener = std::move(listener);
      });

  impl1->OpenFileChooser(std::move(params1), base::DoNothing());
  ASSERT_TRUE(captured_listener);

  bool cancel_called = false;
  impl1->SetCancelDevToolsInterception(
      base::BindOnce([](bool* called) { *called = true; }, &cancel_called));
  EXPECT_TRUE(impl1->is_intercepted_by_devtools());

  captured_listener->FileSelectionCanceled();
  // `is_intercepted_by_devtools()` stays true until the pipe closes or a new
  // chooser starts, while `active_file_chooser_` is already cleared so a
  // consecutive chooser on a new pipe is not blocked.
  EXPECT_TRUE(impl1->is_intercepted_by_devtools());

  auto [impl2, remote2] = FileChooserImpl::CreateForTesting(
      static_cast<RenderFrameHostImpl*>(main_rfh()));
  auto params2 = blink::mojom::FileChooserParams::New();
  params2->mode = blink::mojom::FileChooserParams::Mode::kOpen;
  EXPECT_CALL(*mock_web_contents_delegate_, RunFileChooser(_, _, _))
      .WillOnce([](RenderFrameHost*, scoped_refptr<FileSelectListener> listener,
                   const blink::mojom::FileChooserParams&) {
        listener->FileSelectionCanceled();
      });
  impl2->OpenFileChooser(std::move(params2), base::DoNothing());

  remote1.reset();
  remote2.reset();
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(cancel_called);
}

TEST_F(FileChooserImplTest, SetCancelDevToolsInterceptionRunsOnDestroy) {
  auto [impl, remote] = FileChooserImpl::CreateForTesting(
      static_cast<RenderFrameHostImpl*>(main_rfh()));

  auto params = blink::mojom::FileChooserParams::New();
  params->mode = blink::mojom::FileChooserParams::Mode::kOpen;

  EXPECT_CALL(*mock_web_contents_delegate_, RunFileChooser(_, _, _))
      .WillOnce([](RenderFrameHost*, scoped_refptr<FileSelectListener> listener,
                   const blink::mojom::FileChooserParams&) {
        static_cast<FileChooserImpl::FileSelectListenerImpl*>(listener.get())
            ->SetListenerFunctionCalledTrueForTesting();
      });

  impl->OpenFileChooser(std::move(params), base::DoNothing());

  bool cancel_called = false;
  impl->SetCancelDevToolsInterception(
      base::BindOnce([](bool* called) { *called = true; }, &cancel_called));
  EXPECT_TRUE(impl->is_intercepted_by_devtools());

  remote.reset();
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(cancel_called);
}

}  // namespace content
