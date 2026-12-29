// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/cocoa/tab_contents/web_drag_bookmark_handler_mac.h"

#import <AppKit/AppKit.h>

#include <memory>

#import "base/apple/scoped_objc_class_swizzler.h"
#include "base/memory/scoped_refptr.h"
#include "chrome/browser/ui/bookmarks/bookmark_tab_helper.h"
#import "chrome/browser/ui/cocoa/test/cocoa_test_helper.h"
#include "chrome/test/base/testing_profile.h"
#include "components/bookmarks/browser/bookmark_node_data.h"
#include "components/remote_cocoa/browser/window.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/clipboard/clipboard_util_mac.h"
#include "ui/gfx/native_ui_types.h"
#include "url/gurl.h"

@interface NSPasteboard (WebDragBookmarkHandlerMacTest)
+ (NSPasteboard*)cr_webDragBookmarkHandlerTest_pasteboardWithName:
    (NSPasteboardName)name;
@end

namespace {

class RecordingBookmarkDragDelegate : public BookmarkTabHelper::BookmarkDrag {
 public:
  RecordingBookmarkDragDelegate() = default;
  ~RecordingBookmarkDragDelegate() override = default;

  void OnDragEnter(const bookmarks::BookmarkNodeData& data) override {
    ++drag_enter_count_;
    last_data_ = data;
  }

  void OnDragOver(const bookmarks::BookmarkNodeData& data) override {
    ++drag_over_count_;
    last_data_ = data;
  }

  void OnDragLeave(const bookmarks::BookmarkNodeData& data) override {
    ++drag_leave_count_;
    last_data_ = data;
  }

  void OnDrop(const bookmarks::BookmarkNodeData& data) override {
    ++drop_count_;
    last_data_ = data;
  }

  int drag_enter_count() const { return drag_enter_count_; }
  int drag_over_count() const { return drag_over_count_; }
  int drag_leave_count() const { return drag_leave_count_; }
  int drop_count() const { return drop_count_; }
  const bookmarks::BookmarkNodeData& last_data() const { return last_data_; }

 private:
  int drag_enter_count_ = 0;
  int drag_over_count_ = 0;
  int drag_leave_count_ = 0;
  int drop_count_ = 0;
  bookmarks::BookmarkNodeData last_data_;
};

class WebDragBookmarkHandlerMacTest;
WebDragBookmarkHandlerMacTest* g_active_test = nullptr;

class WebDragBookmarkHandlerMacTest : public CocoaTest {
 public:
  void SetUp() override {
    CocoaTest::SetUp();
    testing_profile_ = TestingProfile::Builder().Build();
    contents_ = content::WebContentsTester::CreateTestWebContents(
        testing_profile_.get(), nullptr);

    // Create the isolated pasteboard before swizzling +pasteboardWithName: so
    // tests never read or mutate the shared system drag pasteboard.
    fake_drag_pasteboard_ = base::MakeRefCounted<ui::UniquePasteboard>();
    g_active_test = this;
    pasteboard_swizzler_ =
        std::make_unique<base::apple::ScopedObjCClassSwizzler>(
            [NSPasteboard class], @selector(pasteboardWithName:),
            @selector(cr_webDragBookmarkHandlerTest_pasteboardWithName:));
  }

  void TearDown() override {
    if (auto* helper = BookmarkTabHelper::FromWebContents(contents_.get())) {
      helper->set_bookmark_drag_delegate(nullptr);
    }
    [contents_->GetNativeView().GetNativeNSView() removeFromSuperview];
    contents_.reset();

    pasteboard_swizzler_.reset();
    g_active_test = nullptr;
    fake_drag_pasteboard_.reset();

    testing_profile_.reset();
    CocoaTest::TearDown();
  }

  NSPasteboard* OnPasteboardWithName(id receiver,
                                     SEL selector,
                                     NSPasteboardName name) {
    if ([name isEqualToString:NSPasteboardNameDrag]) {
      ++drag_pasteboard_requests_;
      return fake_drag_pasteboard_->get();
    }
    return pasteboard_swizzler_->InvokeOriginal<NSPasteboard*>(receiver,
                                                               selector, name);
  }

