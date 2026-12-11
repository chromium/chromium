// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_content_annotations/content/logical_page_handle.h"

#include <optional>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/test/test_future.h"
#include "components/page_content_annotations/content/page_context.h"
#include "content/public/browser/page.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace page_content_annotations {

namespace {

class LogicalPageHandleTest : public content::RenderViewHostTestHarness {};

TEST_F(LogicalPageHandleTest,
       RegisterWillInvalidateCallbackNotifiesBeforeWeakPtrReset) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/a"));
  content::Page& page = web_contents()->GetPrimaryPage();

  base::WeakPtr<LogicalPageHandle> logical_page =
      PageContext::GetOrCreateLogicalPageHandle(page).GetWeakPtr();
  ASSERT_TRUE(logical_page);
  EXPECT_EQ(&page, &logical_page->page());

  base::test::TestFuture<void> invalidating_future;
  base::CallbackListSubscription sub =
      logical_page->RegisterWillInvalidateCallback(
          base::BindOnce(
              [](base::WeakPtr<LogicalPageHandle> handle_ref,
                 content::Page* expected_page) {
                ASSERT_TRUE(handle_ref);
                EXPECT_EQ(expected_page, &handle_ref->page());
              },
              logical_page, &page)
              .Then(invalidating_future.GetCallback()));

  base::test::TestFuture<void> cancelled_future;
  std::optional<base::CallbackListSubscription> cancelled_sub =
      logical_page->RegisterWillInvalidateCallback(
          cancelled_future.GetCallback());
  cancelled_sub.reset();

  PageContext::ClearLogicalPageHandleForTesting(page);
  EXPECT_TRUE(invalidating_future.IsReady());
  EXPECT_FALSE(logical_page);
  EXPECT_FALSE(cancelled_future.IsReady());
}

TEST_F(LogicalPageHandleTest, DeleteContentsNotifiesBeforeWeakPtrReset) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/a"));
  content::Page& page = web_contents()->GetPrimaryPage();

  base::WeakPtr<LogicalPageHandle> logical_page =
      PageContext::GetOrCreateLogicalPageHandle(page).GetWeakPtr();
  ASSERT_TRUE(logical_page);

  base::test::TestFuture<void> invalidating_future;
  base::CallbackListSubscription sub =
      logical_page->RegisterWillInvalidateCallback(
          base::BindOnce(
              [](base::WeakPtr<LogicalPageHandle> handle_ref,
                 content::Page* expected_page) {
                ASSERT_TRUE(handle_ref);
                EXPECT_EQ(expected_page, &handle_ref->page());
              },
              logical_page, &page)
              .Then(invalidating_future.GetCallback()));

  DeleteContents();
  EXPECT_TRUE(invalidating_future.IsReady());
  EXPECT_FALSE(logical_page);
}

TEST_F(LogicalPageHandleTest,
       CallbackResettingOwnSubscriptionDoesNotSkipSiblings) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/a"));
  content::Page& page = web_contents()->GetPrimaryPage();

  LogicalPageHandle& logical_page =
      PageContext::GetOrCreateLogicalPageHandle(page);

  base::test::TestFuture<void> first_future;
  std::optional<base::CallbackListSubscription> first_sub;
  first_sub = logical_page.RegisterWillInvalidateCallback(
      base::BindOnce(
          [](std::optional<base::CallbackListSubscription>* sub) {
            sub->reset();
          },
          &first_sub)
          .Then(first_future.GetCallback()));

  base::test::TestFuture<void> second_future;
  base::CallbackListSubscription second_sub =
      logical_page.RegisterWillInvalidateCallback(second_future.GetCallback());

  PageContext::ClearLogicalPageHandleForTesting(page);
  EXPECT_TRUE(first_future.IsReady());
  EXPECT_TRUE(second_future.IsReady());
}

}  // namespace

}  // namespace page_content_annotations
