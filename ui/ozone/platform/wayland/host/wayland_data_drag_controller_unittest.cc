// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/wayland/host/wayland_data_drag_controller.h"

#include <linux/input.h>
#include <wayland-server.h>

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/files/file_util.h"
#include "base/files/scoped_file.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/pickle.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/deferred_sequenced_task_runner.h"
#include "base/task/task_runner.h"
#include "base/task/thread_pool.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/bind.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/clipboard/clipboard_constants.h"
#include "ui/base/clipboard/clipboard_format_type.h"
#include "ui/base/clipboard/file_info.h"
#include "ui/base/cursor/cursor.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom.h"
#include "ui/base/dragdrop/os_exchange_data.h"
#include "ui/base/dragdrop/os_exchange_data_provider_factory.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/ozone/platform/wayland/host/wayland_connection.h"
#include "ui/ozone/platform/wayland/host/wayland_cursor_position.h"
#include "ui/ozone/platform/wayland/host/wayland_data_device.h"
#include "ui/ozone/platform/wayland/host/wayland_data_device_manager.h"
#include "ui/ozone/platform/wayland/host/wayland_data_offer.h"
#include "ui/ozone/platform/wayland/host/wayland_data_source.h"
#include "ui/ozone/platform/wayland/host/wayland_event_source.h"
#include "ui/ozone/platform/wayland/host/wayland_serial_tracker.h"
#include "ui/ozone/platform/wayland/host/wayland_toplevel_window.h"
#include "ui/ozone/platform/wayland/host/wayland_window.h"
#include "ui/ozone/platform/wayland/host/wayland_window_drag_controller.h"
#include "ui/ozone/platform/wayland/test/mock_pointer.h"
#include "ui/ozone/platform/wayland/test/mock_surface.h"
#include "ui/ozone/platform/wayland/test/scoped_wl_array.h"
#include "ui/ozone/platform/wayland/test/test_data_device.h"
#include "ui/ozone/platform/wayland/test/test_data_device_manager.h"
#include "ui/ozone/platform/wayland/test/test_data_offer.h"
#include "ui/ozone/platform/wayland/test/test_data_source.h"
#include "ui/ozone/platform/wayland/test/test_keyboard.h"
#include "ui/ozone/platform/wayland/test/test_wayland_server_thread.h"
#include "ui/ozone/platform/wayland/test/wayland_drag_drop_test.h"
#include "ui/ozone/platform/wayland/test/wayland_test.h"
#include "ui/ozone/public/platform_clipboard.h"
#include "ui/platform_window/platform_window_init_properties.h"
#include "ui/platform_window/wm/wm_drag_handler.h"
#include "ui/platform_window/wm/wm_drop_handler.h"
#include "url/gurl.h"

using ::testing::_;
using ::testing::AtMost;
using ::testing::Eq;
using ::testing::Mock;
using ::testing::Values;
using ui::mojom::DragEventSource;
using ui::mojom::DragOperation;

namespace ui {
namespace {

constexpr char kSampleTextForDragAndDrop[] =
    "This is a sample text for drag-and-drop.";
constexpr char16_t kSampleTextForDragAndDrop16[] =
    u"This is a sample text for drag-and-drop.";

constexpr FilenameToURLPolicy kFilenameToURLPolicy =
    FilenameToURLPolicy::CONVERT_FILENAMES;

template <typename StringType>
PlatformClipboard::Data ToClipboardData(const StringType& data_string) {
  return base::MakeRefCounted<base::RefCountedBytes>(
      base::as_byte_span(data_string));
}

}  // namespace

class MockDropHandler : public WmDropHandler {
 public:
  MockDropHandler() = default;
  ~MockDropHandler() override = default;

  MOCK_METHOD3(OnDragEnter,
               void(const gfx::PointF& point, int operation, int modifiers));
  MOCK_METHOD0(MockOnDragDataAvailable, void());
  MOCK_METHOD3(MockDragMotion,
               void(const gfx::PointF& point, int operation, int modifiers));
  MOCK_METHOD0(MockOnDragDrop, void());
  MOCK_METHOD0(OnDragLeave, void());

  void SetOnDropClosure(base::RepeatingClosure closure) {
    on_drop_closure_ = closure;
  }

  void SetPreferredOperations(int preferred_operations) {
    preferred_operations_ = preferred_operations;
  }

  OSExchangeData* dropped_data() { return dropped_data_.get(); }

  int available_operations() const { return available_operations_; }

 protected:
  void OnDragDataAvailable(std::unique_ptr<ui::OSExchangeData> data) override {
    dropped_data_ = std::move(data);
    MockOnDragDataAvailable();
  }
  void OnDragDrop(int modifiers) override {
    MockOnDragDrop();
    if (on_drop_closure_) {
      on_drop_closure_.Run();
      on_drop_closure_.Reset();
    }
  }

  int OnDragMotion(const gfx::PointF& point,
                   int operation,
                   int modifiers) override {
    available_operations_ = operation;
    MockDragMotion(point, operation, modifiers);
    return preferred_operations_;
  }

 private:
  base::RepeatingClosure on_drop_closure_;

  std::unique_ptr<OSExchangeData> dropped_data_;
  int preferred_operations_ = ui::DragDropTypes::DRAG_COPY;
  int available_operations_ = ui::DragDropTypes::DRAG_NONE;
};

class WaylandDataDragControllerTest : public WaylandDragDropTest {
 public:
  WaylandDataDragControllerTest() = default;
  ~WaylandDataDragControllerTest() override = default;

  void SetUp() override {
    WaylandDragDropTest::SetUp();

    // Set output dimensions at some offset.
    PostToServerAndWait([](wl::TestWaylandServerThread* server) {
      auto* output = server->output();
      output->SetPhysicalAndLogicalBounds({20, 30, 1200, 900});
      output->Flush();
    });

    drop_handler_ = std::make_unique<MockDropHandler>();
    SetWmDropHandler(window_.get(), drop_handler_.get());
  }

  WaylandDataDragController* drag_controller() const {
    return connection_->data_drag_controller();
  }

  WaylandDataDragController::State drag_controller_state() const {
    return connection_->data_drag_controller()->state_;
  }

  WaylandDataDevice* data_device() const {
    return connection_->data_device_manager()->GetDevice();
  }

  WaylandDataOffer* data_offer() const {
    return drag_controller()->data_offer_.get();
  }

  uint32_t drag_icon_surface_id() const {
    CHECK(drag_controller()->icon_surface_);
    return drag_controller()->icon_surface_->get_surface_id();
  }

  MockDropHandler* drop_handler() { return drop_handler_.get(); }

  WaylandConnection* connection() { return connection_.get(); }

  WaylandWindow* window() { return window_.get(); }

  std::u16string sample_text_for_dnd() const {
    return kSampleTextForDragAndDrop16;
  }

  void RunMouseDragWithSampleData(WaylandWindow* origin_window,
                                  int operations) {
    ASSERT_TRUE(origin_window);
    OSExchangeData os_exchange_data;
    os_exchange_data.SetString(sample_text_for_dnd());
    EXPECT_CALL(drag_started_callback_, Run()).Times(1);
    origin_window->StartDrag(
        os_exchange_data, operations, DragEventSource::kMouse,
        /*touch_id=*/std::nullopt, /*cursor=*/{},
        /*can_grab_pointer=*/true, drag_started_callback_.Get(),
        drag_finished_callback_.Get(),
        /*loation delegate=*/nullptr);
  }

  void RunTouchDragWithSampleData(WaylandWindow* origin_window,
                                  int operations) {
    ASSERT_TRUE(origin_window);
    OSExchangeData os_exchange_data;
    os_exchange_data.SetString(sample_text_for_dnd());
    EXPECT_CALL(drag_started_callback_, Run()).Times(1);
    origin_window->StartDrag(
        os_exchange_data, operations, DragEventSource::kTouch,
        /*touch_id=*/std::nullopt, /*cursor=*/{},
        /*can_grab_pointer=*/true, drag_started_callback_.Get(),
        drag_finished_callback_.Get(),
        /*loation delegate=*/nullptr);
  }

  std::unique_ptr<WaylandWindow> CreateTestWindow(
      PlatformWindowType type,
      const gfx::Size& size,
      MockPlatformWindowDelegate* delegate,
      gfx::AcceleratedWidget context) {
    CHECK(delegate);
    PlatformWindowInitProperties properties{gfx::Rect(size)};
    properties.type = type;
    properties.parent_widget = context;
    EXPECT_CALL(*delegate, OnAcceleratedWidgetAvailable(_)).Times(1);
    auto window = WaylandWindow::Create(delegate, connection_.get(),
                                        std::move(properties));
    SetWmDropHandler(window.get(), drop_handler_.get());
    EXPECT_NE(gfx::kNullAcceleratedWidget, window->GetWidget());
    return window;
  }

  void ScheduleDragCancel() {
    ScheduleTestTask(base::BindOnce(
        [](WaylandDataDragControllerTest* self) {
          // DnD handlers expect DragLeave to be sent before DragFinished when
          // drag sessions end up with no data fetching (cancelled). Otherwise,
          // it might lead to issues like https://crbug.com/1109324.
          EXPECT_CALL(*self->drop_handler(), OnDragLeave).Times(1);
          // If DnD was cancelled, or data was dropped where it was not
          // accepted, the operation result must be None (0).
          // Regression test for https://crbug.com/1136751.
          EXPECT_CALL(self->drag_finished_callback_, Run(DragOperation::kNone))
              .Times(1);
          self->SendDndCancelled();
        },
        base::Unretained(this)));
  }

  void ScheduleDataDeviceAction(uint32_t action) {
    ScheduleTestTask(base::BindLambdaForTesting(
        [this, action]() { SendDndAction(action); }));
  }

  void FocusAndPressLeftPointerButton(WaylandWindow* window,
                                      MockPlatformWindowDelegate* delegate) {
    SendPointerEnter(window, delegate);
    SendPointerButton(window, delegate, BTN_LEFT, /*pressed=*/true);
  }

  MockPlatformWindowDelegate* delegate() { return &delegate_; }

 protected:
  void SendMotionEvent(const gfx::Point& motion_point) {
    int64_t time =
        (EventTimeForNow() - base::TimeTicks()).InMilliseconds() & UINT32_MAX;

    PostToServerAndWait(
        [motion_point, time](wl::TestWaylandServerThread* server) {
          auto* data_device = server->data_device_manager()->data_device();
          ASSERT_TRUE(data_device);
          data_device->OnMotion(time, wl_fixed_from_int(motion_point.x()),
                                wl_fixed_from_int(motion_point.y()));
        });
  }

  // Ensure the requests/events are flushed and posted tasks get processed.
  // WaylandDataDragController uses base::ThreadPool to fetch drag data offered
  // in incoming sessions, so the pool must be explicitly flushed as well.
  void WaitForDragDropTasks() {
    base::ThreadPoolInstance::Get()->FlushForTesting();
    base::RunLoop().RunUntilIdle();
  }

  // Wraps `data_fetch_task_runner_` in a `base::DeferredSequencedTaskRunner`
  // that stays unstarted until the returned runner is run or destroyed. This
  // keeps incoming sessions in `State::kFetching` deterministically without
  // blocking a ThreadPool worker.
  [[nodiscard]] base::ScopedClosureRunner DeferDataFetching() {
    auto target_runner = base::ThreadPool::CreateSequencedTaskRunner(
        {base::TaskPriority::USER_VISIBLE, base::MayBlock()});
    auto deferred_runner =
        base::MakeRefCounted<base::DeferredSequencedTaskRunner>(
            std::move(target_runner));
    drag_controller()->data_fetch_task_runner_ = deferred_runner;
    return base::ScopedClosureRunner(base::BindOnce(
        &base::DeferredSequencedTaskRunner::Start, std::move(deferred_runner)));
  }

  std::unique_ptr<MockDropHandler> drop_handler_;
  base::MockOnceClosure drag_started_callback_;
  base::MockCallback<ui::WmDragHandler::DragFinishedCallback>
      drag_finished_callback_;
};

TEST_P(WaylandDataDragControllerTest, StartDrag) {
  FocusAndPressLeftPointerButton(window_.get(), &delegate_);

  // Post test task to be performed asynchronously once the dnd-related protocol
  // objects are ready.
  ScheduleTestTask(base::BindLambdaForTesting([&]() {
    // Now the server can read the data and give it to our callback.
    ReadAndCheckData(kMimeTypeUtf8PlainText,
                     base::byte_span_from_cstring(kSampleTextForDragAndDrop));

    SendDndCancelled();
  }));

  RunMouseDragWithSampleData(
      window_.get(), DragDropTypes::DRAG_COPY | DragDropTypes::DRAG_MOVE);

  // Ensure drag delegate it properly reset when the drag loop quits.
  EXPECT_FALSE(data_device()->drag_delegate_);
}

TEST_P(WaylandDataDragControllerTest, StartDragWithWrongMimeType) {
  FocusAndPressLeftPointerButton(window_.get(), &delegate_);

  // The client starts dragging offering data with |kMimeTypeHtml|
  OSExchangeData os_exchange_data;
  os_exchange_data.SetHtml(sample_text_for_dnd(), {});
  int operations = DragDropTypes::DRAG_COPY | DragDropTypes::DRAG_MOVE;
  drag_controller()->StartSession(os_exchange_data, operations,
                                  DragEventSource::kMouse, window());

  // The server should get an empty data buffer in ReadData callback when trying
  // to read it with a different mime type.
  ReadAndCheckData(kMimeTypePlainText, {});
}

// Regression test for https://crbug.com/589214126: requesting an offered
// pickled format must not deliver the text representation.
TEST_P(WaylandDataDragControllerTest, StartDragAndRequestPickledMimeType) {
  FocusAndPressLeftPointerButton(window_.get(), &delegate_);

  constexpr char kPickledMimeType[] = "chromium/x-bookmark-entries";
  OSExchangeData os_exchange_data;
  os_exchange_data.SetString(sample_text_for_dnd());
  os_exchange_data.SetPickledData(
      ClipboardFormatType::CustomPlatformType(kPickledMimeType), {});
  drag_controller()->StartSession(os_exchange_data, DragDropTypes::DRAG_COPY,
                                  DragEventSource::kMouse, window());

  ReadAndCheckData(kPickledMimeType, {});
}

TEST_P(WaylandDataDragControllerTest, StartDragWithLink) {
  FocusAndPressLeftPointerButton(window_.get(), &delegate_);

  // The client starts dragging offering link data
  OSExchangeData os_exchange_data;
  os_exchange_data.SetURL(GURL("www.abc.com"), u"ABC");
  int operations = DragDropTypes::DRAG_LINK;
  drag_controller()->StartSession(os_exchange_data, operations,
                                  DragEventSource::kMouse, window());

  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    auto* data_source = server->data_device_manager()->data_source();
    EXPECT_TRUE(data_source->actions() &
                WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);
  });
}