  void AttachContentsToWindow() {
    NSView* native_view = contents_->GetNativeView().GetNativeNSView();
    ASSERT_TRUE(native_view);
    NSWindow* window = test_window();
    [window.contentView addSubview:native_view];
    ASSERT_EQ(contents_->GetTopLevelNativeWindow().GetNativeNSWindow(), window);
  }

  void InstallBookmarkDragDelegate() {
    BookmarkTabHelper::CreateForWebContents(contents_.get());
    BookmarkTabHelper::FromWebContents(contents_.get())
        ->set_bookmark_drag_delegate(&drag_delegate_);
  }

  void WriteUrlToDragPasteboard(NSString* url, NSString* title) {
    NSPasteboard* pboard = fake_drag_pasteboard_->get();
    [pboard clearContents];
    ASSERT_TRUE(
        [pboard writeObjects:ui::clipboard_util::PasteboardItemsFromUrls(
                                 @[ url ], @[ title ])]);
  }

  void WriteFileUrlToDragPasteboard(NSString* file_url) {
    NSPasteboard* pboard = fake_drag_pasteboard_->get();
    [pboard clearContents];
    NSPasteboardItem* item = [[NSPasteboardItem alloc] init];
    ASSERT_TRUE([item setString:file_url forType:NSPasteboardTypeFileURL]);
    ASSERT_TRUE([pboard writeObjects:@[ item ]]);
  }

  content::WebContents* contents() { return contents_.get(); }
  int drag_pasteboard_requests() const { return drag_pasteboard_requests_; }
  const RecordingBookmarkDragDelegate& drag_delegate() const {
    return drag_delegate_;
  }

