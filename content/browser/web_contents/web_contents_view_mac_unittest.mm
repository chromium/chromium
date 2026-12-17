// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/web_contents/web_contents_view_mac.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/apple/foundation_util.h"
#import "base/apple/scoped_objc_class_swizzler.h"
#include "base/auto_reset.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "components/remote_cocoa/app_shim/application_bridge.h"
#include "components/remote_cocoa/app_shim/mouse_capture.h"
#include "components/remote_cocoa/app_shim/mouse_capture_delegate.h"
#include "components/remote_cocoa/app_shim/window_move_loop.h"
#include "components/remote_cocoa/common/application.mojom.h"
#include "components/remote_cocoa/common/file_path_with_access_grant.h"
#import "content/app_shim_remote_cocoa/web_contents_view_cocoa.h"
#include "content/browser/renderer_host/render_widget_host_impl.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/browser/web_contents/web_contents_view_drag_security_info.h"
#import "content/browser/web_contents/web_drag_dest_mac.h"
#include "content/common/web_contents_ns_view_bridge.mojom-test-utils.h"
#include "content/common/web_contents_ns_view_bridge.mojom.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_view_delegate.h"
#include "content/public/common/child_process_id.h"
#include "content/public/common/drop_data.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/fake_frame_widget.h"
#include "content/public/test/test_content_browser_client.h"
#include "content/public/test/test_renderer_host.h"
#include "content/test/test_render_view_host.h"
#include "content/test/test_web_contents.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_associated_remote.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/page/drag_operation.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/drag/drag.mojom.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/clipboard/clipboard_util_mac.h"
#include "ui/base/cocoa/drag_coordinator.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom.h"
#include "ui/base/test/cocoa_helper.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/gfx/image/image_skia.h"
#include "url/origin.h"

@interface NSView (WebContentsViewMacDragStartTestDonor)
- (NSDraggingSession*)
    cr_test_beginDraggingSessionWithItems:(NSArray<NSDraggingItem*>*)items
                                    event:(NSEvent*)event
                                   source:(id<NSDraggingSource>)source;
@end

@interface FakeDraggingInfoForDropTest : NSObject
@property(nonatomic, strong) NSPasteboard* draggingPasteboard;
- (NSPoint)draggingLocation;
- (NSDragOperation)draggingSourceOperationMask;
@end

@implementation FakeDraggingInfoForDropTest
@synthesize draggingPasteboard = _draggingPasteboard;
- (NSPoint)draggingLocation {
  return NSZeroPoint;
}
- (NSDragOperation)draggingSourceOperationMask {
  return NSDragOperationCopy;
}
@end

namespace content {

namespace {

// Records drag-end IPCs delivered to the renderer frame widget.
class RecordingFrameWidget : public FakeFrameWidget {
 public:
  using FakeFrameWidget::FakeFrameWidget;

  // FakeFrameWidget:
  void DragSourceEndedAt(const std::optional<gfx::PointF>& client_point,
                         const std::optional<gfx::PointF>& screen_point,
                         ui::mojom::DragOperation operation,
                         base::OnceClosure callback) override {
    ended_points_.emplace_back(client_point, screen_point);
    operation_ = operation;
    std::move(callback).Run();
  }

  void DragSourceSystemDragEnded() override { ++system_drag_ended_count_; }

  // Blocks until `DragSourceSystemDragEnded()` increments.
  [[nodiscard]] bool WaitForSystemDragEnded() {
    const int target = system_drag_ended_count_ + 1;
    return base::test::RunUntil(
        [&] { return system_drag_ended_count_ >= target; });
  }

  int system_drag_ended_count() const { return system_drag_ended_count_; }
  const auto& ended_points() const { return ended_points_; }
  ui::mojom::DragOperation operation() const { return operation_; }

 private:
  // `(client_point, screen_point)` pairs passed to `DragSourceEndedAt()`.
  std::vector<std::pair<std::optional<gfx::PointF>, std::optional<gfx::PointF>>>
      ended_points_;
  // Last operation passed to `DragSourceEndedAt()`.
  ui::mojom::DragOperation operation_ = ui::mojom::DragOperation::kCopy;
  // Total `DragSourceSystemDragEnded()` calls observed.
  int system_drag_ended_count_ = 0;
};

class FakeContentBrowserClient : public TestContentBrowserClient {
 public:
  bool IsDragAllowedByPolicy(const ClipboardEndpoint& source,
                             const DropData& drop_data) override {
    ++call_count_;
    if (on_policy_check_) {
      std::move(on_policy_check_).Run();
    }
    return allow_drag_;
  }

  bool was_called() const { return call_count_ > 0; }
  int call_count() const { return call_count_; }
  void set_allow_drag(bool allow_drag) { allow_drag_ = allow_drag; }
  void set_on_policy_check(base::OnceClosure on_policy_check) {
    on_policy_check_ = std::move(on_policy_check);
  }

 private:
  // Total `IsDragAllowedByPolicy()` calls observed.
  int call_count_ = 0;
  // Controls whether `IsDragAllowedByPolicy()` permits starting a drag.
  bool allow_drag_ = false;
  // Optional callback invoked inside `IsDragAllowedByPolicy()`.
  base::OnceClosure on_policy_check_;
};

// Minimal capture delegate standing in for a widget that has acquired mouse
// capture (as the bridge of a views::Widget does on SetCapture()).
class TestMouseCaptureDelegate
    : public remote_cocoa::CocoaMouseCaptureDelegate {
 public:
  explicit TestMouseCaptureDelegate(NSWindow* window) : window_(window) {}

  TestMouseCaptureDelegate(const TestMouseCaptureDelegate&) = delete;
  TestMouseCaptureDelegate& operator=(const TestMouseCaptureDelegate&) = delete;

  // remote_cocoa::CocoaMouseCaptureDelegate:
  bool PostCapturedEvent(NSEvent* event) override { return false; }
  void OnMouseCaptureLost() override {}
  NSWindow* GetWindow() const override { return window_; }

 private:
  NSWindow* __strong window_;
};

// Counts `HandleDragEnded()` notifications forwarded through `WebContentsImpl`.
class RecordingWebContentsDelegate : public WebContentsDelegate {
 public:
  // WebContentsDelegate:
  void HandleDragEnded() override { ++drag_ended_count_; }

  int drag_ended_count() const { return drag_ended_count_; }