// Ensures data drag controller properly offers dragged data with custom
// formats. Regression test for a bunch of bugs, such as:
//  - https://crbug.com/1236708
//  - https://crbug.com/1207607
//  - https://crbug.com/1247063
TEST_P(WaylandDataDragControllerTest, StartDragWithCustomFormats) {
  FocusAndPressLeftPointerButton(window_.get(), &delegate_);
  OSExchangeData data(OSExchangeDataProviderFactory::CreateProvider());
  ClipboardFormatType kCustomFormats[] = {
      ClipboardFormatType::DataTransferCustomType(),
      ClipboardFormatType::CustomPlatformType("chromium/x-bookmark-entries"),
      ClipboardFormatType::CustomPlatformType("xyz/arbitrary-custom-type")};
  for (auto format : kCustomFormats) {
    data.SetPickledData(format, {});
  }

  // The client starts dragging offering pickled data with custom formats.
  drag_controller()->StartSession(data, DragDropTypes::DRAG_MOVE,
                                  DragEventSource::kMouse, window());

  PostToServerAndWait([kCustomFormats](wl::TestWaylandServerThread* server) {
    auto* data_source = server->data_device_manager()->data_source();
    ASSERT_TRUE(data_source);
    auto mime_types = data_source->mime_types();
    EXPECT_EQ(3u, mime_types.size());
    for (auto format : kCustomFormats) {
      EXPECT_TRUE(std::ranges::contains(mime_types, format.GetName()))
          << "Format '" << format.GetName() << "' should be offered.";
    }
  });
}

TEST_P(WaylandDataDragControllerTest, StartDragWithFileContents) {
  FocusAndPressLeftPointerButton(window_.get(), &delegate_);

  // The client starts dragging offering text mime type.
  OSExchangeData os_exchange_data;
  os_exchange_data.SetFileContents(
      base::FilePath(FILE_PATH_LITERAL("t\\est\".jpg")),
      base::byte_span_from_cstring(kSampleTextForDragAndDrop));
  int operations = DragDropTypes::DRAG_COPY | DragDropTypes::DRAG_MOVE;
  drag_controller()->StartSession(os_exchange_data, operations,
                                  DragEventSource::kMouse, window());

  constexpr char kText[] = "application/octet-stream;name=\"t\\\\est\\\".jpg\"";
  ReadAndCheckData(kText,
                   base::byte_span_from_cstring(kSampleTextForDragAndDrop));
  PostToServerAndWait([kText](wl::TestWaylandServerThread* server) {
    auto* source = server->data_device_manager()->data_source();
    ASSERT_TRUE(source);
    EXPECT_EQ(1u, source->mime_types().size());
    EXPECT_EQ(kText, source->mime_types().front());
  });
}

TEST_P(WaylandDataDragControllerTest, StartDragWithEmptyMimeTypeList) {
  FocusAndPressLeftPointerButton(window_.get(), &delegate_);

  OSExchangeData os_exchange_data;
  bool started = drag_controller()->StartSession(
      os_exchange_data, DragDropTypes::DRAG_MOVE, DragEventSource::kMouse,
      window());
  ASSERT_TRUE(started);

  PostToServerAndWait([kExpectedMimeType = "chromium/x-empty-drag-data"](
                          wl::TestWaylandServerThread* server) {
    auto* server_data_source = server->data_device_manager()->data_source();
    ASSERT_TRUE(server_data_source);

    EXPECT_EQ(server_data_source->mime_types().size(), 1u);
    EXPECT_EQ(server_data_source->mime_types().back(), kExpectedMimeType);

    server_data_source->OnCancelled();
  });
}

// Cancels a DnD session that we initiated while the cursor is over our window.
TEST_P(WaylandDataDragControllerTest, CancelOutgoingDrag) {
  FocusAndPressLeftPointerButton(window_.get(), &delegate_);

  // Cancel the session once it's been fully initiated. Note that cancelling the
  // session in OnDragEnter() would be too early, because when it's called we
  // haven't finished our setup yet.
  EXPECT_CALL(*drop_handler_, MockOnDragDataAvailable()).WillOnce([&]() {
    drag_controller()->CancelSession();
  });

  RunMouseDragWithSampleData(
      window_.get(), DragDropTypes::DRAG_COPY | DragDropTypes::DRAG_MOVE);
}

// Cancels a DnD session that we initiated while the cursor is outside of our
// window.
TEST_P(WaylandDataDragControllerTest, CancelOutgoingDragOutsideWindow) {
  FocusAndPressLeftPointerButton(window_.get(), &delegate_);

  // Wait for the session to be fully initiated, then send wl_data_device.leave.
  EXPECT_CALL(*drop_handler_, MockOnDragDataAvailable()).WillOnce([&]() {
    SendDndLeave();
  });

  EXPECT_CALL(*drop_handler_, OnDragLeave())
      // First call happens due to our SendDndLeave() call above, second call
      // because OnDragLeave() is always called for unsuccessful DnD sessions
      // (see the comment in WaylandDataDragController::Reset()).
      .Times(2)
      .WillOnce([&]() { drag_controller()->CancelSession(); })
      // Silences an extremely verbose GTest warning.
      .WillOnce(::testing::Return());

  RunMouseDragWithSampleData(
      window_.get(), DragDropTypes::DRAG_COPY | DragDropTypes::DRAG_MOVE);
}

// Cancels an incoming DnD session on the client-side.
// Regression test for https://crbug.com/336706549.
TEST_P(WaylandDataDragControllerTest, CancelIncomingDrag) {
  ASSERT_TRUE(window_);

  EXPECT_CALL(*drop_handler_, OnDragEnter(_, _, _)).Times(1);
  EXPECT_CALL(*drop_handler_, MockDragMotion(_, _, _)).Times(1);
  EXPECT_CALL(*drop_handler_, OnDragLeave()).Times(1);

  gfx::Point pointer_location = {10, 10};
  PostToServerAndWait([&](wl::TestWaylandServerThread* server) {
    const auto data = ToClipboardData(std::string(kSampleTextForDragAndDrop));
    auto* data_device = server->data_device_manager()->data_device();
    auto* data_offer = data_device->CreateAndSendDataOffer();
    data_offer->OnOffer(
        kMimeTypePlainText,
        ToClipboardData(std::string(kSampleTextForDragAndDrop)));

    const uint32_t surface_id = window_->root_surface()->get_surface_id();
    auto* surface = server->GetObject<wl::MockSurface>(surface_id);
    data_device->OnEnter(server->GetNextSerial(), surface->resource(),
                         wl_fixed_from_int(pointer_location.x()),
                         wl_fixed_from_int(pointer_location.y()), data_offer);
  });
  WaitForDragDropTasks();

  EXPECT_EQ(drag_controller(), data_device()->drag_delegate_);
  EXPECT_NE(drag_controller_state(), WaylandDataDragController::State::kIdle);

  drag_controller()->CancelSession();

  EXPECT_EQ(drag_controller_state(), WaylandDataDragController::State::kIdle);
  EXPECT_FALSE(data_device()->drag_delegate_);
  Mock::VerifyAndClearExpectations(drop_handler_.get());

  // We shouldn't be propagating drag events after cancelling the session.
  EXPECT_CALL(*drop_handler_, OnDragEnter(_, _, _)).Times(0);
  EXPECT_CALL(*drop_handler_, MockDragMotion(_, _, _)).Times(0);
  EXPECT_CALL(*drop_handler_, OnDragLeave()).Times(0);

  pointer_location += gfx::Vector2d(10, 10);
  PostToServerAndWait([&](wl::TestWaylandServerThread* server) {
    server->data_device_manager()->data_device()->OnMotion(
        server->GetNextTime(), wl_fixed_from_int(pointer_location.x()),
        wl_fixed_from_int(pointer_location.y()));
  });
  SendDndLeave();
}

MATCHER_P(PointFNear, n, "") {
  return arg.IsWithinDistance(n, 0.01f);
}

// Tests that if the compositor sends wl_data_source.dnd_drop_performed with
// DND_ACTION_NONE, the drag controller treats it as a cancelled operation by
// calling OnDragLeave, and can still handle a subsequent
// wl_data_source.cancelled event gracefully. Regression test for
// https://crbug.com/447037092.
TEST_P(WaylandDataDragControllerTest,
       DndDropPerformedWithNoneActionThenCancelled) {
  FocusAndPressLeftPointerButton(window_.get(), &delegate_);

  // Post test task to be performed asynchronously once the dnd-related protocol
  // objects are ready.
  ScheduleTestTask(base::BindLambdaForTesting([&]() {
    // Now the server can read the data and give it to our callback.
    ReadAndCheckData(kMimeTypeUtf8PlainText,
                     base::byte_span_from_cstring(kSampleTextForDragAndDrop));

    EXPECT_CALL(*drop_handler_, OnDragLeave()).Times(1);
    SendDndDropPerformed();

    // Emulate server sending an wl_data_source::cancelled event so the drag
    // loop is finished.
    EXPECT_CALL(*drop_handler_, OnDragLeave()).Times(0);
    SendDndCancelled();
  }));

  RunMouseDragWithSampleData(window_.get(), DragDropTypes::DRAG_NONE);

  // Ensure drag delegate it properly reset when the drag loop quits.
  EXPECT_FALSE(data_device()->drag_delegate_);
}

TEST_P(WaylandDataDragControllerTest, ReceiveDrag) {
  const uint32_t surface_id = window_->root_surface()->get_surface_id();

  // Consume the move event from pointer enter.
  EXPECT_CALL(*drop_handler_,
              MockDragMotion(PointFNear(gfx::PointF(10, 10)), _, _));

  PostToServerAndWait([surface_id,
                       mime_type_text = std::string(kMimeTypePlainText),
                       sample_text = std::string(kSampleTextForDragAndDrop)](
                          wl::TestWaylandServerThread* server) {
    // HiDPI
    server->output()->SetScale(2);
    server->output()->Flush();

    // Place the window onto the output.
    wl::MockSurface* surface = server->GetObject<wl::MockSurface>(surface_id);
    wl_surface_send_enter(surface->resource(), server->output()->resource());

    auto* data_device = server->data_device_manager()->data_device();
    auto* data_offer = data_device->CreateAndSendDataOffer();
    data_offer->OnOffer(mime_type_text, ToClipboardData(sample_text));

    gfx::Point entered_point(10, 10);
    // The server sends an enter event.
    data_device->OnEnter(server->GetNextSerial(), surface->resource(),
                         wl_fixed_from_int(entered_point.x()),
                         wl_fixed_from_int(entered_point.y()), data_offer);
  });
  WaitForDragDropTasks();

  ASSERT_EQ(drag_controller(), data_device()->drag_delegate_);

  EXPECT_TRUE(drop_handler_->dropped_data()->HasString());
  std::optional<std::u16string> result =
      drop_handler_->dropped_data()->GetString();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(kSampleTextForDragAndDrop16, result.value());

  // In 2x window scale, we expect received coordinates still be in DIP.
  EXPECT_CALL(*drop_handler_,
              MockDragMotion(PointFNear(gfx::PointF(30, 30)), _, _));

  // The server sends an motion event in DP.
  SendMotionEvent(gfx::Point(30, 30));

  SendDndLeave();
  ASSERT_FALSE(data_device()->drag_delegate_);
}

// Emulating an incoming DnD session, ensures that data drag controller
// fetches all the data for the mime-types offered by the source client.
TEST_P(WaylandDataDragControllerTest, DropSeveralMimeTypes) {
  const uint32_t surface_id = window_->root_surface()->get_surface_id();

  // As data for each offered mime-type is asynchronously read (eg: using
  // wl_display.sync callbacks, etc), a nested run loop is used to ensure
  // it is reliably done. Furthermore, WmDropHandler::OnDragEnter() is expected
  // to be called only once the data is fully fetched, so it's used here as
  // condition to quit the loop and verify the expectations, otherwise some
  // flakiness may be observed, see https://crbug.com/1395127.
  base::RunLoop loop;
  EXPECT_CALL(*drop_handler_, MockOnDragDataAvailable()).WillOnce([&loop]() {
    loop.Quit();
  });
  EXPECT_CALL(*drop_handler_, OnDragEnter(_, _, _)).Times(1);
  PostToServerAndWait([surface_id](wl::TestWaylandServerThread* server) {
    auto* data_offer =
        server->data_device_manager()->data_device()->CreateAndSendDataOffer();
    data_offer->OnOffer(
        kMimeTypePlainText,
        ToClipboardData(std::string(kSampleTextForDragAndDrop)));
    data_offer->OnOffer(
        kMimeTypeMozillaUrl,
        ToClipboardData(std::u16string(u"https://sample.com/\r\nSample")));
    data_offer->OnOffer(
        kMimeTypeUriList,
        ToClipboardData(std::string("file:///home/user/file\r\n")));

    gfx::Point entered_point(10, 10);
    wl::MockSurface* surface = server->GetObject<wl::MockSurface>(surface_id);
    server->data_device_manager()->data_device()->OnEnter(
        1002, surface->resource(), wl_fixed_from_int(entered_point.x()),
        wl_fixed_from_int(entered_point.y()), data_offer);
  });
  loop.Run();
  Mock::VerifyAndClearExpectations(drop_handler_.get());

  EXPECT_CALL(*drop_handler_, MockOnDragDrop()).Times(1);
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    server->data_device_manager()->data_device()->OnDrop();
  });
  Mock::VerifyAndClearExpectations(drop_handler_.get());

  ASSERT_NE(drop_handler_->dropped_data(), nullptr);
  EXPECT_TRUE(drop_handler_->dropped_data()->HasString());
  EXPECT_TRUE(drop_handler_->dropped_data()->HasFile());
  EXPECT_TRUE(drop_handler_->dropped_data()->HasURL(kFilenameToURLPolicy));

  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    server->data_device_manager()->data_device()->OnLeave();
  });
}

