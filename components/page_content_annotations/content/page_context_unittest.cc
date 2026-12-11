// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_content_annotations/content/page_context.h"

#include "base/memory/weak_ptr.h"
#include "components/page_content_annotations/content/logical_page_handle.h"
#include "content/public/browser/page.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace page_content_annotations {

namespace {

class PageContextTest : public content::RenderViewHostTestHarness {};

TEST_F(PageContextTest, GetAndClearLogicalPageHandle) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/a"));
  content::Page& page = web_contents()->GetPrimaryPage();

  // Clearing before any handle is created is a zero-allocation no-op.
  EXPECT_EQ(nullptr, PageContext::GetForPage(page));
  PageContext::ClearLogicalPageHandleForTesting(page);
  EXPECT_EQ(nullptr, PageContext::GetForPage(page));

  base::WeakPtr<LogicalPageHandle> handle1 =
      PageContext::GetOrCreateLogicalPageHandle(page).GetWeakPtr();
  ASSERT_TRUE(handle1);
  EXPECT_EQ(&page, &handle1->page());

  // Repeated calls return the same handle.
  base::WeakPtr<LogicalPageHandle> handle1_again =
      PageContext::GetOrCreateLogicalPageHandle(page).GetWeakPtr();
  ASSERT_TRUE(handle1_again);
  EXPECT_EQ(handle1.get(), handle1_again.get());

  // Clearing deletes the `PageContext` and invalidates the active handle, and a
  // subsequent `GetOrCreateLogicalPageHandle()` creates a fresh `PageContext`
  // and `LogicalPageHandle`.
  ASSERT_NE(nullptr, PageContext::GetForPage(page));
  PageContext::ClearLogicalPageHandleForTesting(page);
  EXPECT_EQ(nullptr, PageContext::GetForPage(page));
  EXPECT_FALSE(handle1);
  EXPECT_FALSE(handle1_again);

  base::WeakPtr<LogicalPageHandle> handle2 =
      PageContext::GetOrCreateLogicalPageHandle(page).GetWeakPtr();
  ASSERT_TRUE(handle2);
  EXPECT_EQ(&page, &handle2->page());
}

}  // namespace

}  // namespace page_content_annotations