 private:
  // Total `HandleDragEnded()` calls observed.
  int drag_ended_count_ = 0;
};

class WebContentsViewMacTest : public RenderViewHostImplTestHarness {
 public:
  void SetUp() override {
    RenderViewHostImplTestHarness::SetUp();

    const char kGoogleUrl[] = "https://google.com/";
    NavigateAndCommit(GURL(kGoogleUrl));
    original_client_ = SetBrowserClientForTesting(&fake_client_);

    view_ = std::make_unique<WebContentsViewMac>(
        static_cast<WebContentsImpl*>(contents()), nullptr);

    view_->CreateView(gfx::NativeView());
    frame_widget_ = std::make_unique<RecordingFrameWidget>(
        BindFakeFrameWidgetInterfaces(main_rfh()));
  }

  void TearDown() override {
    [view_->drag_dest() cleanupDragState];
    frame_widget_.reset();
    view_.reset();
    SetBrowserClientForTesting(original_client_);
    RenderViewHostImplTestHarness::TearDown();
  }

  gfx::ImageSkia CreateValidDragImage() {
    SkBitmap bitmap;
    bitmap.allocN32Pixels(1, 1);
    return gfx::ImageSkia::CreateFrom1xBitmap(bitmap);
  }

  RenderWidgetHostImpl* GetRenderWidgetHost() {
    return static_cast<RenderWidgetHostImpl*>(
        main_test_rfh()->GetRenderWidgetHost());
  }

  // Calls `WebContentsViewMac::StartDragging()` with sample text drag data.
  void StartSampleDrag(
      ui::mojom::DragEventSource source = ui::mojom::DragEventSource::kMouse) {
    DropData drop_data;
    drop_data.text = u"test data";
    view()->StartDragging(
        *main_rfh(), drop_data, blink::kDragOperationCopy,
        CreateValidDragImage(), gfx::Vector2d(), gfx::Rect(),
        blink::mojom::DragEventSourceInfo(gfx::Point(), source));
  }

  // Waits for drag-end IPCs with omitted cursor coordinates and `kNone`.
  [[nodiscard]] testing::AssertionResult WaitAndExpectAbortedDragEnded() {
    if (!frame_widget_->WaitForSystemDragEnded()) {
      return testing::AssertionFailure()
             << "Timed out waiting for DragSourceSystemDragEnded()";
    }
    if (frame_widget_->ended_points().size() != 1u) {
      return testing::AssertionFailure()
             << "Expected 1 DragSourceEndedAt() IPC, got "
             << frame_widget_->ended_points().size();
    }
    if (frame_widget_->ended_points()[0].first.has_value() ||
        frame_widget_->ended_points()[0].second.has_value()) {
      return testing::AssertionFailure()
             << "Expected omitted coordinates on aborted drag";
    }
    if (frame_widget_->operation() != ui::mojom::DragOperation::kNone) {
      return testing::AssertionFailure()
             << "Expected DragOperation::kNone on aborted drag";
    }
    return testing::AssertionSuccess();
  }

  WebContentsViewMac* view() { return view_.get(); }
  // Returns `view()` typed as `WebContentsNSViewHost&` for Mojo tests.
  remote_cocoa::mojom::WebContentsNSViewHost& view_host() { return *view_; }
  RecordingFrameWidget& frame_widget() { return *frame_widget_; }
  FakeContentBrowserClient& fake_client() { return fake_client_; }

 private:
  FakeContentBrowserClient fake_client_;
  raw_ptr<ContentBrowserClient> original_client_ = nullptr;
  std::unique_ptr<WebContentsViewMac> view_;
  // Records outgoing drag-end IPCs bound to `main_rfh()`'s frame widget.
  std::unique_ptr<RecordingFrameWidget> frame_widget_;
};

TEST_F(WebContentsViewMacTest, StartDragging_DisallowedByPolicy) {
  DropData drop_data;
  drop_data.text = u"test data";

  view()->StartDragging(*main_rfh(), drop_data, blink::kDragOperationCopy,
                        CreateValidDragImage(), gfx::Vector2d(), gfx::Rect(),
                        blink::mojom::DragEventSourceInfo());

  EXPECT_TRUE(fake_client().was_called());
}

TEST_F(WebContentsViewMacTest, StartDragging_RejectedWhileDragInProgress) {
  DropData drop_data;
  drop_data.text = u"test data";

  // Record that the drag destination has an in-progress drag, as would happen
  // for a previously started drag whose dragging session is still active.
  WebContentsViewDragSecurityInfo security_info;
  security_info.OnDragInitiated(GetRenderWidgetHost(), drop_data);
  [view()->drag_dest() initiateDragWithSecurityInfo:security_info];

  // A second StartDragging must be rejected before consulting the policy
  // delegate or otherwise touching drag state.
  view()->StartDragging(*main_rfh(), drop_data, blink::kDragOperationCopy,
                        CreateValidDragImage(), gfx::Vector2d(), gfx::Rect(),
                        blink::mojom::DragEventSourceInfo());
  EXPECT_FALSE(fake_client().was_called());

  // Once the in-progress drag has ended, StartDragging proceeds as normal.
  [view()->drag_dest() endDrag:base::DoNothing()];

  view()->StartDragging(*main_rfh(), drop_data, blink::kDragOperationCopy,
                        CreateValidDragImage(), gfx::Vector2d(), gfx::Rect(),
                        blink::mojom::DragEventSourceInfo());
  EXPECT_TRUE(fake_client().was_called());
}

// A drag must not start while a widget holds mouse capture: the held mouse
// button is driving that widget's gesture (e.g. a tab drag or an open menu).
TEST_F(WebContentsViewMacTest, StartDragging_RefusedWhileMouseCaptureHeld) {
  RecordingWebContentsDelegate delegate;
  contents()->SetDelegate(&delegate);
  CocoaTestHelperWindow* window = [[CocoaTestHelperWindow alloc] init];
  TestMouseCaptureDelegate capture_delegate(window);
  remote_cocoa::CocoaMouseCapture capture(&capture_delegate);
  ASSERT_TRUE(remote_cocoa::CocoaMouseCapture::GetGlobalCaptureWindow() != nil);

  DropData drop_data;
  drop_data.text = u"test data";

  view()->StartDragging(*main_rfh(), drop_data, blink::kDragOperationCopy,
                        CreateValidDragImage(), gfx::Vector2d(), gfx::Rect(),
                        blink::mojom::DragEventSourceInfo());

  // The drag request must be rejected before it reaches the policy check and
  // without dismissing any active sibling drag's delegate drop target.
  EXPECT_FALSE(fake_client().was_called());
  EXPECT_TRUE(WaitAndExpectAbortedDragEnded());
  EXPECT_EQ(delegate.drag_ended_count(), 0);
  contents()->SetDelegate(nullptr);
  [window close];
}

// Once mouse capture is released, drag requests must go through again.
TEST_F(WebContentsViewMacTest, StartDragging_AllowedAfterMouseCaptureReleased) {
  CocoaTestHelperWindow* window = [[CocoaTestHelperWindow alloc] init];
  {
    TestMouseCaptureDelegate capture_delegate(window);
    remote_cocoa::CocoaMouseCapture capture(&capture_delegate);
    ASSERT_TRUE(remote_cocoa::CocoaMouseCapture::GetGlobalCaptureWindow() !=
                nil);
  }
  ASSERT_TRUE(remote_cocoa::CocoaMouseCapture::GetGlobalCaptureWindow() == nil);

  DropData drop_data;
  drop_data.text = u"test data";

  view()->StartDragging(*main_rfh(), drop_data, blink::kDragOperationCopy,
                        CreateValidDragImage(), gfx::Vector2d(), gfx::Rect(),
                        blink::mojom::DragEventSourceInfo());

  EXPECT_TRUE(fake_client().was_called());
  [window close];
}

TEST_F(WebContentsViewMacTest, InitiallyHiddenButPaintingNativeView) {
  WebContents::CreateParams params(browser_context());
  params.initially_hidden_but_painting = true;
  std::unique_ptr<TestWebContents> web_contents(
      TestWebContents::Create(params));

  EXPECT_TRUE([web_contents->GetNativeView().GetNativeNSView() isHidden]);
}

TEST_F(WebContentsViewMacTest, InitiallyHiddenNativeView) {
  WebContents::CreateParams params(browser_context());
  params.initially_hidden = true;
  std::unique_ptr<TestWebContents> web_contents(
      TestWebContents::Create(params));

  EXPECT_TRUE([web_contents->GetNativeView().GetNativeNSView() isHidden]);
}

TEST_F(WebContentsViewMacTest, DragPromisedFileTo_ImageDrag) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  DropData drop_data;
  drop_data.file_contents =
      base::ToVector(base::byte_span_from_cstring("fake data"));