// Tests URI validation for text/uri-list MIME type.  Log warnings rendered in
// the console when this test is running are the expected and valid side effect.
TEST_P(WaylandDataDragControllerTest, ValidateDroppedUriList) {
  const struct {
    std::string content;
    base::flat_set<std::string> expected_uris;
  } kCases[] = {{{}, {}},
                {"file:///home/user/file\r\n", {"/home/user/file"}},
                {"# Comment\r\n"
                 "file:///home/user/file\r\n"
                 "file:///home/guest/file\r\n"
                 "not a filename at all\r\n"
                 "https://valid.url/but/scheme/is/not/file/so/invalid\r\n",
                 {"/home/user/file", "/home/guest/file"}}};

  for (const auto& kCase : kCases) {
    EXPECT_CALL(*drop_handler_, OnDragEnter(_, _, _)).Times(1);
    EXPECT_CALL(*drop_handler_, MockOnDragDataAvailable()).Times(1);
    const uint32_t surface_id = window_->root_surface()->get_surface_id();
    PostToServerAndWait([surface_id, content = kCase.content](
                            wl::TestWaylandServerThread* server) {
      auto* data_offer = server->data_device_manager()
                             ->data_device()
                             ->CreateAndSendDataOffer();
      data_offer->OnOffer(kMimeTypeUriList, ToClipboardData(content));

      gfx::Point entered_point(10, 10);
      wl::MockSurface* surface = server->GetObject<wl::MockSurface>(surface_id);
      server->data_device_manager()->data_device()->OnEnter(
          server->GetNextSerial(), surface->resource(),
          wl_fixed_from_int(entered_point.x()),
          wl_fixed_from_int(entered_point.y()), data_offer);
    });
    WaitForDragDropTasks();

    EXPECT_CALL(*drop_handler_, MockOnDragDrop()).Times(1);
    base::RunLoop loop;
    drop_handler_->SetOnDropClosure(loop.QuitClosure());
    PostToServerAndWait([](wl::TestWaylandServerThread* server) {
      server->data_device_manager()->data_device()->OnDrop();
    });
    loop.Run();
    WaitForDragDropTasks();
    Mock::VerifyAndClearExpectations(drop_handler_.get());

    if (kCase.expected_uris.empty()) {
      EXPECT_FALSE(drop_handler_->dropped_data()->HasFile());
    } else {
      EXPECT_TRUE(drop_handler_->dropped_data()->HasFile());
      std::optional<std::vector<FileInfo>> filenames =
          drop_handler_->dropped_data()->GetFilenames();
      ASSERT_TRUE(filenames.has_value());
      EXPECT_EQ(filenames->size(), kCase.expected_uris.size());
      for (const auto& filename : filenames.value()) {
        EXPECT_EQ(kCase.expected_uris.count(filename.path.AsUTF8Unsafe()), 1U);
      }
    }

    EXPECT_CALL(*drop_handler_, OnDragLeave()).Times(AtMost(1));
    PostToServerAndWait([](wl::TestWaylandServerThread* server) {
      server->data_device_manager()->data_device()->OnLeave();
    });
    WaitForDragDropTasks();
    Mock::VerifyAndClearExpectations(drop_handler_.get());
  }
}

// Tests URI validation for text/x-moz-url MIME type.  Log warnings rendered in
// the console when this test is running are the expected and valid side effect.
TEST_P(WaylandDataDragControllerTest, ValidateDroppedXMozUrl) {
  const struct {
    std::u16string content;
    std::string expected_url;
    std::u16string expected_title;
  } kCases[] = {
      {{}, {}, {}},
      {u"http://sample.com/\r\nSample", "http://sample.com/", u"Sample"},
      {u"http://sample.com/\n", "http://sample.com/", {}},
      {u"http://sample.com/", "http://sample.com/", {}},
      {u"url.must.be.valid/and/have.scheme\r\nInvalid URL", {}, {}},
      {u"file:///files/are/ok\r\nThe policy allows that",
       "file:///files/are/ok", u"The policy allows that"}};

  for (const auto& kCase : kCases) {
    EXPECT_CALL(*drop_handler_, OnDragEnter(_, _, _)).Times(1);
    EXPECT_CALL(*drop_handler_, MockOnDragDataAvailable()).Times(1);
    const uint32_t surface_id = window_->root_surface()->get_surface_id();
    PostToServerAndWait([surface_id, content = kCase.content](
                            wl::TestWaylandServerThread* server) {
      auto* data_offer = server->data_device_manager()
                             ->data_device()
                             ->CreateAndSendDataOffer();
      data_offer->OnOffer(kMimeTypeMozillaUrl, ToClipboardData(content));

      gfx::Point entered_point(10, 10);
      wl::MockSurface* surface = server->GetObject<wl::MockSurface>(surface_id);
      server->data_device_manager()->data_device()->OnEnter(
          server->GetNextSerial(), surface->resource(),
          wl_fixed_from_int(entered_point.x()),
          wl_fixed_from_int(entered_point.y()), data_offer);
    });
    WaitForDragDropTasks();

    EXPECT_CALL(*drop_handler_, MockOnDragDrop()).Times(1);
    base::RunLoop loop;
    drop_handler_->SetOnDropClosure(loop.QuitClosure());
    PostToServerAndWait([](wl::TestWaylandServerThread* server) {
      server->data_device_manager()->data_device()->OnDrop();
    });
    loop.Run();
    Mock::VerifyAndClearExpectations(drop_handler_.get());

    const auto* const dropped_data = drop_handler_->dropped_data();
    if (kCase.expected_url.empty()) {
      EXPECT_FALSE(dropped_data->HasURL(kFilenameToURLPolicy));
    } else {
      EXPECT_TRUE(dropped_data->HasURL(kFilenameToURLPolicy));
      const std::vector<ui::ClipboardUrlInfo> url_infos =
          dropped_data->GetURLs(kFilenameToURLPolicy);
      EXPECT_FALSE(url_infos.empty());
      EXPECT_EQ(url_infos.front().url.spec(), kCase.expected_url);
      EXPECT_EQ(url_infos.front().title, kCase.expected_title);
    }

    EXPECT_CALL(*drop_handler_, OnDragLeave()).Times(AtMost(1));
    PostToServerAndWait([](wl::TestWaylandServerThread* server) {
      server->data_device_manager()->data_device()->OnLeave();
    });
    WaitForDragDropTasks();
    Mock::VerifyAndClearExpectations(drop_handler_.get());
  }
}

// Verifies the correct delegate functions are called when a drag session is
// started and cancelled within the same surface.
TEST_P(WaylandDataDragControllerTest, StartAndCancel) {
  FocusAndPressLeftPointerButton(window_.get(), &delegate_);

  ScheduleDataDeviceAction(WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE);
  // Schedule a wl_data_source::cancelled event to be sent asynchronously
  // once the drag session gets started.
  ScheduleDragCancel();

  RunMouseDragWithSampleData(window_.get(), DragDropTypes::DRAG_COPY);
}

TEST_P(WaylandDataDragControllerTest, ForeignDragHandleAskAction) {
  const uint32_t surface_id = window_->root_surface()->get_surface_id();
  PostToServerAndWait([surface_id](wl::TestWaylandServerThread* server) {
    auto* data_offer =
        server->data_device_manager()->data_device()->CreateAndSendDataOffer();
    data_offer->OnOffer(
        kMimeTypePlainText,
        ToClipboardData(std::string(kSampleTextForDragAndDrop)));
    data_offer->OnSourceActions(WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE |
                                WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);
    data_offer->OnAction(WL_DATA_DEVICE_MANAGER_DND_ACTION_ASK);

    gfx::Point entered_point(10, 10);
    // The server sends an enter event.
    wl::MockSurface* surface = server->GetObject<wl::MockSurface>(surface_id);
    server->data_device_manager()->data_device()->OnEnter(
        server->GetNextSerial(), surface->resource(),
        wl_fixed_from_int(entered_point.x()),
        wl_fixed_from_int(entered_point.y()), data_offer);
  });
  WaitForDragDropTasks();

  // Verify ask handling with drop handler preferring "copy" operation.
  drop_handler_->SetPreferredOperations(ui::DragDropTypes::DRAG_COPY);
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    const gfx::Point motion_point(11, 11);
    server->data_device_manager()->data_device()->OnMotion(
        server->GetNextTime(), wl_fixed_from_int(motion_point.x()),
        wl_fixed_from_int(motion_point.y()));
  });
  WaitForDragDropTasks();

  auto* client_data_offer = drag_controller()->data_offer_.get();
  ASSERT_TRUE(client_data_offer);
  const uint32_t client_data_offer_id = client_data_offer->id();
  PostToServerAndWait(
      [client_data_offer_id](wl::TestWaylandServerThread* server) {
        auto* data_offer =
            server->GetObject<wl::TestDataOffer>(client_data_offer_id);
        ASSERT_TRUE(data_offer);
        EXPECT_EQ(WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY,
                  data_offer->preferred_action());
        EXPECT_EQ(WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY,
                  data_offer->supported_actions());
        server->data_device_manager()->data_device()->OnLeave();
      });
  WaitForDragDropTasks();
}

// Verifies entered surface destruction is properly handled.
// Regression test for https://crbug.com/1143707.
TEST_P(WaylandDataDragControllerTest, DestroyEnteredSurface) {
  auto* window_1 = window_.get();
  FocusAndPressLeftPointerButton(window_1, &delegate_);

  ASSERT_EQ(PlatformWindowType::kWindow, window_1->type());

  auto test = [](WaylandDataDragControllerTest* self) {
    // Init and open |target_window|.
    MockPlatformWindowDelegate delegate_2;
    auto window_2 =
        self->CreateTestWindow(PlatformWindowType::kWindow, gfx::Size(80, 80),
                               &delegate_2, gfx::kNullAcceleratedWidget);

    // Leave |window_1| and enter |window_2|.
    self->SendDndLeave();
    self->SendDndEnter(window_2.get(), gfx::Point(20, 20));

    // Destroy the entered window at client side and emulates a
    // wl_data_device::leave to ensure no UAF happens.
    window_2->PrepareForShutdown();
    window_2.reset();
    self->SendDndLeave();

    // Emulate server sending an wl_data_source::cancelled event so the drag
    // loop is finished.
    self->SendDndCancelled();
  };

  // Post test task to be performed asynchronously once the drag session gets
  // started.
  ScheduleTestTask(base::BindOnce(test, base::Unretained(this)));

  RunMouseDragWithSampleData(window_.get(), DragDropTypes::DRAG_COPY);
}

// Verifies that early origin surface destruction is properly handled.
// Regression test for https://crbug.com/1143707.
TEST_P(WaylandDataDragControllerTest, DestroyOriginSurface) {
  auto* window_1 = window_.get();
  SetPointerFocusedWindow(nullptr);

  ASSERT_EQ(PlatformWindowType::kWindow, window_1->type());

  auto test = [](WaylandDataDragControllerTest* self,
                 std::unique_ptr<WaylandWindow>* origin) {
    // Leave origin surface and enter |window_|.
    self->SendDndLeave();
    self->SendDndEnter(self->window(), gfx::Point(20, 20));

    // Shutdown and destroy the popup window where the drag session was
    // initiated, which leads to the drag loop to finish.
    (*origin)->PrepareForShutdown();
    origin->reset();
  };

  // Init and open |target_window|.
  MockPlatformWindowDelegate delegate_2;
  auto window_2 =
      CreateTestWindow(PlatformWindowType::kPopup, gfx::Size(80, 80),
                       &delegate_2, window_1->GetWidget());
  FocusAndPressLeftPointerButton(window_2.get(), &delegate_);

  // Post test task to be performed asynchronously once the drag session gets
  // started.
  ScheduleTestTask(base::BindOnce(test, base::Unretained(this),
                                  base::Unretained(&window_2)));

  // Request to start the drag session, which spins a nested run loop.
  OSExchangeData os_exchange_data;
  os_exchange_data.SetString(sample_text_for_dnd());
  window_2->StartDrag(os_exchange_data, DragDropTypes::DRAG_COPY,
                      DragEventSource::kMouse, /*touch_id=*/std::nullopt, {},
                      true, drag_started_callback_.Get(),
                      drag_finished_callback_.Get(), nullptr);

  // Send wl_data_source::cancelled event. The drag controller is then
  // expected to gracefully reset its internal state.
  SendDndLeave();
  SendDndCancelled();
}

// Verifies the drag loop exits gracefully when the origin window is destroyed
// while dispatching the synthetic pointer release at drag-session close.
TEST_P(WaylandDataDragControllerTest,
       DestroyOriginWindowDuringDragSessionClose) {
  FocusAndPressLeftPointerButton(window_.get(), &delegate_);

  // Once the drag session has started, emulate a successful drop. The
  // controller will synthesize a release for the still-pressed pointer button;
  // have the delegate destroy the origin window from within that event's
  // dispatch, mimicking a queued close task running in a nested loop.
  ScheduleTestTask(base::BindLambdaForTesting([&]() {
    EXPECT_CALL(delegate_, DispatchEvent(_)).WillRepeatedly([&](Event* event) {
      if (event->type() == EventType::kMouseReleased) {
        window_.reset();
      }
    });
    SendDndFinished();
  }));

  OSExchangeData os_exchange_data;
  os_exchange_data.SetString(sample_text_for_dnd());
  EXPECT_CALL(drag_started_callback_, Run()).Times(1);
  EXPECT_FALSE(window_->StartDrag(
      os_exchange_data, DragDropTypes::DRAG_COPY, DragEventSource::kMouse,
      /*touch_id=*/std::nullopt,
      /*cursor=*/{}, /*can_grab_pointer=*/true, drag_started_callback_.Get(),
      drag_finished_callback_.Get(), /*location_delegate=*/nullptr));

  EXPECT_FALSE(window_);
}

// The StartDragWithPointerFocusOnBubble_* tests start a drag from `window_`
// while the pointer focus is on a bubble, i.e. a subsurface of `window_`. The
// bubble is then the origin window of the session, but only `window_` can end
// its drag loop, so it must be the one notified when the session ends.

// The drag is cancelled.
TEST_P(WaylandDataDragControllerTest,
       StartDragWithPointerFocusOnBubble_Cancel) {
  MockPlatformWindowDelegate bubble_delegate;
  auto bubble = CreateTestWindow(PlatformWindowType::kBubble, gfx::Size(80, 80),
                                 &bubble_delegate, window_->GetWidget());
  FocusAndPressLeftPointerButton(bubble.get(), &bubble_delegate);

  ScheduleDragCancel();
  RunMouseDragWithSampleData(window_.get(), DragDropTypes::DRAG_COPY);
}

