// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/devtools/protocol/pending_file_chooser.h"

#include <optional>
#include <tuple>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/test_future.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "url/gurl.h"

namespace content::protocol {

namespace {

using FileChooserFuture =
    base::test::TestFuture<std::optional<std::vector<base::FilePath>>>;

class PendingFileChooserTest : public RenderViewHostTestHarness {
 public:
  void SetUp() override {
    RenderViewHostTestHarness::SetUp();
    NavigateAndCommit(GURL("https://example.test/start"));
  }
};

TEST_F(PendingFileChooserTest, CancelsOnDestroy) {
  FileChooserFuture future;
  auto pending = base::MakeRefCounted<PendingFileChooser>(
      "req-1", *main_rfh(), ui::SelectFileDialog::SELECT_OPEN_FILE,
      future.GetCallback());
  EXPECT_EQ(pending->request_id(), "req-1");
  EXPECT_EQ(pending->type(), ui::SelectFileDialog::SELECT_OPEN_FILE);
  EXPECT_TRUE(pending->is_pending());

  pending.reset();
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Take(), std::nullopt);
}

TEST_F(PendingFileChooserTest, TakeCallbackPreventsCancellationOnDestroy) {
  FileChooserFuture future;
  auto pending = base::MakeRefCounted<PendingFileChooser>(
      "req-2", *main_rfh(), ui::SelectFileDialog::SELECT_SAVEAS_FILE,
      future.GetCallback());
  base::OnceClosure cancel = pending->GetCancelClosure();

  PendingFileChooser::FileChooserCallback taken = pending->TakeCallback();
  EXPECT_FALSE(pending->is_pending());
  EXPECT_TRUE(taken);

  std::move(cancel).Run();
  pending.reset();
  EXPECT_FALSE(future.IsReady());

  std::move(taken).Run(
      std::vector<base::FilePath>{base::FilePath(FILE_PATH_LITERAL("/a.txt"))});
  ASSERT_TRUE(future.IsReady());
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(future.Get()->size(), 1u);
}

TEST_F(PendingFileChooserTest, CancelsViaCancelClosure) {
  FileChooserFuture future;
  auto pending = base::MakeRefCounted<PendingFileChooser>(
      "req-3", *main_rfh(), ui::SelectFileDialog::SELECT_OPEN_FILE,
      future.GetCallback());
  base::OnceClosure cancel = pending->GetCancelClosure();

  std::move(cancel).Run();
  EXPECT_FALSE(pending->is_pending());
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Take(), std::nullopt);
}

TEST_F(PendingFileChooserTest, CancelsWhenObservedSubframeDeleted) {
  RenderFrameHostTester::For(main_rfh())->InitializeRenderFrameIfNeeded();
  RenderFrameHost* subframe =
      RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  ASSERT_NE(subframe, nullptr);

  FileChooserFuture subframe_future;
  auto subframe_pending = base::MakeRefCounted<PendingFileChooser>(
      "req-sub", *subframe, ui::SelectFileDialog::SELECT_OPEN_FILE,
      subframe_future.GetCallback());

  FileChooserFuture main_future;
  auto main_pending = base::MakeRefCounted<PendingFileChooser>(
      "req-main", *main_rfh(), ui::SelectFileDialog::SELECT_OPEN_FILE,
      main_future.GetCallback());

  RenderFrameHostTester::For(subframe)->Detach();
  EXPECT_FALSE(subframe_pending->is_pending());
  ASSERT_TRUE(subframe_future.IsReady());
  EXPECT_EQ(subframe_future.Take(), std::nullopt);

  EXPECT_TRUE(main_pending->is_pending());
  EXPECT_FALSE(main_future.IsReady());
  std::ignore = main_pending->TakeCallback();
}

TEST_F(PendingFileChooserTest, CancelsOnCrossDocumentNavigationOnly) {
  FileChooserFuture future;
  auto pending = base::MakeRefCounted<PendingFileChooser>(
      "req-nav", *main_rfh(), ui::SelectFileDialog::SELECT_OPEN_FILE,
      future.GetCallback());

  // Same-document navigation leaves the pending chooser open.
  NavigationSimulator::CreateRendererInitiated(
      GURL("https://example.test/start#hash"), main_rfh())
      ->CommitSameDocument();
  EXPECT_TRUE(pending->is_pending());
  EXPECT_FALSE(future.IsReady());

  // Cross-document navigation cancels it.
  NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://example.test/next"), main_rfh());
  EXPECT_FALSE(pending->is_pending());
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Take(), std::nullopt);
}

TEST_F(PendingFileChooserTest, CancelCallbackDroppingLastReferenceIsSafe) {
  scoped_refptr<PendingFileChooser> pending;
  bool canceled = false;
  pending = base::MakeRefCounted<PendingFileChooser>(
      "req-drop", *main_rfh(), ui::SelectFileDialog::SELECT_OPEN_FILE,
      base::BindOnce(
          [](scoped_refptr<PendingFileChooser>* holder, bool* canceled_flag,
             std::optional<std::vector<base::FilePath>> paths) {
            EXPECT_EQ(paths, std::nullopt);
            holder->reset();
            *canceled_flag = true;
          },
          &pending, &canceled));
  base::OnceClosure cancel = pending->GetCancelClosure();

  std::move(cancel).Run();
  EXPECT_TRUE(canceled);
  EXPECT_EQ(pending, nullptr);
}

TEST_F(PendingFileChooserTest, CancelsWhenFrameLeavesActiveState) {
  RenderFrameHostTester::For(main_rfh())->InitializeRenderFrameIfNeeded();
  RenderFrameHost* subframe =
      RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  ASSERT_NE(subframe, nullptr);

  FileChooserFuture subframe_future;
  auto subframe_pending = base::MakeRefCounted<PendingFileChooser>(
      "req-sub-inactive", *subframe, ui::SelectFileDialog::SELECT_OPEN_FILE,
      subframe_future.GetCallback());

  FileChooserFuture main_future;
  auto main_pending = base::MakeRefCounted<PendingFileChooser>(
      "req-main-active", *main_rfh(), ui::SelectFileDialog::SELECT_OPEN_FILE,
      main_future.GetCallback());

  static_cast<RenderFrameHostImpl*>(subframe)->SetLifecycleState(
      RenderFrameHostImpl::LifecycleStateImpl::kInBackForwardCache);
  EXPECT_FALSE(subframe_pending->is_pending());
  ASSERT_TRUE(subframe_future.IsReady());
  EXPECT_EQ(subframe_future.Take(), std::nullopt);

  EXPECT_TRUE(main_pending->is_pending());
  EXPECT_FALSE(main_future.IsReady());
  std::ignore = main_pending->TakeCallback();
}

}  // namespace

}  // namespace content::protocol