  base::FilePath target_path = temp_dir.GetPath().AppendASCII("test.png");
  base::FilePath actual_path;

  // The overridden Mojo methods are private, so downcast to the base class to
  // work around that.
  remote_cocoa::mojom::WebContentsNSViewHost* host = view();
  bool result = host->DragPromisedFileTo(process()->GetID(),
                                         main_test_rfh()->GetDocumentToken(),
                                         target_path, drop_data, &actual_path);

  EXPECT_TRUE(result);
  EXPECT_EQ(target_path, actual_path);

  // The actual file contents are written out by a task posted to the thread
  // pool.
  ASSERT_TRUE(base::test::RunUntil([&] {
    std::optional<std::vector<uint8_t>> file_content =
        ReadFileToBytes(actual_path);
    if (!file_content) {
      return false;
    }

    return drop_data.file_contents == file_content.value();
  }));
}

TEST_F(WebContentsViewMacTest, DragPromisedFileTo_DownloadURL) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  DropData drop_data;
  drop_data.download_metadata = DownloadUrlMetadata();
  drop_data.download_metadata->url = GURL("https://example.com/file.txt");
  drop_data.download_metadata->mime_type = "text/plain";

  base::FilePath target_path = temp_dir.GetPath().AppendASCII("file.txt");
  base::FilePath actual_path;

  // The overridden Mojo methods are private, so downcast to the base class to
  // work around that.
  remote_cocoa::mojom::WebContentsNSViewHost* host = view();
  bool result = host->DragPromisedFileTo(process()->GetID(),
                                         main_test_rfh()->GetDocumentToken(),
                                         target_path, drop_data, &actual_path);

  EXPECT_TRUE(result);
  EXPECT_EQ(target_path, actual_path);
}

class TestViewsHost final : public ui::ViewsHostableView::Host {
 public:
  explicit TestViewsHost(
      remote_cocoa::mojom::Application* application = nullptr)
      : application_(application) {}

  ui::Layer* GetUiLayer() const override { return nullptr; }
  remote_cocoa::mojom::Application* GetRemoteCocoaApplication() const override {
    return application_;
  }
  uint64_t GetNSViewId() const override { return 0; }
  void OnHostableViewDestroying() override {}

  base::ScopedClosureRunner CreateVideoCaptureLock() override {
    ++active_locks_;
    return base::ScopedClosureRunner(base::BindOnce(
        &TestViewsHost::DecrementLocks, weak_factory_.GetWeakPtr()));
  }

  int active_locks() const { return active_locks_; }

 private:
  void DecrementLocks() { --active_locks_; }

  // Optional remote Cocoa application returned by
  // `GetRemoteCocoaApplication()`.
  raw_ptr<remote_cocoa::mojom::Application> application_ = nullptr;
  int active_locks_ = 0;
  base::WeakPtrFactory<TestViewsHost> weak_factory_{this};
};

TEST_F(WebContentsViewMacTest, VideoCaptureLockLifecycleAndReparenting) {
  TestViewsHost window_a;
  TestViewsHost window_b;
  auto* mac_view = static_cast<WebContentsViewMac*>(contents()->GetView());

  auto start_capture = [&] {
    return contents()->IncrementCapturerCount(
        gfx::Size(), /*stay_hidden=*/false, /*stay_awake=*/false,
        /*is_activity=*/false);
  };

  // 1. Capturing when unattached to any host does not crash and holds 0 locks.
  base::ScopedClosureRunner capturer_1 = start_capture();
  EXPECT_EQ(window_a.active_locks(), 0);

  // 2. Pre-attachment capture: attaching to Window A while captured
  // automatically acquires the lock on Window A.
  mac_view->ViewsHostableAttach(&window_a);
  EXPECT_EQ(window_a.active_locks(), 1);

  // 3. Deduplication: adding a second concurrent capturer to the same
  // WebContents does not acquire redundant locks on Window A.
  base::ScopedClosureRunner capturer_2 = start_capture();
  EXPECT_EQ(window_a.active_locks(), 1);

  // 4. Partial release: releasing one of two capturers preserves the lock.
  capturer_1.RunAndReset();
  EXPECT_EQ(window_a.active_locks(), 1);

  // 5. Reparenting / Tab drag: dragging the captured tab from Window A to
  // Window B transfers the capture lock from Window A to Window B.
  mac_view->ViewsHostableDetach();
  EXPECT_EQ(window_a.active_locks(), 0);
  EXPECT_EQ(window_b.active_locks(), 0);

  mac_view->ViewsHostableAttach(&window_b);
  EXPECT_EQ(window_a.active_locks(), 0);
  EXPECT_EQ(window_b.active_locks(), 1);

  // 6. Full release: releasing the final capturer releases Window B's lock.
  capturer_2.RunAndReset();
  EXPECT_EQ(window_b.active_locks(), 0);

  // 7. Starting capture while attached to Window B acquires Window B's lock.
  base::ScopedClosureRunner capturer_3 = start_capture();
  EXPECT_EQ(window_b.active_locks(), 1);

  // 8. Detaching while captured releases Window B's lock.
  mac_view->ViewsHostableDetach();
  EXPECT_EQ(window_b.active_locks(), 0);
}