// The drag is dropped on `window_`, which accepts it.
TEST_P(WaylandDataDragControllerTest, StartDragWithPointerFocusOnBubble_Drop) {
  MockPlatformWindowDelegate bubble_delegate;
  auto bubble = CreateTestWindow(PlatformWindowType::kBubble, gfx::Size(80, 80),
                                 &bubble_delegate, window_->GetWidget());
  FocusAndPressLeftPointerButton(bubble.get(), &bubble_delegate);

  ScheduleTestTask(base::BindLambdaForTesting([&]() {
    SendDndLeave();
    SendDndEnter(window(), gfx::Point(20, 20));
    SendDndAction(WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);

    EXPECT_CALL(drag_finished_callback_, Run(DragOperation::kCopy)).Times(1);
    SendDndDropPerformed();
    SendDndFinished();
  }));
  RunMouseDragWithSampleData(window_.get(), DragDropTypes::DRAG_COPY);
}

// The bubble is destroyed during the drag, e.g. when a popup closes.
TEST_P(WaylandDataDragControllerTest,
       StartDragWithPointerFocusOnBubble_BubbleDestroyed) {
  MockPlatformWindowDelegate bubble_delegate;
  auto bubble = CreateTestWindow(PlatformWindowType::kBubble, gfx::Size(80, 80),
                                 &bubble_delegate, window_->GetWidget());
  FocusAndPressLeftPointerButton(bubble.get(), &bubble_delegate);

  ScheduleTestTask(base::BindLambdaForTesting([&]() {
    SendDndLeave();
    bubble->PrepareForShutdown();
    bubble.reset();
    SendDndEnter(window(), gfx::Point(20, 20));

    EXPECT_CALL(drag_finished_callback_, Run(DragOperation::kNone)).Times(1);
    SendDndCancelled();
  }));
  RunMouseDragWithSampleData(window_.get(), DragDropTypes::DRAG_COPY);
}

// Regression test for https://crbug.com/584191899: when the entered bubble is
// destroyed on the client before `wl_data_device.leave` is processed,
// `OnDragLeave()` must still reset `data_offer_` so the subsequent
// `wl_data_device.enter` on `window_` does not fail `CHECK(!data_offer_)`.
TEST_P(WaylandDataDragControllerTest,
       StartDragWithPointerFocusOnBubble_BubbleDestroyedBeforeLeave) {
  MockPlatformWindowDelegate bubble_delegate;
  auto bubble = CreateTestWindow(PlatformWindowType::kBubble, gfx::Size(80, 80),
                                 &bubble_delegate, window_->GetWidget());
  FocusAndPressLeftPointerButton(bubble.get(), &bubble_delegate);

  ScheduleTestTask(base::BindLambdaForTesting([&]() {
    WaylandTestBase::SyncDisplay();
    ASSERT_EQ(bubble.get(), drag_controller()->entered_window());
    ASSERT_TRUE(data_offer());

    bubble->PrepareForShutdown();
    bubble.reset();
    EXPECT_FALSE(drag_controller()->entered_window());

    SendDndLeave();
    EXPECT_FALSE(data_offer());

    SendDndEnter(window(), gfx::Point(20, 20));
    EXPECT_EQ(window(), drag_controller()->entered_window());
    EXPECT_TRUE(data_offer());
    SendDndAction(WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);

    EXPECT_CALL(drag_finished_callback_, Run(DragOperation::kCopy)).Times(1);
    SendDndDropPerformed();
    SendDndFinished();
  }));
  RunMouseDragWithSampleData(window_.get(), DragDropTypes::DRAG_COPY);
}

// Regression test for https://crbug.com/584191899: if a compositor sends a new
// `wl_data_device.data_offer` + `wl_data_device.enter` for the underlying
// window without a preceding `wl_data_device.leave` after the entered bubble is
// destroyed, `OnDragOffer()` replaces the stale offer cleanly.
TEST_P(WaylandDataDragControllerTest,
       StartDragWithPointerFocusOnBubble_BubbleDestroyedEnterWithoutLeave) {
  MockPlatformWindowDelegate bubble_delegate;
  auto bubble = CreateTestWindow(PlatformWindowType::kBubble, gfx::Size(80, 80),
                                 &bubble_delegate, window_->GetWidget());
  FocusAndPressLeftPointerButton(bubble.get(), &bubble_delegate);

  ScheduleTestTask(base::BindLambdaForTesting([&]() {
    WaylandTestBase::SyncDisplay();
    ASSERT_EQ(bubble.get(), drag_controller()->entered_window());
    ASSERT_TRUE(data_offer());

    bubble->PrepareForShutdown();
    bubble.reset();
    EXPECT_FALSE(drag_controller()->entered_window());

    SendDndEnter(window(), gfx::Point(20, 20));
    EXPECT_EQ(window(), drag_controller()->entered_window());
    EXPECT_TRUE(data_offer());

    EXPECT_CALL(drag_finished_callback_, Run(DragOperation::kNone)).Times(1);
    SendDndCancelled();
  }));
  RunMouseDragWithSampleData(window_.get(), DragDropTypes::DRAG_COPY);
}

// Regression test for https://crbug.com/584191899: if `wl_data_device.drop`
// arrives after the entered surface has already been destroyed on the client,
// `OnDragDrop()` must still destroy `data_offer_`.
TEST_P(WaylandDataDragControllerTest, DestroyEnteredSurfaceBeforeDrop) {
  MockPlatformWindowDelegate bubble_delegate;
  auto bubble = CreateTestWindow(PlatformWindowType::kBubble, gfx::Size(80, 80),
                                 &bubble_delegate, window_->GetWidget());
  FocusAndPressLeftPointerButton(bubble.get(), &bubble_delegate);

  ScheduleTestTask(base::BindLambdaForTesting([&]() {
    WaylandTestBase::SyncDisplay();
    ASSERT_EQ(bubble.get(), drag_controller()->entered_window());
    ASSERT_TRUE(data_offer());

    bubble->PrepareForShutdown();
    bubble.reset();
    EXPECT_FALSE(drag_controller()->entered_window());

    PostToServerAndWait([](wl::TestWaylandServerThread* server) {
      server->data_device_manager()->data_device()->OnDrop();
    });
    EXPECT_FALSE(data_offer());

    EXPECT_CALL(drag_finished_callback_, Run(DragOperation::kNone)).Times(1);
    SendDndCancelled();
  }));
  RunMouseDragWithSampleData(window_.get(), DragDropTypes::DRAG_COPY);
}

// Ensures drag/drop events are properly propagated to non-toplevel windows.
TEST_P(WaylandDataDragControllerTest, DragToNonToplevelWindows) {
  auto* origin_window = window_.get();
  FocusAndPressLeftPointerButton(origin_window, &delegate_);

  auto test = [](WaylandDataDragControllerTest* self,
                 PlatformWindowType window_type, gfx::AcceleratedWidget context,
                 bool should_schedule_cancel) {
    // Init and open |target_window|.
    MockPlatformWindowDelegate aux_window_delegate;
    auto aux_window = self->CreateTestWindow(window_type, gfx::Size(100, 40),
                                             &aux_window_delegate, context);

    // Leave |origin_window| and enter non-toplevel |aux_window|.
    EXPECT_CALL(*self->drop_handler(), OnDragLeave).Times(1);
    self->SendDndLeave();

    EXPECT_CALL(*self->drop_handler(), OnDragEnter(_, _, _)).Times(1);
    EXPECT_CALL(*self->drop_handler(), MockDragMotion(_, _, _)).Times(1);
    self->SendDndEnter(aux_window.get(), {});

    // Goes back to |origin_window|, as |aux_window| is going to get destroyed
    // once this test task finishes.
    EXPECT_CALL(*self->drop_handler(), OnDragLeave).Times(1);
    self->SendDndLeave();

    EXPECT_CALL(*self->drop_handler(), OnDragEnter(_, _, _)).Times(1);
    EXPECT_CALL(*self->drop_handler(), MockDragMotion(_, _, _)).Times(1);
    self->SendDndEnter(self->window(), {});

    // Post a wl_data_source::cancelled notifying the client to tear down the
    // drag session.
    if (should_schedule_cancel)
      self->ScheduleDragCancel();
  };

  // Post test tasks, for each non-toplevel window type, to be performed
  // asynchronously once the dnd-related protocol objects are ready.
  constexpr auto kNonToplevelWindowTypes = std::to_array<PlatformWindowType>({
      PlatformWindowType::kPopup,
      PlatformWindowType::kMenu,
      PlatformWindowType::kTooltip,
      PlatformWindowType::kBubble,
  });
  for (auto window_type : kNonToplevelWindowTypes) {
    // Given there is no guarantee how tasks are scheduled are executed, the end
    // of the test must only be scheduled once all the test cases run.
    const bool should_schedule_end_of_the_test =
        kNonToplevelWindowTypes[3] == window_type;
    ScheduleTestTask(base::BindOnce(test, base::Unretained(this), window_type,
                                    window_type == PlatformWindowType::kBubble
                                        ? gfx::kNullAcceleratedWidget
                                        : origin_window->GetWidget(),
                                    should_schedule_end_of_the_test));
  }

  // Request to start the drag session, which spins a nested run loop.
  RunMouseDragWithSampleData(origin_window, DragDropTypes::DRAG_COPY);
}

// Ensures that requests to create a |PlatformWindowType::kPopup| during drag
// sessions return wl_subsurface-backed windows.
TEST_P(WaylandDataDragControllerTest, PopupRequestCreatesPopupWindow) {
  auto* origin_window = window_.get();
  FocusAndPressLeftPointerButton(origin_window, &delegate_);

  MockPlatformWindowDelegate delegate;
  std::unique_ptr<WaylandWindow> popup_window;

  ScheduleTestTask(base::BindLambdaForTesting([&]() {
    popup_window =
        CreateTestWindow(PlatformWindowType::kPopup, gfx::Size(100, 40),
                         &delegate, origin_window->GetWidget());
    popup_window->Show(false);
  }));

  // Post a wl_data_source::cancelled notifying the client to tear down the drag
  // session.
  ScheduleDragCancel();

  // Request to start the drag session, which spins a nested run loop.
  RunMouseDragWithSampleData(origin_window, DragDropTypes::DRAG_MOVE);

  ASSERT_TRUE(popup_window.get());
  const uint32_t surface_id = popup_window->root_surface()->get_surface_id();
  PostToServerAndWait([surface_id](wl::TestWaylandServerThread* server) {
    auto* surface = server->GetObject<wl::MockSurface>(surface_id);
    ASSERT_TRUE(surface);
    EXPECT_EQ(nullptr, surface->xdg_surface());
    EXPECT_NE(nullptr, surface->sub_surface());
  });
}

// Ensures that requests to create a |PlatformWindowType::kMenu| during drag
// sessions return xdg_popup-backed windows.
TEST_P(WaylandDataDragControllerTest, MenuRequestCreatesPopupWindow) {
  auto* origin_window = window_.get();
  FocusAndPressLeftPointerButton(origin_window, &delegate_);

  auto test = [](WaylandDataDragControllerTest* self,
                 gfx::AcceleratedWidget context) {
    MockPlatformWindowDelegate delegate;
    auto menu_window = self->CreateTestWindow(
        PlatformWindowType::kMenu, gfx::Size(100, 40), &delegate, context);
    menu_window->Show(false);

    const uint32_t surface_id = menu_window->root_surface()->get_surface_id();
    self->PostToServerAndWait(
        [surface_id](wl::TestWaylandServerThread* server) {
          auto* surface = server->GetObject<wl::MockSurface>(surface_id);
          ASSERT_TRUE(surface);
          EXPECT_EQ(nullptr, surface->sub_surface());
          EXPECT_NE(nullptr, surface->xdg_surface()->xdg_popup());
        });
  };

  ScheduleTestTask(
      base::BindOnce(test, base::Unretained(this), origin_window->GetWidget()));

  // Post a wl_data_source::cancelled notifying the client to tear down the drag
  // session.
  ScheduleDragCancel();

  // Request to start the drag session, which spins a nested run loop.
  RunMouseDragWithSampleData(origin_window, DragDropTypes::DRAG_COPY);
}

// Regression test for https://crbug.com/1209269.
//
// Emulates "quick" wl_pointer.button release events being sent by the
// compositor, and processed by the ozone/wayland either (1) before or (2) just
// after WaylandWindow::StartDrag is called. The drag start happens in
// response to sequence of input events. Such event processing may take some
// time, for example, when they happen in web contents, which involves async
// browser <=> renderer IPC, etc. In both cases, drag controller is expected to
// gracefully reset state and quit drag loop as if the drag session was
// cancelled as usual.
TEST_P(WaylandDataDragControllerTest, AsyncNoopStartDrag) {
  OSExchangeData os_exchange_data;
  os_exchange_data.SetString(sample_text_for_dnd());

  // 1. Send wl_pointer.button release before drag start.
  FocusAndPressLeftPointerButton(window_.get(), &delegate_);
  SendPointerButton(window_.get(), &delegate_, BTN_LEFT, /*pressed=*/false);

  // Attempt to start drag session and ensure it fails.
  ASSERT_FALSE(window_->StartDrag(
      os_exchange_data, DragDropTypes::DRAG_COPY, DragEventSource::kMouse,
      /*touch_id=*/std::nullopt,
      /*cursor=*/{},
      /*can_grab_pointer=*/true, drag_started_callback_.Get(),
      drag_finished_callback_.Get(), nullptr));
  Mock::VerifyAndClearExpectations(drop_handler_.get());
  EXPECT_FALSE(drag_controller()->origin_window_);
  EXPECT_FALSE(drag_controller()->nested_dispatcher_);

  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    // Drag mustn't be started. Availability of data_source can be used to
    // determine if the client has initiated a drag session.
    ASSERT_FALSE(server->data_device_manager()->data_source());

    ASSERT_TRUE(server->data_device_manager()->data_device());
    server->data_device_manager()
        ->data_device()
        ->disable_auto_send_start_drag_events();
  });

  // 2. Send wl_pointer.button release just after drag start.
  FocusAndPressLeftPointerButton(window_.get(), &delegate_);

  // Schedule a wl_pointer.button up, attempt to start drag session and ensure
  // it exits with cancellation status.
  ScheduleTestTask(base::BindLambdaForTesting([&]() {
    EXPECT_CALL(*drop_handler_, OnDragLeave).Times(1);
    EXPECT_CALL(drag_finished_callback_, Run(Eq(DragOperation::kNone)))
        .Times(1);

    SendPointerButton(window_.get(), &delegate_, BTN_LEFT, /*pressed=*/false);
  }));

  bool result = window_->StartDrag(
      os_exchange_data, DragDropTypes::DRAG_COPY, DragEventSource::kMouse,
      /*touch_id=*/std::nullopt,
      /*cursor=*/{},
      /*can_grab_pointer=*/true, drag_started_callback_.Get(),
      drag_finished_callback_.Get(), nullptr);

  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    // Drag must be started. Availability of data_source can be used to
    // determine if the client has initiated a drag session.
    ASSERT_TRUE(server->data_device_manager()->data_source());
  });

  // TODO(crbug.com/40050639): Double-check if this should return false instead.
  EXPECT_TRUE(result);

  EXPECT_FALSE(drag_controller()->origin_window_);
  EXPECT_FALSE(drag_controller()->nested_dispatcher_);
}