 private:
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<TestingProfile> testing_profile_;
  RecordingBookmarkDragDelegate drag_delegate_;
  std::unique_ptr<content::WebContents> contents_;
  scoped_refptr<ui::UniquePasteboard> fake_drag_pasteboard_;
  std::unique_ptr<base::apple::ScopedObjCClassSwizzler> pasteboard_swizzler_;
  int drag_pasteboard_requests_ = 0;
};

TEST_F(WebDragBookmarkHandlerMacTest, ReadsDragPasteboardForInProcessWindow) {
  ASSERT_NO_FATAL_FAILURE(AttachContentsToWindow());
  InstallBookmarkDragDelegate();
  ASSERT_NO_FATAL_FAILURE(
      WriteUrlToDragPasteboard(@"https://example.com/", @"Example"));

  WebDragBookmarkHandlerMac handler;
  handler.DragInitialize(contents());
  EXPECT_EQ(1, drag_pasteboard_requests());

  handler.OnDragEnter();
  EXPECT_EQ(1, drag_delegate().drag_enter_count());
  ASSERT_TRUE(drag_delegate().last_data().is_valid());
  ASSERT_EQ(1u, drag_delegate().last_data().elements.size());
  EXPECT_EQ(GURL("https://example.com/"),
            drag_delegate().last_data().elements[0].url);
  EXPECT_EQ(u"Example", drag_delegate().last_data().elements[0].title);

  handler.OnDrop();
  EXPECT_EQ(1, drag_delegate().drop_count());
  EXPECT_TRUE(drag_delegate().last_data().is_valid());

  // OnDrop clears cached bookmark drag data.
  handler.OnDragOver();
  EXPECT_EQ(1, drag_delegate().drag_over_count());
  EXPECT_FALSE(drag_delegate().last_data().is_valid());
}

TEST_F(WebDragBookmarkHandlerMacTest, SkipsDragPasteboardForRemoteWindow) {
  ASSERT_NO_FATAL_FAILURE(AttachContentsToWindow());
  // PWA tabs still have a BookmarkDrag delegate installed by
  // extensions::TabHelper, so keep one attached here.
  InstallBookmarkDragDelegate();
  ASSERT_NO_FATAL_FAILURE(
      WriteUrlToDragPasteboard(@"https://example.com/", @"Example"));

  remote_cocoa::ScopedNativeWindowMapping remote_mapping(
      gfx::NativeWindow(test_window()), /*app_host=*/nullptr,
      /*in_process_window_bridge=*/nullptr, /*mojo_interface=*/nullptr);
  ASSERT_TRUE(
      remote_cocoa::IsWindowRemote(contents()->GetTopLevelNativeWindow()));

  WebDragBookmarkHandlerMac handler;
  handler.DragInitialize(contents());
  EXPECT_EQ(0, drag_pasteboard_requests());

  handler.OnDragEnter();
  EXPECT_EQ(1, drag_delegate().drag_enter_count());
  EXPECT_FALSE(drag_delegate().last_data().is_valid());

  handler.OnDrop();
  EXPECT_EQ(1, drag_delegate().drop_count());
  EXPECT_FALSE(drag_delegate().last_data().is_valid());
}

TEST_F(WebDragBookmarkHandlerMacTest,
       ClearsStaleDragDataWhenMovedToRemoteWindow) {
  ASSERT_NO_FATAL_FAILURE(AttachContentsToWindow());
  InstallBookmarkDragDelegate();
  ASSERT_NO_FATAL_FAILURE(
      WriteUrlToDragPasteboard(@"https://example.com/", @"Example"));

  WebDragBookmarkHandlerMac handler;
  handler.DragInitialize(contents());
  EXPECT_EQ(1, drag_pasteboard_requests());
  handler.OnDragEnter();
  ASSERT_TRUE(drag_delegate().last_data().is_valid());

  remote_cocoa::ScopedNativeWindowMapping remote_mapping(
      gfx::NativeWindow(test_window()), /*app_host=*/nullptr,
      /*in_process_window_bridge=*/nullptr, /*mojo_interface=*/nullptr);
  handler.DragInitialize(contents());
  EXPECT_EQ(1, drag_pasteboard_requests());

  handler.OnDragEnter();
  EXPECT_FALSE(drag_delegate().last_data().is_valid());
}

TEST_F(WebDragBookmarkHandlerMacTest,
       ClearsStaleDragDataOnDragLeaveAndNonBookmarkDrag) {
  ASSERT_NO_FATAL_FAILURE(AttachContentsToWindow());
  InstallBookmarkDragDelegate();
  ASSERT_NO_FATAL_FAILURE(
      WriteUrlToDragPasteboard(@"https://example.com/", @"Example"));

  WebDragBookmarkHandlerMac handler;
  handler.DragInitialize(contents());
  handler.OnDragLeave();
  EXPECT_EQ(1, drag_delegate().drag_leave_count());
  EXPECT_TRUE(drag_delegate().last_data().is_valid());

  handler.OnDragOver();
  EXPECT_FALSE(drag_delegate().last_data().is_valid());

  // Re-initializing with a file-only drag (without an intervening OnDragLeave)
  // also clears previously read bookmark data.
  handler.DragInitialize(contents());
  handler.OnDragEnter();
  ASSERT_TRUE(drag_delegate().last_data().is_valid());

  ASSERT_NO_FATAL_FAILURE(
      WriteFileUrlToDragPasteboard(@"file:///tmp/screenshot.png"));
  handler.DragInitialize(contents());
  handler.OnDragEnter();
  EXPECT_FALSE(drag_delegate().last_data().is_valid());
}

TEST_F(WebDragBookmarkHandlerMacTest, SkipsDragPasteboardWithoutWindow) {
  InstallBookmarkDragDelegate();
  ASSERT_FALSE(contents()->GetTopLevelNativeWindow());
  ASSERT_NO_FATAL_FAILURE(
      WriteUrlToDragPasteboard(@"https://example.com/", @"Example"));

  WebDragBookmarkHandlerMac handler;
  handler.DragInitialize(contents());
  EXPECT_EQ(0, drag_pasteboard_requests());
}

TEST_F(WebDragBookmarkHandlerMacTest,
       SkipsDragPasteboardWithoutBookmarkDragDelegate) {
  ASSERT_NO_FATAL_FAILURE(AttachContentsToWindow());
  ASSERT_NO_FATAL_FAILURE(
      WriteUrlToDragPasteboard(@"https://example.com/", @"Example"));

  WebDragBookmarkHandlerMac handler;
  handler.DragInitialize(contents());
  EXPECT_EQ(0, drag_pasteboard_requests());

  BookmarkTabHelper::CreateForWebContents(contents());
  handler.DragInitialize(contents());
  EXPECT_EQ(0, drag_pasteboard_requests());
}

}  // namespace

@implementation NSPasteboard (WebDragBookmarkHandlerMacTest)
+ (NSPasteboard*)cr_webDragBookmarkHandlerTest_pasteboardWithName:
    (NSPasteboardName)name {
  return g_active_test->OnPasteboardWithName(self, _cmd, name);
}
@end