TEST_F(WebContentsViewMacTest, EndDragIgnoredWhenNoDragInitiated) {
  RecordingWebContentsDelegate delegate;
  contents()->SetDelegate(&delegate);
  view_host().EndDrag(NSDragOperationCopy, gfx::PointF(), gfx::PointF());
  EXPECT_EQ(delegate.drag_ended_count(), 0);

  [view()->drag_dest() setDropInProgressForTesting];
  view_host().EndDrag(NSDragOperationCopy, gfx::PointF(), gfx::PointF());
  frame_widget().FlushForTesting();
  EXPECT_EQ(delegate.drag_ended_count(), 0);
  EXPECT_TRUE(frame_widget().ended_points().empty());
  EXPECT_EQ(frame_widget().system_drag_ended_count(), 0);
  EXPECT_TRUE([view()->drag_dest() dropInProgressForTesting]);
  contents()->SetDelegate(nullptr);
}

class WebContentsViewMacDragStartTest;
WebContentsViewMacDragStartTest* g_active_drag_start_test = nullptr;

// Fixture testing `WebContentsViewMac`/`WebContentsViewCocoa` drag initiation.
class WebContentsViewMacDragStartTest : public WebContentsViewMacTest {
 public:
  // WebContentsViewMacTest:
  void SetUp() override {
    WebContentsViewMacTest::SetUp();
    contents()->SetDelegate(&drag_delegate_);
    fake_client().set_allow_drag(/*allow_drag=*/true);
    g_active_drag_start_test = this;
    drag_swizzler_ = std::make_unique<base::apple::ScopedObjCClassSwizzler>(
        [NSView class], @selector(beginDraggingSessionWithItems:event:source:),
        @selector(cr_test_beginDraggingSessionWithItems:event:source:));
    window_ = [[CocoaTestHelperWindow alloc] init];
    [window_ orderBack:nil];
    NSView* web_contents_view = view()->GetNativeView().GetNativeNSView();
    web_contents_view.frame = NSMakeRect(0, 0, 100, 100);
    [window_.contentView addSubview:web_contents_view];
    content_subview_ =
        [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 100, 100)];
    [web_contents_view addSubview:content_subview_];
    sibling_view_ = [[NSView alloc] initWithFrame:NSMakeRect(100, 0, 100, 100)];
    [window_.contentView addSubview:sibling_view_];
    ui::SetPressedMouseButtonsForTesting(/*buttons=*/0u);
    ui::SetMouseEventCountersForTesting(std::pair{1u, 1u});
    ui::ClearLeftMousePressForDrag();
  }

  void TearDown() override {
    EndSimulatedDraggingSession();
    ui::SetMouseEventCountersForTesting(/*counters=*/std::nullopt);
    ui::SetPressedMouseButtonsForTesting(/*buttons=*/std::nullopt);
    ui::ClearLeftMousePressForDrag();
    [content_subview_ removeFromSuperview];
    [sibling_view_ removeFromSuperview];
    [view()->GetNativeView().GetNativeNSView() removeFromSuperview];
    [window_ close];
    window_ = nil;
    drag_swizzler_.reset();
    g_active_drag_start_test = nullptr;
    contents()->SetDelegate(nullptr);
    WebContentsViewMacTest::TearDown();
  }

  // Records the swizzled drag start and returns a fake session unless nil.
  NSDraggingSession* OnBeginDraggingSession(id<NSDraggingSource> source) {
    ++session_count_;
    if (on_begin_dragging_session_) {
      std::move(on_begin_dragging_session_).Run();
    }
    if (return_nil_session_) {
      return nil;
    }
    last_dragging_source_ = source;
    last_dragging_session_ = (NSDraggingSession*)[[NSObject alloc] init];
    if (invoke_will_begin_synchronously_) {
      [source draggingSession:last_dragging_session_
             willBeginAtPoint:NSZeroPoint];
    }
    return last_dragging_session_;
  }

 protected:
  void PressLeftMouseOnWebContents() {
    ui::SetPressedMouseButtonsForTesting(/*buttons=*/1u << 0);
    ui::RecordLeftMousePressForDrag(content_subview_);
  }

  void EndSimulatedDraggingSession() {
    if (last_dragging_source_ && last_dragging_session_) {
      [last_dragging_source_ draggingSession:last_dragging_session_
                                endedAtPoint:NSZeroPoint
                                   operation:NSDragOperationNone];
      last_dragging_source_ = nil;
      last_dragging_session_ = nil;
    }
  }

  // Delegate counting `HandleDragEnded()` notifications on the WebContents.
  RecordingWebContentsDelegate drag_delegate_;
  // Window hosting `WebContentsViewCocoa` and `sibling_view_`.
  CocoaTestHelperWindow* __strong window_;
  // Subview of `WebContentsViewCocoa` standing in for
  // `RenderWidgetHostViewCocoa`.
  NSView* __strong content_subview_;
  // Sibling view standing in for browser chrome or another tab.
  NSView* __strong sibling_view_;
  // Swizzles `-beginDraggingSessionWithItems:event:source:`.
  std::unique_ptr<base::apple::ScopedObjCClassSwizzler> drag_swizzler_;
  // Total swizzled drag sessions attempted.
  int session_count_ = 0;
  // Returns `nil` from `OnBeginDraggingSession()` when true.
  bool return_nil_session_ = false;
  // Invokes `-draggingSession:willBeginAtPoint:` synchronously when true.
  bool invoke_will_begin_synchronously_ = true;
  // Optional callback invoked at the start of `OnBeginDraggingSession()`.
  base::OnceClosure on_begin_dragging_session_;
  // Active simulated dragging source and session, if any.
  id<NSDraggingSource> __strong last_dragging_source_;
  NSDraggingSession* __strong last_dragging_session_;
};