TEST_P(WaylandDataDragControllerTest, SuppressPointerButtonReleasesAfterEnter) {
  OSExchangeData os_exchange_data;
  os_exchange_data.SetString(sample_text_for_dnd());

  // Press left pointer button and request to start a drag session.
  FocusAndPressLeftPointerButton(window_.get(), &delegate_);
  drag_controller()->StartSession(os_exchange_data, DragDropTypes::DRAG_COPY,
                                  DragEventSource::kMouse, window());

  // Ensure start_drag request is processed at compositor side and a first enter
  // is received by the client. From that point onwards, any pointer button
  // event must be no-op.
  WaylandTestBase::SyncDisplay();
  ASSERT_TRUE(drag_controller()->has_received_enter_);

  // Emulates a spurious pointer button release and ensure it is no-op.
  EXPECT_CALL(*drop_handler_, OnDragLeave).Times(0);
  SendPointerButton(window_.get(), &delegate_, BTN_LEFT, /*pressed=*/false);
  Mock::VerifyAndClearExpectations(drop_handler_.get());
  Mock::VerifyAndClearExpectations(&drag_finished_callback_);
  EXPECT_TRUE(drag_controller()->data_source_);

  // Ok, we're done.
  SendDndFinished();
  EXPECT_FALSE(drag_controller()->data_source_);
  EXPECT_FALSE(drag_controller()->origin_window_);
  EXPECT_FALSE(drag_controller()->nested_dispatcher_);
}

// Regression test for https://crbug.com/1175083.
TEST_P(WaylandDataDragControllerTest, StartDragWithCorrectSerial) {
  FocusAndPressLeftPointerButton(window_.get(), &delegate_);
  std::optional<wl::Serial> mouse_press_serial =
      connection()->serial_tracker().GetSerial(wl::SerialType::kMousePress);
  ASSERT_TRUE(mouse_press_serial.has_value());

  // Emulate a wl_keyboard.key press event being processed by the compositor
  // before the drag starts. In this case, the client is expected to send the
  // correct serial value when starting the drag session (ie: the one received
  // with wl_pointer.button).
  const uint32_t surface_id = window_->root_surface()->get_surface_id();
  PostToServerAndWait([mouse_serial = mouse_press_serial->value,
                       surface_id](wl::TestWaylandServerThread* server) {
    auto* keyboard = server->seat()->keyboard();
    ASSERT_TRUE(keyboard);
    wl::ScopedWlArray empty({});
    auto* surface = server->GetObject<wl::MockSurface>(surface_id);
    wl_keyboard_send_enter(keyboard->resource(), 1, surface->resource(),
                           empty.get());
    wl_keyboard_send_key(keyboard->resource(), (mouse_serial + 1), 0,
                         30 /* a */, WL_KEYBOARD_KEY_STATE_PRESSED);
  });

  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    // Drag must be started. Availability of data_source can be used to
    // determine if the client has initiated a drag session.
    ASSERT_FALSE(server->data_device_manager()->data_source());
  });

  // Post a wl_data_source::cancelled notifying the client to tear down the drag
  // session.
  ScheduleDragCancel();

  // Request to start the drag session, which spins a nested run loop, and
  // ensure correct serial (mouse button press) is sent to the server with
  // wl_data_device.start_drag request.
  RunMouseDragWithSampleData(window_.get(), DragDropTypes::DRAG_COPY);
  Mock::VerifyAndClearExpectations(drop_handler_.get());
  PostToServerAndWait([serial = mouse_press_serial->value](
                          wl::TestWaylandServerThread* server) {
    // Drag must be started. Availability of data_source can be used to
    // determine if the client has initiated a drag session.
    EXPECT_EQ(serial,
              server->data_device_manager()->data_device()->drag_serial());
    ASSERT_TRUE(server->data_device_manager()->data_source());
  });
}

// Check drag session is correctly started when there are both mouse button and
// a touch point pressed.
TEST_P(WaylandDataDragControllerTest, StartDragWithCorrectSerialForDragSource) {
  OSExchangeData os_exchange_data;
  os_exchange_data.SetString(sample_text_for_dnd());

  auto* const window_manager = connection_->window_manager();
  ASSERT_FALSE(window_manager->GetCurrentPointerFocusedWindow());
  ASSERT_FALSE(window_manager->GetCurrentTouchFocusedWindow());

  FocusAndPressLeftPointerButton(window_.get(), &delegate_);
  std::optional<wl::Serial> mouse_press_serial =
      connection()->serial_tracker().GetSerial(wl::SerialType::kMousePress);
  ASSERT_TRUE(mouse_press_serial.has_value());
  ASSERT_EQ(window_.get(), window_manager->GetCurrentPointerFocusedWindow());
  ASSERT_FALSE(window_manager->GetCurrentTouchFocusedWindow());

  // Check drag does not start when requested with kTouch drag source, even when
  // there is a mouse button pressed (ie: kMousePress serial available).
  bool drag_started = window_->StartDrag(
      os_exchange_data, DragDropTypes::DRAG_COPY, DragEventSource::kTouch,
      /*touch_id=*/std::nullopt,
      /*cursor=*/{}, /*can_grab_pointer=*/true, drag_started_callback_.Get(),
      drag_finished_callback_.Get(), nullptr);
  PostToServerAndWait([](wl::TestWaylandServerThread* server) {
    // Drag must be started. Availability of data_source can be used to
    // determine if the client has initiated a drag session.
    ASSERT_FALSE(server->data_device_manager()->data_source());
  });
  EXPECT_FALSE(drag_started);
  Mock::VerifyAndClearExpectations(drop_handler_.get());

  SendTouchDown(window_.get(), &delegate_, 1, {30, 30});
  ASSERT_EQ(window_.get(), window_manager->GetCurrentTouchFocusedWindow());
  ASSERT_EQ(window_.get(), window_manager->GetCurrentPointerFocusedWindow());

  // Schedule dnd session cancellation so that the drag loop gracefully exits.
  ScheduleDragCancel();

  // Check drag is started with correct serial value, as per the drag source
  // passed in, even when it is not the most recent serial, ie: touch down
  // received after mouse button press.
  bool success = window_->StartDrag(
      os_exchange_data, DragDropTypes::DRAG_COPY, DragEventSource::kMouse,
      /*touch_id=*/std::nullopt,
      /*cursor=*/{}, /*can_grab_pointer=*/true, drag_started_callback_.Get(),
      drag_finished_callback_.Get(), nullptr);
  EXPECT_TRUE(success);
  Mock::VerifyAndClearExpectations(drop_handler_.get());
  PostToServerAndWait([mouse_serial = mouse_press_serial->value](
                          wl::TestWaylandServerThread* server) {
    // Drag must be started. Availability of data_source can be used to
    // determine if the client has initiated a drag session.
    EXPECT_EQ(mouse_serial,
              server->data_device_manager()->data_device()->drag_serial());
    ASSERT_TRUE(server->data_device_manager()->data_source());
  });
}

// With an incoming DnD session, verifies that a drop (and subsequent leave)
// arriving while data fetching is still in progress is deferred until the data
// fetch finishes rather than silently discarded.
// Regression test for https://crbug.com/1400872 and https://crbug.com/40238823.
TEST_P(WaylandDataDragControllerTest, DropWhileFetchingData) {
  const uint32_t surface_id = window_->root_surface()->get_surface_id();

  // Data for each offered mime-type is asynchronously read on the thread pool,
  // so sending `enter`, `drop`, and `leave` in the same server flush (matching
  // Wayland compositors on button release) delivers `drop` and `leave` while
  // the controller is still in `State::kFetching`.
  EXPECT_CALL(*drop_handler_, OnDragEnter(_, _, _)).Times(1);
  EXPECT_CALL(*drop_handler_, MockDragMotion(_, _, _)).Times(1);
  EXPECT_CALL(*drop_handler_, MockOnDragDataAvailable()).Times(0);
  EXPECT_CALL(*drop_handler_, MockOnDragDrop()).Times(0);
  EXPECT_CALL(*drop_handler_, OnDragLeave()).Times(0);
  base::ScopedClosureRunner start_fetching = DeferDataFetching();
  PostToServerAndWait([surface_id](wl::TestWaylandServerThread* server) {
    auto* data_device = server->data_device_manager()->data_device();
    auto* data_offer = data_device->CreateAndSendDataOffer();
    data_offer->OnOffer(
        kMimeTypePlainText,
        ToClipboardData(std::string(kSampleTextForDragAndDrop)));
    data_offer->OnOffer(
        kMimeTypeUriList,
        ToClipboardData(std::string("file:///home/user/file\r\n")));
    data_offer->OnSourceActions(WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);

    auto* surface = server->GetObject<wl::MockSurface>(surface_id);
    data_device->OnEnter(server->GetNextSerial(), surface->resource(),
                         wl_fixed_from_int(10), wl_fixed_from_int(10),
                         data_offer);
    data_device->OnDrop();
    data_device->OnLeave();
  });
  Mock::VerifyAndClearExpectations(drop_handler_.get());
  EXPECT_FALSE(drop_handler_->dropped_data());

  // Once the background data fetch completes, the deferred data availability,
  // drop, and leave notifications must be delivered in order.
  {
    ::testing::InSequence seq;
    EXPECT_CALL(*drop_handler_, MockOnDragDataAvailable()).Times(1);
    EXPECT_CALL(*drop_handler_, MockOnDragDrop()).Times(1);
    EXPECT_CALL(*drop_handler_, OnDragLeave()).Times(1);
  }
  start_fetching.RunAndReset();
  WaitForDragDropTasks();
  WaylandTestBase::SyncDisplay();
  Mock::VerifyAndClearExpectations(drop_handler_.get());

  ASSERT_NE(drop_handler_->dropped_data(), nullptr);
  EXPECT_TRUE(drop_handler_->dropped_data()->HasString());
  EXPECT_TRUE(drop_handler_->dropped_data()->HasFile());
  std::optional<std::vector<FileInfo>> filenames =
      drop_handler_->dropped_data()->GetFilenames();
  ASSERT_TRUE(filenames.has_value());
  ASSERT_EQ(filenames->size(), 1u);
  EXPECT_EQ(filenames->front().path.AsUTF8Unsafe(), "/home/user/file");
  EXPECT_FALSE(data_device()->IsDragInProgress());
  EXPECT_EQ(drag_controller_state(), WaylandDataDragController::State::kIdle);
}

// Verifies that if `wl_data_device.drop` arrives while fetching and the fetch
// finishes before `wl_data_device.leave` arrives, the drop is delivered on
// fetch completion and the subsequent leave cleans up the session.
TEST_P(WaylandDataDragControllerTest, DropWhileFetchingDataLeaveAfterFetch) {
  const uint32_t surface_id = window_->root_surface()->get_surface_id();

  EXPECT_CALL(*drop_handler_, OnDragEnter(_, _, _)).Times(1);
  EXPECT_CALL(*drop_handler_, MockDragMotion(_, _, _)).Times(1);
  EXPECT_CALL(*drop_handler_, MockOnDragDataAvailable()).Times(0);
  EXPECT_CALL(*drop_handler_, MockOnDragDrop()).Times(0);
  base::ScopedClosureRunner start_fetching = DeferDataFetching();
  PostToServerAndWait([surface_id](wl::TestWaylandServerThread* server) {
    auto* data_device = server->data_device_manager()->data_device();
    auto* data_offer = data_device->CreateAndSendDataOffer();
    data_offer->OnOffer(
        kMimeTypePlainText,
        ToClipboardData(std::string(kSampleTextForDragAndDrop)));
    data_offer->OnSourceActions(WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);

    auto* surface = server->GetObject<wl::MockSurface>(surface_id);
    data_device->OnEnter(server->GetNextSerial(), surface->resource(),
                         wl_fixed_from_int(10), wl_fixed_from_int(10),
                         data_offer);
    data_device->OnDrop();
  });
  Mock::VerifyAndClearExpectations(drop_handler_.get());

  {
    ::testing::InSequence seq;
    EXPECT_CALL(*drop_handler_, MockOnDragDataAvailable()).Times(1);
    EXPECT_CALL(*drop_handler_, MockOnDragDrop()).Times(1);
  }
  EXPECT_CALL(*drop_handler_, OnDragLeave()).Times(0);
  start_fetching.RunAndReset();
  WaitForDragDropTasks();
  WaylandTestBase::SyncDisplay();
  Mock::VerifyAndClearExpectations(drop_handler_.get());

  ASSERT_NE(drop_handler_->dropped_data(), nullptr);
  EXPECT_EQ(kSampleTextForDragAndDrop16,
            drop_handler_->dropped_data()->GetString());

  EXPECT_CALL(*drop_handler_, OnDragLeave()).Times(1);
  SendDndLeave();
  Mock::VerifyAndClearExpectations(drop_handler_.get());
  EXPECT_FALSE(data_device()->IsDragInProgress());
  EXPECT_EQ(drag_controller_state(), WaylandDataDragController::State::kIdle);
}

// Verifies that destroying the target window while a deferred drop is still
// waiting on async data fetching (even before `wl_data_device.leave` arrives)
// cancels the pending drop cleanly and resets the controller to idle.
TEST_P(WaylandDataDragControllerTest, DestroyWindowWhileDropPending) {
  const uint32_t surface_id = window_->root_surface()->get_surface_id();

  EXPECT_CALL(*drop_handler_, OnDragEnter(_, _, _)).Times(1);
  EXPECT_CALL(*drop_handler_, MockDragMotion(_, _, _)).Times(1);
  EXPECT_CALL(*drop_handler_, MockOnDragDataAvailable()).Times(0);
  EXPECT_CALL(*drop_handler_, MockOnDragDrop()).Times(0);
  EXPECT_CALL(*drop_handler_, OnDragLeave()).Times(0);
  base::ScopedClosureRunner start_fetching = DeferDataFetching();
  PostToServerAndWait([surface_id](wl::TestWaylandServerThread* server) {
    auto* data_device = server->data_device_manager()->data_device();
    auto* data_offer = data_device->CreateAndSendDataOffer();
    data_offer->OnOffer(
        kMimeTypePlainText,
        ToClipboardData(std::string(kSampleTextForDragAndDrop)));
    data_offer->OnOffer(
        kMimeTypeUtf8PlainText,
        ToClipboardData(std::string(kSampleTextForDragAndDrop)));

    auto* surface = server->GetObject<wl::MockSurface>(surface_id);
    data_device->OnEnter(server->GetNextSerial(), surface->resource(),
                         wl_fixed_from_int(0), wl_fixed_from_int(0),
                         data_offer);
    data_device->OnDrop();
  });
  Mock::VerifyAndClearExpectations(drop_handler_.get());

  EXPECT_CALL(*drop_handler_, MockOnDragDataAvailable()).Times(0);
  EXPECT_CALL(*drop_handler_, MockOnDragDrop()).Times(0);
  EXPECT_CALL(*drop_handler_, OnDragLeave()).Times(0);
  window_.reset();
  EXPECT_FALSE(data_device()->IsDragInProgress());
  EXPECT_EQ(drag_controller_state(), WaylandDataDragController::State::kIdle);

  start_fetching.RunAndReset();
  WaitForDragDropTasks();
  SendDndLeave();
  WaylandTestBase::SyncDisplay();
  Mock::VerifyAndClearExpectations(drop_handler_.get());
  EXPECT_FALSE(drop_handler_->dropped_data());
  EXPECT_FALSE(data_device()->IsDragInProgress());
  EXPECT_EQ(drag_controller_state(), WaylandDataDragController::State::kIdle);
}

// Verifies that a new incoming drag arriving while an earlier deferred drop is
// still fetching aborts the stale pending drop and delivers the new drag.
TEST_P(WaylandDataDragControllerTest, NewIncomingDragWhileDropPending) {
  const uint32_t surface_id = window_->root_surface()->get_surface_id();
  constexpr char kSecondText[] = "Second drag payload";

  EXPECT_CALL(*drop_handler_, OnDragEnter(_, _, _)).Times(2);
  EXPECT_CALL(*drop_handler_, MockDragMotion(_, _, _)).Times(2);
  EXPECT_CALL(*drop_handler_, OnDragLeave()).Times(1);
  base::ScopedClosureRunner start_fetching = DeferDataFetching();
  PostToServerAndWait([surface_id,
                       kSecondText](wl::TestWaylandServerThread* server) {
    auto* data_device = server->data_device_manager()->data_device();
    auto* surface = server->GetObject<wl::MockSurface>(surface_id);

    auto* offer_1 = data_device->CreateAndSendDataOffer();
    offer_1->OnOffer(kMimeTypePlainText,
                     ToClipboardData(std::string(kSampleTextForDragAndDrop)));
    data_device->OnEnter(server->GetNextSerial(), surface->resource(),
                         wl_fixed_from_int(5), wl_fixed_from_int(5), offer_1);
    data_device->OnDrop();
    data_device->OnLeave();

    auto* offer_2 = data_device->CreateAndSendDataOffer();
    offer_2->OnOffer(kMimeTypePlainText,
                     ToClipboardData(std::string(kSecondText)));
    data_device->OnEnter(server->GetNextSerial(), surface->resource(),
                         wl_fixed_from_int(15), wl_fixed_from_int(15), offer_2);
    data_device->OnDrop();
    data_device->OnLeave();
  });
  Mock::VerifyAndClearExpectations(drop_handler_.get());

  EXPECT_CALL(*drop_handler_, MockOnDragDataAvailable()).Times(1);
  EXPECT_CALL(*drop_handler_, MockOnDragDrop()).Times(1);
  EXPECT_CALL(*drop_handler_, OnDragLeave()).Times(1);
  start_fetching.RunAndReset();
  WaitForDragDropTasks();
  WaylandTestBase::SyncDisplay();
  Mock::VerifyAndClearExpectations(drop_handler_.get());

  ASSERT_NE(drop_handler_->dropped_data(), nullptr);
  EXPECT_EQ(u"Second drag payload", drop_handler_->dropped_data()->GetString());
  EXPECT_FALSE(data_device()->IsDragInProgress());
  EXPECT_EQ(drag_controller_state(), WaylandDataDragController::State::kIdle);
}

// Verifies that starting an outgoing drag session while an incoming drop is
// pending preserves the in-flight drop if serial validation fails, and aborts
// the pending drop cleanly once serial validation succeeds (even before
// `wl_data_device.leave` arrives).
TEST_P(WaylandDataDragControllerTest, StartSessionWhileDropPending) {
  const uint32_t surface_id = window_->root_surface()->get_surface_id();

  EXPECT_CALL(*drop_handler_, OnDragEnter(_, _, _)).Times(1);
  EXPECT_CALL(*drop_handler_, MockDragMotion(_, _, _)).Times(1);
  base::ScopedClosureRunner start_fetching = DeferDataFetching();
  PostToServerAndWait([surface_id](wl::TestWaylandServerThread* server) {
    auto* data_device = server->data_device_manager()->data_device();
    auto* data_offer = data_device->CreateAndSendDataOffer();
    data_offer->OnOffer(
        kMimeTypePlainText,
        ToClipboardData(std::string(kSampleTextForDragAndDrop)));
    auto* surface = server->GetObject<wl::MockSurface>(surface_id);
    data_device->OnEnter(server->GetNextSerial(), surface->resource(),
                         wl_fixed_from_int(5), wl_fixed_from_int(5),
                         data_offer);
    data_device->OnDrop();
  });
  Mock::VerifyAndClearExpectations(drop_handler_.get());

  // Focus the window without pressing a mouse button so `origin_window` is
  // valid while `GetAndValidateSerialForDrag()` fails. `StartSession()` must
  // reject without cancelling the pending incoming drop.
  SendPointerEnter(window_.get(), &delegate_);
  OSExchangeData outgoing_data;
  outgoing_data.SetString(u"outgoing");
  EXPECT_CALL(*drop_handler_, OnDragLeave()).Times(0);
  EXPECT_FALSE(
      drag_controller()->StartSession(outgoing_data, DragDropTypes::DRAG_COPY,
                                      DragEventSource::kMouse, window()));
  EXPECT_EQ(drag_controller_state(),
            WaylandDataDragController::State::kFetching);
  Mock::VerifyAndClearExpectations(drop_handler_.get());

  // With a valid pointer press serial, `StartSession()` aborts the pending
  // incoming drop and starts the outgoing session (whose server-side
  // `wl_data_device.enter` delivers `u"outgoing"`, while the aborted incoming
  // fetch never delivers its drop).
  SendPointerButton(window_.get(), &delegate_, BTN_LEFT, /*pressed=*/true);
  EXPECT_CALL(*drop_handler_, OnDragLeave()).Times(1);
  EXPECT_TRUE(
      drag_controller()->StartSession(outgoing_data, DragDropTypes::DRAG_COPY,
                                      DragEventSource::kMouse, window()));
  Mock::VerifyAndClearExpectations(drop_handler_.get());

  EXPECT_CALL(*drop_handler_, OnDragEnter(_, _, _)).Times(1);
  EXPECT_CALL(*drop_handler_, MockOnDragDataAvailable()).Times(1);
  EXPECT_CALL(*drop_handler_, MockDragMotion(_, _, _)).Times(1);
  EXPECT_CALL(*drop_handler_, MockOnDragDrop()).Times(0);
  start_fetching.RunAndReset();
  WaitForDragDropTasks();
  WaylandTestBase::SyncDisplay();
  Mock::VerifyAndClearExpectations(drop_handler_.get());
  ASSERT_NE(drop_handler_->dropped_data(), nullptr);
  EXPECT_EQ(u"outgoing", drop_handler_->dropped_data()->GetString());

  EXPECT_CALL(*drop_handler_, OnDragLeave()).Times(1);
  SendDndCancelled();
  Mock::VerifyAndClearExpectations(drop_handler_.get());
  EXPECT_EQ(drag_controller_state(), WaylandDataDragController::State::kIdle);
}

// Verifies that starting a window drag session while an incoming drop is
// pending (after `wl_data_device.leave` has already cleared `drag_delegate_`)
// aborts the stuck pending drop fetch before starting the window drag.
TEST_P(WaylandDataDragControllerTest, StartWindowDragSessionWhileDropPending) {
  const uint32_t surface_id = window_->root_surface()->get_surface_id();

  EXPECT_CALL(*drop_handler_, OnDragEnter(_, _, _)).Times(1);
  EXPECT_CALL(*drop_handler_, MockDragMotion(_, _, _)).Times(1);
  base::ScopedClosureRunner start_fetching = DeferDataFetching();
  PostToServerAndWait([surface_id](wl::TestWaylandServerThread* server) {
    auto* data_device = server->data_device_manager()->data_device();
    auto* data_offer = data_device->CreateAndSendDataOffer();
    data_offer->OnOffer(
        kMimeTypePlainText,
        ToClipboardData(std::string(kSampleTextForDragAndDrop)));
    auto* surface = server->GetObject<wl::MockSurface>(surface_id);
    data_device->OnEnter(server->GetNextSerial(), surface->resource(),
                         wl_fixed_from_int(5), wl_fixed_from_int(5),
                         data_offer);
    data_device->OnDrop();
    data_device->OnLeave();
  });
  Mock::VerifyAndClearExpectations(drop_handler_.get());
  ASSERT_FALSE(connection()->IsDragInProgress());
  ASSERT_EQ(drag_controller_state(),
            WaylandDataDragController::State::kFetching);

  FocusAndPressLeftPointerButton(window_.get(), &delegate_);
  EXPECT_CALL(*drop_handler_, OnDragLeave()).Times(1);
  EXPECT_TRUE(connection()->window_drag_controller()->StartDragSession(
      window_->AsWaylandToplevelWindow(), DragEventSource::kMouse));
  Mock::VerifyAndClearExpectations(drop_handler_.get());
  EXPECT_EQ(drag_controller_state(), WaylandDataDragController::State::kIdle);

  EXPECT_CALL(*drop_handler_, MockOnDragDataAvailable()).Times(0);
  EXPECT_CALL(*drop_handler_, MockOnDragDrop()).Times(0);
  start_fetching.RunAndReset();
  WaitForDragDropTasks();
  Mock::VerifyAndClearExpectations(drop_handler_.get());

  SendDndCancelled();
}

// Regression test for https://crbug.com/1405176.
TEST_P(WaylandDataDragControllerTest, DndActionsToDragOperations) {
  const uint32_t surface_id = window_->root_surface()->get_surface_id();

  // Consume the move event from pointer enter.
  EXPECT_CALL(*drop_handler_, MockDragMotion(_, _, _)).Times(1);
  EXPECT_CALL(*drop_handler_, OnDragEnter(_, _, _)).Times(1);

  PostToServerAndWait([surface_id](wl::TestWaylandServerThread* server) {
    // Place the window onto the output.
    wl::MockSurface* surface = server->GetObject<wl::MockSurface>(surface_id);
    wl_surface_send_enter(surface->resource(), server->output()->resource());

    auto* data_device = server->data_device_manager()->data_device();
    auto* data_offer = data_device->CreateAndSendDataOffer();
    data_offer->OnSourceActions(WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE |
                                WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY |
                                WL_DATA_DEVICE_MANAGER_DND_ACTION_ASK);

    gfx::Point entered_point(10, 10);
    // The server sends an enter event.
    data_device->OnEnter(server->GetNextSerial(), surface->resource(),
                         wl_fixed_from_int(entered_point.x()),
                         wl_fixed_from_int(entered_point.y()), data_offer);
  });
  WaitForDragDropTasks();
  Mock::VerifyAndClearExpectations(drop_handler_.get());

  EXPECT_CALL(*drop_handler_, MockDragMotion(_,
                                             DragDropTypes::DRAG_COPY |
                                                 DragDropTypes::DRAG_MOVE |
                                                 DragDropTypes::DRAG_LINK,
                                             _));
  SendMotionEvent(gfx::Point(10, 10));
}

// Emulate an incoming DnD session, testing that data drag controller gracefully
// handles entered window destruction happening while the data fetching is still
// unfinished. Regression test for https://crbug.com/1400872.
// TODO(b/324541578): Fix threading-related flakiness and re-enabled.
TEST_P(WaylandDataDragControllerTest,
       DISABLED_DestroyWindowWhileFetchingForeignData) {
  auto main_thread_test_task_runnner =
      task_environment_.GetMainThreadTaskRunner();
  ASSERT_TRUE(main_thread_test_task_runnner);
  ASSERT_TRUE(window_);

  EXPECT_CALL(*drop_handler_, OnDragEnter(_, _, _)).Times(1);
  EXPECT_CALL(*drop_handler_, MockDragMotion(_, _, _)).Times(1);

  // None other event expected because the window gets destroyed in the middle
  // of the test.
  EXPECT_CALL(*drop_handler_, MockOnDragDataAvailable()).Times(0);
  EXPECT_CALL(*drop_handler_, OnDragLeave()).Times(0);
  EXPECT_CALL(*drop_handler_, MockOnDragDrop()).Times(0);

  // 3 mime types are offered, which gives as time to hook partial data fetching
  // and destroy the entered window while it's still unfinished, see test
  // closure above for more details.
  PostToServerAndWait([&](wl::TestWaylandServerThread* server) {
    const auto data = ToClipboardData(std::string(kSampleTextForDragAndDrop));
    auto* server_device = server->data_device_manager()->data_device();
    auto* server_offer = server_device->CreateAndSendDataOffer();
    server_offer->OnOffer(kMimeTypePlainText, data);
    server_offer->OnOffer(kMimeTypeUtf8PlainText, data);
    server_offer->OnOffer(kMimeTypeHtml, data);

    const uint32_t surface_id = window_->root_surface()->get_surface_id();
    auto* surface = server->GetObject<wl::MockSurface>(surface_id);
    server_device->OnEnter(server->GetNextSerial(), surface->resource(),
                           wl_fixed_from_int(0), wl_fixed_from_int(0),
                           server_offer);
  });
  ASSERT_EQ(drag_controller(), data_device()->drag_delegate_);

  // Destroy the entered window while the data fetching is ongoing.
  window_.reset();

  // Wait for the full data fetching flow to finish before checking all
  // expectations.
  WaitForDragDropTasks();
  WaylandTestBase::SyncDisplay();

  EXPECT_EQ(drag_controller_state(),
            WaylandDataDragController::State::kStarted);

  SendDndLeave();

  Mock::VerifyAndClearExpectations(drop_handler_.get());
  EXPECT_FALSE(drop_handler_->dropped_data());
  EXPECT_FALSE(data_device()->drag_delegate_);
  EXPECT_EQ(drag_controller_state(), WaylandDataDragController::State::kIdle);
}