TEST_F(WebContentsViewMacDragStartTest,
       AbortsWhenBeginDraggingSessionReturnsNil) {
  PressLeftMouseOnWebContents();
  return_nil_session_ = true;
  StartSampleDrag();
  EXPECT_EQ(session_count_, 1);
  EXPECT_FALSE([view()->drag_dest() didInitiateDrag]);
  ASSERT_TRUE(WaitAndExpectAbortedDragEnded());
  EXPECT_EQ(drag_delegate_.drag_ended_count(), 0);

  PressLeftMouseOnWebContents();
  return_nil_session_ = false;
  StartSampleDrag();
  EXPECT_EQ(session_count_, 2);
  EXPECT_TRUE([view()->drag_dest() didInitiateDrag]);
}

TEST_F(WebContentsViewMacDragStartTest,
       AbortsWhenDragSessionInitiationDisallowedAndPreservesDrop) {
  PressLeftMouseOnWebContents();
  [view()->drag_dest() setDropInProgressForTesting];
  NSView* other_view = [[NSView alloc] initWithFrame:NSZeroRect];
  ui::SetDragSessionInProgress(other_view);
  StartSampleDrag();
  ui::SetDragSessionInProgress(nil);

  EXPECT_EQ(session_count_, 0);
  EXPECT_FALSE([view()->drag_dest() didInitiateDrag]);
  EXPECT_TRUE([view()->drag_dest() dropInProgressForTesting]);
  EXPECT_TRUE(WaitAndExpectAbortedDragEnded());
  EXPECT_EQ(drag_delegate_.drag_ended_count(), 0);
  StartSampleDrag();
  EXPECT_EQ(session_count_, 0);
}

TEST_F(WebContentsViewMacDragStartTest,
       AbortsWhenMouseCaptureAcquiredBeforeShimStartDrag) {
  PressLeftMouseOnWebContents();
  TestMouseCaptureDelegate capture_delegate(window_);
  std::unique_ptr<remote_cocoa::CocoaMouseCapture> capture;
  fake_client().set_on_policy_check(base::BindLambdaForTesting([&] {
    capture =
        std::make_unique<remote_cocoa::CocoaMouseCapture>(&capture_delegate);
  }));

  StartSampleDrag();
  EXPECT_EQ(session_count_, 0);
  EXPECT_FALSE([view()->drag_dest() didInitiateDrag]);
  EXPECT_TRUE(WaitAndExpectAbortedDragEnded());
  EXPECT_EQ(drag_delegate_.drag_ended_count(), 0);
  capture.reset();
}

TEST_F(WebContentsViewMacDragStartTest, StartsWhenWillBeginAtPointIsDeferred) {
  PressLeftMouseOnWebContents();
  invoke_will_begin_synchronously_ = false;
  StartSampleDrag();

  EXPECT_EQ(session_count_, 1);
  EXPECT_TRUE([view()->drag_dest() didInitiateDrag]);

  [last_dragging_source_ draggingSession:last_dragging_session_
                        willBeginAtPoint:NSZeroPoint];
  EXPECT_TRUE([view()->drag_dest() didInitiateDrag]);
  frame_widget().FlushForTesting();
  EXPECT_TRUE(frame_widget().ended_points().empty());
  EXPECT_EQ(frame_widget().system_drag_ended_count(), 0);
  EXPECT_EQ(drag_delegate_.drag_ended_count(), 0);
}

TEST_F(WebContentsViewMacDragStartTest, AbortsWhenNSViewHasNoHost) {
  PressLeftMouseOnWebContents();
  WebContentsViewCocoa* cocoa_view =
      base::apple::ObjCCastStrict<WebContentsViewCocoa>(
          view()->GetNativeView().GetNativeNSView());
  [cocoa_view setHost:nullptr];

  StartSampleDrag();
  EXPECT_EQ(session_count_, 0);
  EXPECT_FALSE([view()->drag_dest() didInitiateDrag]);
  EXPECT_TRUE(WaitAndExpectAbortedDragEnded());
  EXPECT_EQ(drag_delegate_.drag_ended_count(), 0);
}

TEST_F(WebContentsViewMacDragStartTest,
       AbortsWhenWindowMoveLoopActivatedBeforeShimStartDrag) {
  PressLeftMouseOnWebContents();
  std::optional<base::AutoReset<bool>> active_move_loop;
  fake_client().set_on_policy_check(base::BindLambdaForTesting([&] {
    active_move_loop.emplace(
        remote_cocoa::CocoaWindowMoveLoop::SetActiveForTesting(
            /*active=*/true));
  }));

  StartSampleDrag();
  EXPECT_EQ(session_count_, 0);
  EXPECT_FALSE([view()->drag_dest() didInitiateDrag]);
  EXPECT_TRUE(WaitAndExpectAbortedDragEnded());
  EXPECT_EQ(drag_delegate_.drag_ended_count(), 0);
  active_move_loop.reset();
}

TEST_F(WebContentsViewMacDragStartTest,
       RejectsReentrantStartDraggingWhileStartDragInFlight) {
  PressLeftMouseOnWebContents();
  bool saw_pending_reentrancy = false;
  on_begin_dragging_session_ = base::BindLambdaForTesting([&] {
    saw_pending_reentrancy = true;
    EXPECT_FALSE([view()->drag_dest() didInitiateDrag]);
    StartSampleDrag();
  });

  StartSampleDrag();
  EXPECT_TRUE(saw_pending_reentrancy);
  EXPECT_EQ(fake_client().call_count(), 1);
  EXPECT_EQ(session_count_, 1);
  EXPECT_TRUE([view()->drag_dest() didInitiateDrag]);
}

TEST_F(WebContentsViewMacDragStartTest,
       OnStartDragResultSurvivesDeferredCloseInvalidation) {
  PressLeftMouseOnWebContents();
  return_nil_session_ = true;
  on_begin_dragging_session_ = base::BindLambdaForTesting(
      [&] { EXPECT_TRUE(view()->CloseTabAfterEventTrackingIfNeeded()); });
  StartSampleDrag();
  EXPECT_EQ(session_count_, 1);
  EXPECT_FALSE([view()->drag_dest() didInitiateDrag]);
  ASSERT_TRUE(WaitAndExpectAbortedDragEnded());

  PressLeftMouseOnWebContents();
  return_nil_session_ = false;
  on_begin_dragging_session_ = base::BindLambdaForTesting(
      [&] { EXPECT_TRUE(view()->CloseTabAfterEventTrackingIfNeeded()); });
  StartSampleDrag();
  EXPECT_EQ(session_count_, 2);
  EXPECT_TRUE([view()->drag_dest() didInitiateDrag]);
}

TEST_F(WebContentsViewMacDragStartTest, RefusedByPolicyClearsPress) {
  PressLeftMouseOnWebContents();
  fake_client().set_allow_drag(/*allow_drag=*/false);
  StartSampleDrag();
  fake_client().set_allow_drag(/*allow_drag=*/true);
  StartSampleDrag();
  EXPECT_EQ(session_count_, 0);
}

TEST_F(WebContentsViewMacDragStartTest, RefusedByMouseCaptureClearsPress) {
  TestMouseCaptureDelegate capture_delegate(window_);
  auto capture =
      std::make_unique<remote_cocoa::CocoaMouseCapture>(&capture_delegate);
  PressLeftMouseOnWebContents();
  StartSampleDrag();
  capture.reset();
  StartSampleDrag();
  EXPECT_EQ(session_count_, 0);
}

TEST_F(WebContentsViewMacDragStartTest, RefusedWithoutPress) {
  StartSampleDrag();
  EXPECT_EQ(session_count_, 0);
  EXPECT_FALSE([view()->drag_dest() didInitiateDrag]);
  EXPECT_TRUE(WaitAndExpectAbortedDragEnded());
}

TEST_F(WebContentsViewMacDragStartTest, RefusedOnTouchSource) {
  StartSampleDrag(ui::mojom::DragEventSource::kTouch);
  EXPECT_EQ(session_count_, 0);
}

TEST_F(WebContentsViewMacDragStartTest, RefusedForSiblingPress) {
  ui::SetPressedMouseButtonsForTesting(/*buttons=*/1u << 0);
  ui::RecordLeftMousePressForDrag(sibling_view_);
  StartSampleDrag();
  EXPECT_EQ(session_count_, 0);
  EXPECT_TRUE(ui::ConsumeLeftMousePressForDrag(sibling_view_));
}

TEST_F(WebContentsViewMacDragStartTest, AllowedWithLeftPressAndConsumedOnce) {
  PressLeftMouseOnWebContents();
  StartSampleDrag();
  EXPECT_EQ(session_count_, 1);
  EndSimulatedDraggingSession();
  EXPECT_FALSE([view()->drag_dest() didInitiateDrag]);

  // Left button stays held, but the already-consumed press cannot start drag 2.
  StartSampleDrag();
  EXPECT_EQ(session_count_, 1);

  PressLeftMouseOnWebContents();
  StartSampleDrag();
  EXPECT_EQ(session_count_, 2);
}

TEST_F(WebContentsViewMacDragStartTest, RefusedAfterCancelDrag) {
  PressLeftMouseOnWebContents();
  view()->CancelDrag();
  StartSampleDrag();
  EXPECT_EQ(session_count_, 0);
}

// Fake out-of-process `WebContentsNSView` that holds `StartDrag` callbacks so
// tests can inspect browser state while the Mojo request is in flight.
class FakeWebContentsNSView : public remote_cocoa::mojom::WebContentsNSView {
 public:
  // Binds the associated host remote and view receiver from `Application`.
  void Bind(
      mojo::PendingAssociatedRemote<remote_cocoa::mojom::WebContentsNSViewHost>
          host,
      mojo::PendingAssociatedReceiver<remote_cocoa::mojom::WebContentsNSView>
          receiver) {
    host_.Bind(std::move(host));
    receiver_.Bind(std::move(receiver));
  }

  // remote_cocoa::mojom::WebContentsNSView:
  void SetParentNSView(uint64_t parent_ns_view_id) override {}
  void ResetParentNSView() override {}
  void SetBounds(const gfx::Rect& bounds_in_superview,
                 int32_t superview_height) override {}
  void SetVisible(bool visible) override {}
  void MakeFirstResponder() override {}
  void TakeFocus(bool reverse) override {}
  void StartDrag(content::ChildProcessId render_process_id,
                 const blink::DocumentToken& document_token,
                 const url::Origin& source_origin,
                 const content::DropData& drop_data,
                 uint32_t operation_mask,
                 const gfx::ImageSkia& image,
                 const gfx::Vector2d& image_offset,
                 bool is_privileged,
                 StartDragCallback callback) override {
    pending_start_drag_callback_ = std::move(callback);
  }
  void CancelDrag() override {}
  void Destroy() override {
    receiver_.reset();
    host_.reset();
    pending_start_drag_callback_.Reset();
  }

  bool has_pending_start_drag() const {
    return !pending_start_drag_callback_.is_null();
  }
  remote_cocoa::mojom::WebContentsNSViewHost* host() { return host_.get(); }

  // Replies to the pending `StartDrag()` Mojo request with `started`.
  void ReplyStartDrag(bool started) {
    ASSERT_TRUE(pending_start_drag_callback_);
    std::move(pending_start_drag_callback_).Run(started);
  }

 private:
  // Held `StartDrag()` reply callback awaiting test completion. Declared
  // before `receiver_` so the receiver closes before any uninvoked callback is
  // destroyed.
  StartDragCallback pending_start_drag_callback_;
  // Associated Mojo host remote back to `WebContentsViewMac`.
  mojo::AssociatedRemote<remote_cocoa::mojom::WebContentsNSViewHost> host_;
  // Associated Mojo receiver for `WebContentsNSView` calls.
  mojo::AssociatedReceiver<remote_cocoa::mojom::WebContentsNSView> receiver_{
      this};
};