// Emulate an incoming DnD session and verifies that data drag controller aborts
// data fetching, if needed, upon wl_data_device.leave.
TEST_P(WaylandDataDragControllerTest, LeaveWindowWhileFetchingData) {
  ASSERT_TRUE(window_);

  EXPECT_CALL(*drop_handler_, OnDragEnter(_, _, _)).Times(1);
  EXPECT_CALL(*drop_handler_, MockDragMotion(_, _, _)).Times(1);
  EXPECT_CALL(*drop_handler_, OnDragLeave()).Times(1);

  // None other event expected because the window gets destroyed in the middle
  // of the test.
  EXPECT_CALL(*drop_handler_, MockOnDragDataAvailable()).Times(0);
  EXPECT_CALL(*drop_handler_, MockOnDragDrop()).Times(0);

  // 3 mime types are offered, which gives as time to hook up partial data
  // fetching and process wl_data_device.leave while it's still ongoing.
  PostToServerAndWait([&](wl::TestWaylandServerThread* server) {
    const auto data = ToClipboardData(std::string(kSampleTextForDragAndDrop));
    auto* server_device = server->data_device_manager()->data_device();
    auto* server_offer = server_device->CreateAndSendDataOffer();
    server_offer->OnOffer(kMimeTypePlainText, data);
    server_offer->OnOffer(kMimeTypeUtf8PlainText, data);
    server_offer->OnOffer(kMimeTypeHtml, data);

    const uint32_t surface_id = window_->root_surface()->get_surface_id();
    auto* surface = server->GetObject<wl::MockSurface>(surface_id);
    server_device->OnEnter(server->GetNextSerial(), surface->resource(),
                           wl_fixed_from_int(0), wl_fixed_from_int(0),
                           server_offer);

    // This should trigger data fetching task cancellation at client side,
    // assuming it is still in progress.
    server_device->OnLeave();
  });

  // Wait for the full data fetching flow and requests/events to finish before
  // checking all expectations.
  WaitForDragDropTasks();
  WaylandTestBase::SyncDisplay();

  Mock::VerifyAndClearExpectations(drop_handler_.get());
  EXPECT_FALSE(drop_handler_->dropped_data());
  EXPECT_FALSE(data_device()->drag_delegate_);
  EXPECT_EQ(drag_controller_state(), WaylandDataDragController::State::kIdle);
}

// Regression test for https://crbug.com/589797300: leaving a session whose
// source never closes its pipe must not block fetching in later sessions.
TEST_P(WaylandDataDragControllerTest, LeaveUnblocksStalledDataFetching) {
  const uint32_t surface_id = window_->root_surface()->get_surface_id();
  EXPECT_CALL(*drop_handler_, OnDragEnter(_, _, _)).Times(2);
  EXPECT_CALL(*drop_handler_, MockDragMotion(_, _, _)).Times(2);
  EXPECT_CALL(*drop_handler_, MockOnDragDataAvailable()).Times(1);
  EXPECT_CALL(*drop_handler_, MockOnDragDrop()).Times(1);
  EXPECT_CALL(*drop_handler_, OnDragLeave()).Times(2);

  // The first source keeps the write end of its pipe open and never writes.
  // Use `no_nested_runloops=false` so PostToServerAndWait() synchronizes via
  // SyncDisplay() without calling TaskEnvironment::RunUntilIdle() while the
  // ThreadPool fetch task is intentionally stalled.
  std::vector<base::ScopedFD> stalled_fds;
  PostToServerAndWait(
      [&](wl::TestWaylandServerThread* server) {
        auto* data_device = server->data_device_manager()->data_device();
        auto* data_offer = data_device->CreateAndSendDataOffer();
        data_offer->set_receive_callback(base::BindLambdaForTesting(
            [&](const std::string& mime_type, base::ScopedFD fd) {
              stalled_fds.push_back(std::move(fd));
            }));
        data_offer->OnOffer(kMimeTypePlainText, ToClipboardData(std::string()));
        auto* surface = server->GetObject<wl::MockSurface>(surface_id);
        data_device->OnEnter(server->GetNextSerial(), surface->resource(),
                             wl_fixed_from_int(10), wl_fixed_from_int(10),
                             data_offer);
      },
      /*no_nested_runloops=*/false);
  PostToServerAndWait(
      [&](wl::TestWaylandServerThread* server) {
        EXPECT_EQ(stalled_fds.size(), 1u);
        server->data_device_manager()->data_device()->OnLeave();
      },
      /*no_nested_runloops=*/false);

  // A subsequent well-behaved session must still deliver its drop.
  PostToServerAndWait(
      [surface_id](wl::TestWaylandServerThread* server) {
        auto* data_device = server->data_device_manager()->data_device();
        auto* data_offer = data_device->CreateAndSendDataOffer();
        data_offer->OnOffer(
            kMimeTypePlainText,
            ToClipboardData(std::string(kSampleTextForDragAndDrop)));
        data_offer->OnSourceActions(WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);
        auto* surface = server->GetObject<wl::MockSurface>(surface_id);
        data_device->OnEnter(server->GetNextSerial(), surface->resource(),
                             wl_fixed_from_int(10), wl_fixed_from_int(10),
                             data_offer);
        data_device->OnDrop();
        data_device->OnLeave();
      },
      /*no_nested_runloops=*/false);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return drop_handler_->dropped_data() != nullptr; }));
  WaylandTestBase::SyncDisplay();
  Mock::VerifyAndClearExpectations(drop_handler_.get());

  ASSERT_NE(drop_handler_->dropped_data(), nullptr);
  EXPECT_EQ(drop_handler_->dropped_data()->GetString(), sample_text_for_dnd());
  EXPECT_EQ(drag_controller_state(), WaylandDataDragController::State::kIdle);
}

// Verifies that duplicate offered MIME types are deduplicated on the offer so
// each type is requested and fetched only once.
TEST_P(WaylandDataDragControllerTest, DeduplicatesOfferedMimeTypes) {
  const uint32_t surface_id = window_->root_surface()->get_surface_id();
  EXPECT_CALL(*drop_handler_, OnDragEnter(_, _, _)).Times(1);
  EXPECT_CALL(*drop_handler_, MockDragMotion(_, _, _)).Times(1);
  EXPECT_CALL(*drop_handler_, MockOnDragDataAvailable()).Times(1);
  EXPECT_CALL(*drop_handler_, MockOnDragDrop()).Times(1);
  EXPECT_CALL(*drop_handler_, OnDragLeave()).Times(1);

  int receive_count = 0;
  base::ScopedClosureRunner start_fetching = DeferDataFetching();
  PostToServerAndWait([&](wl::TestWaylandServerThread* server) {
    auto* data_device = server->data_device_manager()->data_device();
    auto* data_offer = data_device->CreateAndSendDataOffer();
    data_offer->set_receive_callback(base::BindLambdaForTesting(
        [&](const std::string& mime_type, base::ScopedFD fd) {
          ++receive_count;
          EXPECT_EQ(mime_type, kMimeTypePlainText);
          EXPECT_TRUE(
              base::WriteFileDescriptor(fd.get(), kSampleTextForDragAndDrop));
        }));
    data_offer->OnOffer(kMimeTypePlainText, ToClipboardData(std::string()));
    data_offer->OnOffer(kMimeTypePlainText, ToClipboardData(std::string()));
    data_offer->OnSourceActions(WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);
    auto* surface = server->GetObject<wl::MockSurface>(surface_id);
    data_device->OnEnter(server->GetNextSerial(), surface->resource(),
                         wl_fixed_from_int(10), wl_fixed_from_int(10),
                         data_offer);
    data_device->OnDrop();
    data_device->OnLeave();
  });
  ASSERT_TRUE(data_offer());
  EXPECT_EQ(data_offer()->mime_types(),
            std::vector<std::string>{kMimeTypePlainText});

  start_fetching.RunAndReset();
  WaitForDragDropTasks();
  WaylandTestBase::SyncDisplay();
  Mock::VerifyAndClearExpectations(drop_handler_.get());

  EXPECT_EQ(receive_count, 1);
  ASSERT_NE(drop_handler_->dropped_data(), nullptr);
  EXPECT_EQ(drop_handler_->dropped_data()->GetString(), sample_text_for_dnd());
}

// Verifies that cancelling the session re-entrantly from OnDragDataAvailable()
// suppresses dispatching any deferred drop or leave for the cancelled fetch.
TEST_P(WaylandDataDragControllerTest,
       CancelSessionDuringOnDragDataAvailableSkipsPendingDrop) {
  const uint32_t surface_id = window_->root_surface()->get_surface_id();
  EXPECT_CALL(*drop_handler_, OnDragEnter(_, _, _)).Times(1);
  EXPECT_CALL(*drop_handler_, MockDragMotion(_, _, _)).Times(1);
  base::ScopedClosureRunner start_fetching = DeferDataFetching();
  PostToServerAndWait([surface_id](wl::TestWaylandServerThread* server) {
    auto* data_device = server->data_device_manager()->data_device();
    auto* data_offer = data_device->CreateAndSendDataOffer();
    data_offer->OnOffer(
        kMimeTypePlainText,
        ToClipboardData(std::string(kSampleTextForDragAndDrop)));
    data_offer->OnSourceActions(WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);
    auto* surface = server->GetObject<wl::MockSurface>(surface_id);
    data_device->OnEnter(server->GetNextSerial(), surface->resource(),
                         wl_fixed_from_int(10), wl_fixed_from_int(10),
                         data_offer);
    data_device->OnDrop();
    data_device->OnLeave();
  });
  Mock::VerifyAndClearExpectations(drop_handler_.get());

  EXPECT_CALL(*drop_handler_, MockOnDragDataAvailable()).WillOnce([this]() {
    drag_controller()->CancelSession();
  });
  EXPECT_CALL(*drop_handler_, MockOnDragDrop()).Times(0);
  EXPECT_CALL(*drop_handler_, OnDragLeave()).Times(1);

  start_fetching.RunAndReset();
  WaitForDragDropTasks();
  WaylandTestBase::SyncDisplay();
  Mock::VerifyAndClearExpectations(drop_handler_.get());
  EXPECT_EQ(drag_controller_state(), WaylandDataDragController::State::kIdle);
}

// Regression test for https://crbug.com/589797300: a source may fill a later
// pipe before closing an earlier one (e.g: GTK), so pipes must be drained
// concurrently rather than one at a time.
TEST_P(WaylandDataDragControllerTest, FetchesOfferedDataConcurrently) {
  const uint32_t surface_id = window_->root_surface()->get_surface_id();
  EXPECT_CALL(*drop_handler_, OnDragEnter(_, _, _)).Times(1);
  EXPECT_CALL(*drop_handler_, MockDragMotion(_, _, _)).Times(1);
  EXPECT_CALL(*drop_handler_, MockOnDragDataAvailable()).Times(1);
  EXPECT_CALL(*drop_handler_, MockOnDragDrop()).Times(1);
  EXPECT_CALL(*drop_handler_, OnDragLeave()).Times(1);

  // Larger than the default pipe buffer size, so that writing it blocks until
  // the client reads it.
  const std::string html(256 * 1024, 'a');
  base::ScopedFD text_fd;
  PostToServerAndWait([&](wl::TestWaylandServerThread* server) {
    auto* data_device = server->data_device_manager()->data_device();
    auto* data_offer = data_device->CreateAndSendDataOffer();
    data_offer->set_receive_callback(base::BindLambdaForTesting(
        [&](const std::string& mime_type, base::ScopedFD fd) {
          if (mime_type == kMimeTypePlainText) {
            EXPECT_TRUE(
                base::WriteFileDescriptor(fd.get(), kSampleTextForDragAndDrop));
            text_fd = std::move(fd);
            return;
          }
          // The text pipe is closed only once the html one is fully written.
          EXPECT_TRUE(base::WriteFileDescriptor(fd.get(), html));
          text_fd.reset();
        }));
    data_offer->OnOffer(kMimeTypePlainText, ToClipboardData(std::string()));
    data_offer->OnOffer(kMimeTypeHtml, ToClipboardData(std::string()));
    data_offer->OnSourceActions(WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);
    auto* surface = server->GetObject<wl::MockSurface>(surface_id);
    data_device->OnEnter(server->GetNextSerial(), surface->resource(),
                         wl_fixed_from_int(10), wl_fixed_from_int(10),
                         data_offer);
    data_device->OnDrop();
    data_device->OnLeave();
  });
  WaitForDragDropTasks();
  WaylandTestBase::SyncDisplay();
  Mock::VerifyAndClearExpectations(drop_handler_.get());

  ASSERT_NE(drop_handler_->dropped_data(), nullptr);
  EXPECT_EQ(drop_handler_->dropped_data()->GetString(), sample_text_for_dnd());
  EXPECT_TRUE(drop_handler_->dropped_data()->HasHtml());
}

// Cursor position should be updated during a (outgoing) drag with mouse.
TEST_P(WaylandDataDragControllerTest,
       CursorPositionShouldBeUpdatedDuringMouseDrag) {
  FocusAndPressLeftPointerButton(window_.get(), &delegate_);

  // Post an asynchronously task that runs once the drag session gets started.
  ScheduleTestTask(base::BindLambdaForTesting([&]() {
    auto* cursor_position = connection()->wayland_cursor_position();
    ASSERT_TRUE(cursor_position);

    // Forcibly update the cursor position before sending motion event.
    cursor_position->OnCursorPositionChanged(gfx::Point(1, 2));

    // Send a drag motion and see if cursor position is updated.
    SendDndMotion(gfx::Point(10, 11));
    WaitForDragDropTasks();
    // Cursor and pointer positions should be updated.
    auto* pointer_delegate = drag_controller()->pointer_delegate();
    EXPECT_EQ(gfx::Point(10, 11), cursor_position->GetCursorSurfacePoint());
    EXPECT_EQ(gfx::PointF(10, 11), pointer_delegate->GetPointerLocation());

    SendDndLeave();
    SendDndCancelled();
  }));

  RunMouseDragWithSampleData(
      window_.get(), DragDropTypes::DRAG_COPY | DragDropTypes::DRAG_MOVE);
}