// Fake `remote_cocoa::mojom::Application` binding `FakeWebContentsNSView`.
class FakeRemoteCocoaApplication : public remote_cocoa::mojom::Application {
 public:
  // remote_cocoa::mojom::Application:
  void CreateAlert(mojo::PendingReceiver<remote_cocoa::mojom::AlertBridge>
                       bridge_receiver) override {}
  void CreateNativeWidgetNSWindow(
      uint64_t bridge_id,
      mojo::PendingAssociatedReceiver<remote_cocoa::mojom::NativeWidgetNSWindow>
          bridge_receiver,
      mojo::PendingAssociatedRemote<
          remote_cocoa::mojom::NativeWidgetNSWindowHost> host,
      mojo::PendingAssociatedRemote<remote_cocoa::mojom::TextInputHost>
          text_input_host) override {}
  void CreateRenderWidgetHostNSView(
      uint64_t view_id,
      mojo::PendingAssociatedRemote<remote_cocoa::mojom::StubInterface> host,
      mojo::PendingAssociatedReceiver<remote_cocoa::mojom::StubInterface>
          view_receiver) override {}
  void CreateSystemMediaControlsBridge(
      mojo::PendingReceiver<system_media_controls::mojom::SystemMediaControls>
          receiver,
      mojo::PendingRemote<
          system_media_controls::mojom::SystemMediaControlsObserver> host)
      override {}
  void CreateWebContentsNSView(
      uint64_t view_id,
      mojo::PendingAssociatedRemote<remote_cocoa::mojom::StubInterface> host,
      mojo::PendingAssociatedReceiver<remote_cocoa::mojom::StubInterface>
          view_receiver) override {
    ns_view_.Bind(
        mojo::PendingAssociatedRemote<
            remote_cocoa::mojom::WebContentsNSViewHost>(host.PassHandle(),
                                                        /*version=*/0),
        mojo::PendingAssociatedReceiver<remote_cocoa::mojom::WebContentsNSView>(
            view_receiver.PassHandle()));
  }
  void ForwardCutCopyPaste(
      remote_cocoa::mojom::CutCopyPasteCommand command) override {}

  FakeWebContentsNSView& ns_view() { return ns_view_; }

 private:
  // Remote NSView bound when `CreateWebContentsNSView()` arrives.
  FakeWebContentsNSView ns_view_;
};

// Fixture exercising `WebContentsViewMac::StartDragging()` over
// `remote_ns_view_` (out-of-process PWA mode).
class WebContentsViewMacRemoteDragTest : public WebContentsViewMacTest {
 public:
  // WebContentsViewMacTest:
  void SetUp() override {
    WebContentsViewMacTest::SetUp();
    contents()->SetDelegate(&drag_delegate_);
    fake_client().set_allow_drag(/*allow_drag=*/true);
    app_receiver_.Bind(app_remote_.BindNewPipeAndPassReceiver());
    remote_views_host_ = std::make_unique<TestViewsHost>(app_remote_.get());
    view()->ViewsHostableAttach(remote_views_host_.get());
    attached_ = true;
  }

  void TearDown() override {
    DetachRemoteView();
    remote_views_host_.reset();
    app_remote_.reset();
    app_receiver_.reset();
    contents()->SetDelegate(nullptr);
    WebContentsViewMacTest::TearDown();
  }

  // Blocks until `FakeWebContentsNSView::StartDrag()` receives the request.
  [[nodiscard]] bool WaitForStartDrag() {
    return base::test::RunUntil(
        [&] { return fake_app_.ns_view().has_pending_start_drag(); });
  }

  // Detaches `view()` from `remote_views_host_` if still attached.
  void DetachRemoteView() {
    if (attached_) {
      view()->ViewsHostableDetach();
      attached_ = false;
    }
  }

  // Destroys the fake remote view and flushes the associated pipe so
  // `remote_ns_view_` observes the disconnect before returning.
  void DisconnectRemoteView() {
    app_remote_.FlushForTesting();
    remote_view().Destroy();
    app_remote_.FlushForTesting();
  }

  FakeWebContentsNSView& remote_view() { return fake_app_.ns_view(); }
  RecordingWebContentsDelegate& drag_delegate() { return drag_delegate_; }

 private:
  // Delegate counting `HandleDragEnded()` notifications on the WebContents.
  RecordingWebContentsDelegate drag_delegate_;
  // Fake remote app shim handling `CreateWebContentsNSView()`.
  FakeRemoteCocoaApplication fake_app_;
  // Mojo receiver and remote wiring `WebContentsViewMac` to `fake_app_`.
  mojo::Receiver<remote_cocoa::mojom::Application> app_receiver_{&fake_app_};
  mojo::Remote<remote_cocoa::mojom::Application> app_remote_;
  // Host adapter passed to `ViewsHostableAttach()`.
  std::unique_ptr<TestViewsHost> remote_views_host_;
  // True while `view()` is attached to `remote_views_host_`.
  bool attached_ = false;
};

TEST_F(WebContentsViewMacRemoteDragTest,
       DefersDragSecurityInfoUntilRemoteStartDragSucceeds) {
  StartSampleDrag();
  ASSERT_TRUE(WaitForStartDrag());
  EXPECT_FALSE([view()->drag_dest() didInitiateDrag]);

  // A reentrant drag request while `StartDrag` is in flight must be rejected.
  StartSampleDrag();
  EXPECT_EQ(fake_client().call_count(), 1);

  remote_view().ReplyStartDrag(/*started=*/true);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return [view()->drag_dest() didInitiateDrag]; }));

  remote_view().host()->EndDrag(NSDragOperationCopy, gfx::PointF(),
                                gfx::PointF());
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return drag_delegate().drag_ended_count() == 1; }));
  EXPECT_FALSE([view()->drag_dest() didInitiateDrag]);
}

TEST_F(WebContentsViewMacRemoteDragTest,
       RefusedRemoteStartDragLeavesSecurityInfoUntouchedAndSkipsDelegate) {
  StartSampleDrag();
  ASSERT_TRUE(WaitForStartDrag());
  EXPECT_FALSE([view()->drag_dest() didInitiateDrag]);

  remote_view().ReplyStartDrag(/*started=*/false);
  EXPECT_TRUE(WaitAndExpectAbortedDragEnded());
  EXPECT_FALSE([view()->drag_dest() didInitiateDrag]);
  EXPECT_EQ(drag_delegate().drag_ended_count(), 0);
}

TEST_F(WebContentsViewMacRemoteDragTest,
       DetachingRemoteViewAbortsPendingStartDrag) {
  StartSampleDrag();
  ASSERT_TRUE(WaitForStartDrag());
  EXPECT_FALSE([view()->drag_dest() didInitiateDrag]);

  DetachRemoteView();
  EXPECT_TRUE(WaitAndExpectAbortedDragEnded());
  EXPECT_FALSE([view()->drag_dest() didInitiateDrag]);
  EXPECT_EQ(drag_delegate().drag_ended_count(), 0);
}