// Cursor position should not be updated during a (outgoing) drag with touch.
TEST_P(WaylandDataDragControllerTest,
       CursorPositionShouldNotBeUpdatedDuringTouchDrag) {
  SendTouchDown(window_.get(), &delegate_, 1, gfx::Point(0, 0));

  // Post an asynchronously task that runs once the drag session gets started.
  ScheduleTestTask(base::BindLambdaForTesting([&]() {
    auto* cursor_position = connection()->wayland_cursor_position();
    ASSERT_TRUE(cursor_position);

    // Forcibly update the touch position before sending drag motion event.
    cursor_position->OnTouchPositionChanged(gfx::Point(1, 2));

    // Send a drag motion and see if cursor position is updated.
    SendDndMotion(gfx::Point(10, 11));
    WaitForDragDropTasks();
    // Cursor position should be the same as before.
    EXPECT_EQ(gfx::Point(1, 2), cursor_position->GetCursorSurfacePoint());

    SendDndLeave();
    SendDndCancelled();
  }));

  RunTouchDragWithSampleData(
      window_.get(), DragDropTypes::DRAG_COPY | DragDropTypes::DRAG_MOVE);
}

// Regression test for https://crbug.com/336449364.
TEST_P(WaylandDataDragControllerTest, OutgoingSessionWithoutDndFinished) {
  FocusAndPressLeftPointerButton(window_.get(), &delegate_);

  // Once the drag session effectively starts at server-side, emulate a
  // data_source.dnd_drop_performed without its subsequent dnd_finished.
  ScheduleTestTask(
      base::BindLambdaForTesting([&]() { SendDndDropPerformed(); }));

  // Start the drag session, which spins a nested message loop, and ensure it
  // quits even without wl_data_source.dnd_finished. In which case, the expected
  // side effect is drag controller's internal state left inconsistent, ie: not
  // reset to `kIdle`.
  RunMouseDragWithSampleData(
      window_.get(), DragDropTypes::DRAG_COPY | DragDropTypes::DRAG_MOVE);
  EXPECT_NE(drag_controller_state(), WaylandDataDragController::State::kIdle);

  // Then ensure that, even after such server-side bogus drag events flow,
  // subsequent drag requests are rejected while the previous drag is in
  // progress.
  FocusAndPressLeftPointerButton(window_.get(), &delegate_);
  OSExchangeData os_exchange_data;
  os_exchange_data.SetHtml(sample_text_for_dnd(), {});
  bool started = drag_controller()->StartSession(
      os_exchange_data, DragDropTypes::DRAG_COPY | DragDropTypes::DRAG_MOVE,
      DragEventSource::kMouse, window());
  WaylandTestBase::SyncDisplay();
  ASSERT_FALSE(started);

  SendDndFinished();
  EXPECT_EQ(drag_controller_state(), WaylandDataDragController::State::kIdle);
}

TEST_P(WaylandDataDragControllerTest, ScaleEnterAndMotionEventsLocation) {
  ASSERT_TRUE(connection_->IsUiScaleEnabled());

  // Set font scale to 1.25.
  EXPECT_CALL(delegate_, OnBoundsChanged(_)).Times(1);
  ASSERT_TRUE(connection_->window_manager());
  connection_->window_manager()->SetFontScale(1.25f);
  Mock::VerifyAndClearExpectations(&delegate_);
  EXPECT_EQ(window_->applied_state().ui_scale, 1.25f);
  EXPECT_EQ(window_->applied_state().window_scale, 1.0f);

  // Emulate a incoming dnd entering `window_` with location (0, 100).
  const uint32_t surface_id = window_->root_surface()->get_surface_id();
  // As ui_scale is 1.25, the expected first drag motion location is (0, 80).
  EXPECT_CALL(*drop_handler_,
              MockDragMotion(PointFNear(gfx::PointF(0, 80)), _, _));
  PostToServerAndWait([surface_id, location = gfx::Point(0, 100),
                       mime_type_text = std::string(kMimeTypePlainText),
                       sample_text = std::string(kSampleTextForDragAndDrop)](
                          wl::TestWaylandServerThread* server) {
    auto* data_device = server->data_device_manager()->data_device();
    auto* data_offer = data_device->CreateAndSendDataOffer();
    CHECK(data_offer);
    // Emulate a new text dnd offer.
    data_offer->OnOffer(mime_type_text, ToClipboardData(sample_text));
    // Send wl_data_device.enter with dip location (10, 10)
    wl::MockSurface* surface = server->GetObject<wl::MockSurface>(surface_id);
    data_device->OnEnter(server->GetNextSerial(), surface->resource(),
                         wl_fixed_from_int(location.x()),
                         wl_fixed_from_int(location.y()), data_offer);
  });
  WaitForDragDropTasks();
  Mock::VerifyAndClearExpectations(drop_handler_.get());

  // Ensure a subsequent motion event location also gets properly scaled.
  EXPECT_CALL(*drop_handler_,
              MockDragMotion(PointFNear(gfx::PointF(160, 160)), _, _));
  SendMotionEvent(gfx::Point(200, 200));
  Mock::VerifyAndClearExpectations(drop_handler_.get());

  SendDndLeave();
}

// Verifies that the drag icon offset, which is in UI DIP, is converted to
// surface-local coordinates, ie: Wayland DIP, when ui_scale != 1, eg: with
// GNOME's "Large Text" accessibility setting. Otherwise, the drag icon is
// shifted relative to the cursor.
TEST_P(WaylandDataDragControllerTest, UiScale_DragIconOffset) {
  ASSERT_TRUE(connection_->IsUiScaleEnabled());
  EXPECT_CALL(delegate_, OnBoundsChanged(_)).Times(1);
  connection_->window_manager()->SetFontScale(1.25f);
  Mock::VerifyAndClearExpectations(&delegate_);
  ASSERT_EQ(1.25f, window_->applied_state().ui_scale);
  ASSERT_EQ(1.0f, window_->applied_state().window_scale);

  FocusAndPressLeftPointerButton(window_.get(), &delegate_);

  // A 100x40 UI DIP drag image, rendered at the 1.25 device scale factor.
  SkBitmap bitmap;
  bitmap.allocN32Pixels(125, 50);
  bitmap.eraseColor(SK_ColorRED);
  const gfx::ImageSkia image = gfx::ImageSkia::CreateFromBitmap(bitmap, 1.25f);
  OSExchangeData os_exchange_data;
  os_exchange_data.SetString(sample_text_for_dnd());
  os_exchange_data.provider().SetDragImage(image, gfx::Vector2d(80, 20));
  ASSERT_TRUE(drag_controller()->StartSession(
      os_exchange_data, DragDropTypes::DRAG_COPY, DragEventSource::kMouse,
      window()));
  WaylandTestBase::SyncDisplay();

  // The drag image offset is 80,20 in UI DIP, ie: 100,25 in Wayland DIP.
  const uint32_t icon_surface_id = drag_icon_surface_id();
  PostToServerAndWait([icon_surface_id](wl::TestWaylandServerThread* server) {
    auto* icon_surface = server->GetObject<wl::MockSurface>(icon_surface_id);
    ASSERT_TRUE(icon_surface);
    EXPECT_EQ(gfx::Vector2d(-100, -25), icon_surface->attach_offset());
  });

  // Ensure the offset passed to UpdateDragImage() also gets converted: 40,8 in
  // UI DIP is 50,10 in Wayland DIP. wl_surface.attach's x and y are relative
  // to the current offset, ie: -100,-25.
  drag_controller()->UpdateDragImage(image, gfx::Vector2d(40, 8));
  WaylandTestBase::SyncDisplay();
  PostToServerAndWait([icon_surface_id](wl::TestWaylandServerThread* server) {
    auto* icon_surface = server->GetObject<wl::MockSurface>(icon_surface_id);
    ASSERT_TRUE(icon_surface);
    EXPECT_EQ(gfx::Vector2d(50, 15), icon_surface->attach_offset());
  });
}

TEST_P(WaylandDataDragControllerTest,
       RejectReentrantStartSessionDuringWindowDrag) {
  FocusAndPressLeftPointerButton(window_.get(), &delegate_);

  OSExchangeData window_drag_data(
      OSExchangeDataProviderFactory::CreateProvider());
  window_drag_data.SetPickledData(
      ClipboardFormatType::CustomPlatformType(kMimeTypeWindowDrag), {});

  // Start window drag session on window 1.
  bool started = drag_controller()->StartSession(
      window_drag_data, DragDropTypes::DRAG_MOVE, DragEventSource::kMouse,
      window());
  ASSERT_TRUE(started);
  EXPECT_TRUE(drag_controller()->IsDragInProgress());

  // Create a second window to simulate the destination window.
  MockWaylandPlatformWindowDelegate delegate_2(connection_.get());
  EXPECT_CALL(delegate_2, OnAcceleratedWidgetAvailable(_)).Times(1);
  auto window_2 = CreateWaylandWindowWithParams(
      PlatformWindowType::kWindow, gfx::Rect(100, 100, 300, 300), &delegate_2);

  // Destroy window 1 as all tabs are detached.
  window_.reset();
  EXPECT_TRUE(drag_controller()->IsDragInProgress());

  // From window 2, attempt to start a second drag session while the window drag
  // is still active.
  FocusAndPressLeftPointerButton(window_2.get(), &delegate_2);
  OSExchangeData attacker_data;
  attacker_data.SetString(u"payload");
  bool second_started =
      drag_controller()->StartSession(attacker_data, DragDropTypes::DRAG_COPY,
                                      DragEventSource::kMouse, window_2.get());

  // The re-entrant session request should be rejected, preserving the active
  // window drag session.
  EXPECT_FALSE(second_started);
  EXPECT_TRUE(drag_controller()->IsDragInProgress());

  drag_controller()->CancelSession();
  EXPECT_FALSE(drag_controller()->IsDragInProgress());
}

// The compositor owns the touch sequence once a touch-sourced drag starts and
// typically ends it without sending wl_touch.up to the client. Verify that the
// touch point does not stay live, and that the platform window delegate is
// told the touch sequence is over.
TEST_P(WaylandDataDragControllerTest, TouchDragEndsTouchSequence) {
  SendTouchDown(window_.get(), &delegate_, 1, {10, 10});
  ASSERT_EQ(1u, connection_->event_source()->GetActiveTouchPointIds().size());

  std::vector<EventType> touch_events;
  EXPECT_CALL(delegate_, DispatchEvent(_))
      .WillRepeatedly([&touch_events](Event* event) {
        if (event->IsTouchEvent()) {
          touch_events.push_back(event->type());
        }
      });

  ScheduleTestTask(base::BindLambdaForTesting([&]() {
    SendDndDropPerformed();
    SendDndFinished();
  }));
  RunTouchDragWithSampleData(window_.get(), DragDropTypes::DRAG_COPY);

  EXPECT_TRUE(connection_->event_source()->GetActiveTouchPointIds().empty());
  EXPECT_THAT(touch_events, ::testing::ElementsAre(EventType::kTouchCancelled));
}

// A touch sequence that begins and ends while a mouse drag is in progress must
// be seen to end by the platform window delegate, either through its release
// or a cancellation, so that no touch stays active above Ozone.
TEST_P(WaylandDataDragControllerTest, TouchDuringMouseDragEndsTouchSequence) {
  FocusAndPressLeftPointerButton(window_.get(), &delegate_);

  std::vector<EventType> touch_events;
  EXPECT_CALL(delegate_, DispatchEvent(_))
      .WillRepeatedly([&touch_events](Event* event) {
        if (event->IsTouchEvent()) {
          touch_events.push_back(event->type());
        }
      });

  ScheduleTestTask(base::BindLambdaForTesting([&]() {
    // Ensure wl_data_device.enter has been received, ie: the drag session has
    // effectively started.
    WaylandTestBase::SyncDisplay();
    SendTouchDown(window_.get(), &delegate_, 1, {10, 10});
    SendTouchUp(1);
    SendDndDropPerformed();
    SendDndFinished();
  }));
  RunMouseDragWithSampleData(window_.get(), DragDropTypes::DRAG_COPY);

  EXPECT_TRUE(connection_->event_source()->GetActiveTouchPointIds().empty());
  ASSERT_EQ(2u, touch_events.size());
  EXPECT_EQ(EventType::kTouchPressed, touch_events[0]);
  EXPECT_THAT(touch_events[1], ::testing::AnyOf(EventType::kTouchReleased,
                                                EventType::kTouchCancelled));
}

// Releasing pressed pointer buttons when a drag ends after wl_pointer.leave
// must not leave the origin window falsely pointer-focused (e.g. when the drop
// lands on the desktop or another application with no subsequent enter).
TEST_P(WaylandDataDragControllerTest,
       CancelDragAfterPointerLeaveDoesNotRestorePointerFocus) {
  FocusAndPressLeftPointerButton(window_.get(), &delegate_);
  ASSERT_EQ(window_.get(),
            connection_->window_manager()->GetCurrentPointerFocusedWindow());

  ScheduleTestTask(base::BindLambdaForTesting([&]() {
    SendPointerLeave(window_.get(), &delegate_);
    ASSERT_EQ(nullptr,
              connection_->window_manager()->GetCurrentPointerFocusedWindow());
    EXPECT_CALL(*drop_handler(), OnDragLeave).Times(1);
    EXPECT_CALL(drag_finished_callback_, Run(DragOperation::kNone)).Times(1);
    SendDndCancelled();
  }));

  RunMouseDragWithSampleData(window_.get(), DragDropTypes::DRAG_COPY);

  EXPECT_EQ(nullptr,
            connection_->window_manager()->GetCurrentPointerFocusedWindow());
}

INSTANTIATE_TEST_SUITE_P(XdgVersionStableTest,
                         WaylandDataDragControllerTest,
                         Values(wl::ServerConfig{}));

}  // namespace ui