TEST_F(WebContentsViewMacRemoteDragTest,
       RemoteDisconnectAbortsPendingStartDrag) {
  StartSampleDrag();
  ASSERT_TRUE(WaitForStartDrag());
  EXPECT_FALSE([view()->drag_dest() didInitiateDrag]);

  remote_view().Destroy();
  EXPECT_TRUE(WaitAndExpectAbortedDragEnded());
  EXPECT_FALSE([view()->drag_dest() didInitiateDrag]);
  EXPECT_EQ(drag_delegate().drag_ended_count(), 0);
}

TEST_F(WebContentsViewMacRemoteDragTest,
       StartDraggingAfterRemoteDisconnectAbortsPendingDrag) {
  DisconnectRemoteView();

  StartSampleDrag();
  EXPECT_TRUE(WaitAndExpectAbortedDragEnded());
  EXPECT_FALSE([view()->drag_dest() didInitiateDrag]);
  EXPECT_EQ(drag_delegate().drag_ended_count(), 0);
}

class RecordingWebContentsNSViewHost
    : public remote_cocoa::mojom::WebContentsNSViewHostInterceptorForTesting {
 public:
  // remote_cocoa::mojom::WebContentsNSViewHostInterceptorForTesting:
  WebContentsNSViewHost* GetForwardingInterface() override { NOTREACHED(); }

  // remote_cocoa::mojom::WebContentsNSViewHost:
  bool PerformDragOperation(
      remote_cocoa::mojom::DraggingInfoPtr dragging_info,
      const std::vector<remote_cocoa::FilePathWithAccessGrant>&
          file_access_grants,
      bool* out_result) override {
    last_grants_ = file_access_grants;
    *out_result = true;
    return true;
  }

  void PerformDragOperation(
      remote_cocoa::mojom::DraggingInfoPtr dragging_info,
      const std::vector<remote_cocoa::FilePathWithAccessGrant>&
          file_access_grants,
      PerformDragOperationCallback callback) override {
    NOTREACHED();
  }

  const std::vector<remote_cocoa::FilePathWithAccessGrant>& last_grants()
      const {
    return last_grants_;
  }

 private:
  std::vector<remote_cocoa::FilePathWithAccessGrant> last_grants_;
};

TEST(WebContentsViewCocoaDropTest,
     PerformDragOperationSendsAccessGrantsOnlyWhenRemote) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath dropped_file = temp_dir.GetPath().Append("dropped.txt");
  const base::FilePath missing_file = temp_dir.GetPath().Append("missing.txt");
  ASSERT_TRUE(base::WriteFile(dropped_file, "payload"));

  auto pboard = base::MakeRefCounted<ui::UniquePasteboard>();
  [pboard->get() writeObjects:@[
    base::apple::FilePathToNSURL(dropped_file),
    base::apple::FilePathToNSURL(missing_file),
  ]];

  FakeDraggingInfoForDropTest* drag_info =
      [[FakeDraggingInfoForDropTest alloc] init];
  drag_info.draggingPasteboard = pboard->get();

  RecordingWebContentsNSViewHost host;
  WebContentsViewCocoa* cocoa_view =
      [[WebContentsViewCocoa alloc] initWithViewsHostableView:nullptr];
  [cocoa_view setHost:&host];

  // In-process (default): no access grants created or sent.
  EXPECT_TRUE([cocoa_view
      performDragOperation:static_cast<id<NSDraggingInfo>>(drag_info)]);
  EXPECT_TRUE(host.last_grants().empty());

  // Out-of-process app shim: access grant attached only for existing files
  // (nonexistent paths with empty grant data are skipped).
  base::AutoReset<bool> scoped_app_shim =
      remote_cocoa::ApplicationBridge::SetIsOutOfProcessAppShimForTesting(
          /*is_out_of_process=*/true);
  EXPECT_TRUE([cocoa_view
      performDragOperation:static_cast<id<NSDraggingInfo>>(drag_info)]);
  ASSERT_EQ(host.last_grants().size(), 1u);
  EXPECT_EQ(host.last_grants()[0].path_without_acquiring_access(),
            dropped_file);
  EXPECT_TRUE(host.last_grants()[0].has_access_grant());

  [cocoa_view setHost:nullptr];
}

TEST_F(WebContentsViewMacTest, PerformDragOperationAcquiresFileGrants) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath dropped_file = temp_dir.GetPath().Append("dropped.txt");
  ASSERT_TRUE(base::WriteFile(dropped_file, "payload"));

  std::vector<base::FilePath> acquired_paths;
  remote_cocoa::FilePathWithAccessGrant::SetAcquireAccessCallbackForTesting(
      base::BindLambdaForTesting(
          [&](const base::FilePath& path) { acquired_paths.push_back(path); }));
  base::ScopedClosureRunner clear_callback(base::BindOnce([] {
    remote_cocoa::FilePathWithAccessGrant::SetAcquireAccessCallbackForTesting(
        {});
  }));

  const auto grants =
      remote_cocoa::CreateFilePathsWithAccessGrants({dropped_file});

  remote_cocoa::mojom::WebContentsNSViewHost* host = view();

  bool result = false;
  host->PerformDragOperation(remote_cocoa::mojom::DraggingInfo::New(), grants,
                             &result);
  EXPECT_EQ(acquired_paths, std::vector<base::FilePath>({dropped_file}));

  // Ignored input events do not acquire file grants.
  acquired_paths.clear();
  auto ignore_input = static_cast<WebContentsImpl*>(contents())
                          ->IgnoreInputEvents(std::nullopt);
  host->PerformDragOperation(remote_cocoa::mojom::DraggingInfo::New(), grants,
                             &result);
  EXPECT_TRUE(acquired_paths.empty());
}

}  // namespace
}  // namespace content

@implementation NSView (WebContentsViewMacDragStartTestDonor)
- (NSDraggingSession*)
    cr_test_beginDraggingSessionWithItems:(NSArray<NSDraggingItem*>*)items
                                    event:(NSEvent*)event
                                   source:(id<NSDraggingSource>)source {
  return content::g_active_drag_start_test->OnBeginDraggingSession(source);
}
@end
