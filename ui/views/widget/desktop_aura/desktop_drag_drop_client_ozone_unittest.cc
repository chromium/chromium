// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/widget/desktop_aura/desktop_drag_drop_client_ozone.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/aura/client/cursor_client.h"
#include "ui/aura/client/drag_drop_client.h"
#include "ui/aura/client/drag_drop_delegate.h"
#include "ui/aura/env.h"
#include "ui/aura/env_input_state_controller.h"
#include "ui/aura/test/test_window_delegate.h"
#include "ui/aura/window.h"
#include "ui/aura/window_event_dispatcher.h"
#include "ui/aura/window_tree_host.h"
#include "ui/base/cursor/mojom/cursor_type.mojom-shared.h"
#include "ui/base/cursor/platform_cursor.h"
#include "ui/base/data_transfer_policy/data_transfer_endpoint.h"
#include "ui/base/data_transfer_policy/data_transfer_policy_controller.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom.h"
#include "ui/base/dragdrop/os_exchange_data.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/compositor/layer_type.h"
#include "ui/events/event.h"
#include "ui/events/event_utils.h"
#include "ui/events/pointer_details.h"
#include "ui/events/test/event_generator.h"
#include "ui/platform_window/platform_window.h"
#include "ui/platform_window/wm/wm_drag_handler.h"
#include "ui/platform_window/wm/wm_drop_handler.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/view.h"
#include "ui/views/views_delegate.h"
#include "ui/views/widget/desktop_aura/desktop_native_widget_aura.h"
#include "ui/views/widget/desktop_aura/desktop_window_tree_host_platform.h"
#include "ui/views/window/dialog_delegate.h"
#include "url/gurl.h"

namespace views {
namespace {

using ::ui::mojom::DragEventSource;
using ::ui::mojom::DragOperation;

// Platforms have different approaches to handling window coordinates.  For
// instance, Wayland doesn't use window origin (it is always zero) and treats
// coordinates of pointer events as local ones (always within the window), but
// X11 1) uses the origin and may adjust it so that a window gets non-zero
// origin, see X11Window::OnConfigureEvent(), and 2) treats mouse coordinates as
// global ones, so that the event may be considered being 'outside the window'
// and discarded, which will make some tests in this suite failing.
//
// To ensure the drag to be always started within the drag widget, we choose
// size of the drag widget and location so that the location stays within the
// widget, even if the platform adjusts its position.
//
// See crbug.com/1119787
constexpr gfx::Rect kDragWidgetBounds{200, 200};
constexpr gfx::PointF kStartDragLocation{100, 100};

class FakePlatformWindow : public ui::PlatformWindow, public ui::WmDragHandler {
 public:
  FakePlatformWindow() { SetWmDragHandler(this, this); }

  FakePlatformWindow(const FakePlatformWindow&) = delete;
  FakePlatformWindow& operator=(const FakePlatformWindow&) = delete;

  ~FakePlatformWindow() override = default;

  void set_modifiers(int modifiers) { modifiers_ = modifiers; }

  // ui::PlatformWindow
  void Show(bool inactive) override {}
  void Hide() override {}
  void Close() override {}
  bool IsVisible() const override { return true; }
  void PrepareForShutdown() override {}
  void SetBoundsInPixels(const gfx::Rect& bounds) override {}
  gfx::Rect GetBoundsInPixels() const override { return gfx::Rect(); }
  void SetBoundsInDIP(const gfx::Rect& bounds) override {}
  gfx::Rect GetBoundsInDIP() const override { return gfx::Rect(); }
  void SetTitle(const std::u16string& title) override {}
  void SetCapture() override {}
  void ReleaseCapture() override {}
  bool HasCapture() const override { return false; }
  void SetFullscreen(bool fullscreen, int64_t target_display_id) override {}
  void Maximize() override {}
  void Minimize() override {}
  void Restore() override {}
  ui::PlatformWindowState GetPlatformWindowState() const override {
    return ui::PlatformWindowState::kNormal;
  }
  void Activate() override {}
  void Deactivate() override {}
  void SetCursor(scoped_refptr<ui::PlatformCursor> cursor) override {}
  void MoveCursorTo(const gfx::Point& location) override {}
  void ConfineCursorToBounds(const gfx::Rect& bounds) override {}
  void SetRestoredBoundsInDIP(const gfx::Rect& bounds) override {}
  gfx::Rect GetRestoredBoundsInDIP() const override { return gfx::Rect(); }
  void SetUseNativeFrame(bool use_native_frame) override {}
  bool ShouldUseNativeFrame() const override { return false; }
  void SetWindowIcons(const gfx::ImageSkia& window_icon,
                      const gfx::ImageSkia& app_icon) override {}
  void SizeConstraintsChanged() override {}

  // ui::WmDragHandler
  bool StartDrag(const OSExchangeData& data,
                 int operation,
                 DragEventSource source,
                 std::optional<ui::PointerId> touch_id,
                 gfx::NativeCursor cursor,
                 bool can_grab_pointer,
                 base::OnceClosure drag_started_callback,
                 WmDragHandler::DragFinishedCallback drag_finished_callback,
                 WmDragHandler::LocationDelegate* delegate) override {
    last_touch_id_ = touch_id;
    if (start_drag_fails_) {
      return false;
    }
    drag_started_callback_ = std::move(drag_started_callback);
    drag_finished_callback_ = std::move(drag_finished_callback);
    source_data_ = std::make_unique<OSExchangeData>(data.provider().Clone());
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&FakePlatformWindow::ProcessDrag, base::Unretained(this),
                       std::move(source_data_), operation));

    base::RunLoop run_loop;
    drag_loop_quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
    return true;
  }

  void CancelDrag() override { drag_loop_quit_closure_.Run(); }

  void UpdateDragImage(const gfx::ImageSkia& image,
                       const gfx::Vector2d& offset) override {}

  void OnDragEnter(const gfx::PointF& point,
                   std::unique_ptr<OSExchangeData> data,
                   int operation) {
    ui::WmDropHandler* drop_handler = ui::GetWmDropHandler(*this);
    if (!drop_handler) {
      return;
    }
    drop_handler->OnDragEnter(point, operation, modifiers_);
    drop_handler->OnDragDataAvailable(std::move(data));
  }

  int OnDragMotion(const gfx::PointF& point, int operation) {
    ui::WmDropHandler* drop_handler = ui::GetWmDropHandler(*this);
    if (!drop_handler) {
      return 0;
    }

    return drop_handler->OnDragMotion(point, operation, modifiers_);
  }

  void OnDragDrop() {
    ui::WmDropHandler* drop_handler = ui::GetWmDropHandler(*this);
    if (!drop_handler) {
      return;
    }
    drop_handler->OnDragDrop(modifiers_);
  }

  void OnDragLeave() {
    ui::WmDropHandler* drop_handler = ui::GetWmDropHandler(*this);
    if (!drop_handler) {
      return;
    }
    drop_handler->OnDragLeave();
  }

  void set_callback_during_drag(base::RepeatingClosure callback) {
    callback_during_drag_ = std::move(callback);
  }

  void set_callback_after_drag_finished(base::RepeatingClosure callback) {
    callback_after_drag_finished_ = std::move(callback);
  }

  void set_start_drag_fails(bool fail) { start_drag_fails_ = fail; }

  std::optional<ui::PointerId> last_touch_id() const { return last_touch_id_; }

  void CloseDrag(DragOperation operation) {
    std::move(drag_finished_callback_).Run(operation);
    if (callback_after_drag_finished_) {
      callback_after_drag_finished_.Run();
    }
    drag_loop_quit_closure_.Run();
  }

  void ProcessDrag(std::unique_ptr<OSExchangeData> data, int operation) {
    std::move(drag_started_callback_).Run();
    OnDragEnter(kStartDragLocation, std::move(data), operation);
    if (callback_during_drag_) {
      callback_during_drag_.Run();
    }
    int updated_operation = OnDragMotion(kStartDragLocation, operation);
    OnDragDrop();
    OnDragLeave();
    CloseDrag(ui::PreferredDragOperation(updated_operation));
  }

 private:
  base::OnceClosure drag_started_callback_;
  WmDragHandler::DragFinishedCallback drag_finished_callback_;
  std::unique_ptr<ui::OSExchangeData> source_data_;
  base::RepeatingClosure drag_loop_quit_closure_;
  base::RepeatingClosure callback_during_drag_;
  base::RepeatingClosure callback_after_drag_finished_;
  bool start_drag_fails_ = false;
  std::optional<ui::PointerId> last_touch_id_;
  int modifiers_ = 0;
};

// DragDropDelegate which counts the number of each type of drag-drop event.
class FakeDragDropDelegate : public aura::client::DragDropDelegate {
 public:
  FakeDragDropDelegate() = default;

  FakeDragDropDelegate(const FakeDragDropDelegate&) = delete;
  FakeDragDropDelegate& operator=(const FakeDragDropDelegate&) = delete;

  ~FakeDragDropDelegate() override = default;

  int num_enters() const { return num_enters_; }
  int num_updates() const { return num_updates_; }
  int num_exits() const { return num_exits_; }
  int num_drops() const { return num_drops_; }
  int last_event_flags() const { return last_event_flags_; }
  ui::OSExchangeData* received_data() const { return received_data_.get(); }

  void SetOperation(DragOperation operation) {
    destination_operation_ = operation;
  }

  void SetEndpoint(ui::DataTransferEndpoint endpoint) {
    data_endpoint_ = std::move(endpoint);
  }

  void set_on_enter_callback(base::RepeatingClosure callback) {
    on_enter_callback_ = std::move(callback);
  }

  void set_on_drop_callback(base::RepeatingClosure callback) {
    on_drop_callback_ = std::move(callback);
  }

 private:
  // aura::client::DragDropDelegate:
  void OnDragEntered(const ui::DropTargetEvent& event) override {
    ++num_enters_;
    last_event_flags_ = event.flags();
    if (on_enter_callback_) {
      on_enter_callback_.Run();
    }
  }

  aura::client::DragUpdateInfo OnDragUpdated(
      const ui::DropTargetEvent& event) override {
    ++num_updates_;
    last_event_flags_ = event.flags();

    return aura::client::DragUpdateInfo(
        static_cast<int>(destination_operation_), data_endpoint_);
  }

  void OnDragExited() override { ++num_exits_; }

  DropCallback GetDropCallback(const ui::DropTargetEvent& event) override {
    last_event_flags_ = event.flags();
    return base::BindOnce(&FakeDragDropDelegate::PerformDrop,
                          weak_factory_.GetWeakPtr());
  }

  void PerformDrop(std::unique_ptr<ui::OSExchangeData> data,
                   ui::mojom::DragOperation& output_drag_op,
                   std::unique_ptr<ui::LayerTreeOwner> drag_image_layer_owner) {
    ++num_drops_;
    received_data_ = std::move(data);
    output_drag_op = destination_operation_;
    if (on_drop_callback_) {
      on_drop_callback_.Run();
    }
  }

  int num_enters_ = 0;
  int num_updates_ = 0;
  int num_exits_ = 0;
  int num_drops_ = 0;
  std::unique_ptr<ui::OSExchangeData> received_data_;
  DragOperation destination_operation_;
  ui::DataTransferEndpoint data_endpoint_{ui::EndpointType::kDefault};
  int last_event_flags_ = ui::EF_NONE;
  base::RepeatingClosure on_enter_callback_;
  base::RepeatingClosure on_drop_callback_;
  base::WeakPtrFactory<FakeDragDropDelegate> weak_factory_{this};
};

class MockDataTransferPolicyController
    : public ui::DataTransferPolicyController {
 public:
  MOCK_METHOD3(IsClipboardReadAllowed,
               bool(base::optional_ref<const ui::DataTransferEndpoint> data_src,
                    base::optional_ref<const ui::DataTransferEndpoint> data_dst,
                    const std::optional<size_t> size));
  MOCK_METHOD5(
      PasteIfAllowed,
      void(base::optional_ref<const ui::DataTransferEndpoint> data_src,
           base::optional_ref<const ui::DataTransferEndpoint> data_dst,
           std::variant<size_t, std::vector<base::FilePath>> pasted_content,
           content::RenderFrameHost* rfh,
           base::OnceCallback<void(bool)> callback));
  MOCK_METHOD4(DropIfAllowed,
               void(std::optional<ui::DataTransferEndpoint> data_src,
                    std::optional<ui::DataTransferEndpoint> data_dst,
                    std::optional<std::vector<ui::FileInfo>> filenames,
                    base::OnceClosure drop_cb));
};

}  // namespace

class DesktopDragDropClientOzoneTest : public ViewsTestBase {
 public:
  DesktopDragDropClientOzoneTest() = default;

  DesktopDragDropClientOzoneTest(const DesktopDragDropClientOzoneTest&) =
      delete;
  DesktopDragDropClientOzoneTest& operator=(
      const DesktopDragDropClientOzoneTest&) = delete;

  ~DesktopDragDropClientOzoneTest() override = default;

  void SetModifiers(int modifiers) {
    DCHECK(platform_window_);
    platform_window_->set_modifiers(modifiers);
  }

  void ResetClient() {
    SetWmDropHandler(platform_window_.get(), nullptr);
    client_.reset();
  }

  void SendDragLeave() { platform_window_->OnDragLeave(); }

  // Destroys the drag-drop client along with the widget that hosts the drag
  // source, emulating the teardown of a DesktopNativeWidgetAura.
  void DestroyDragSource() {
    ResetClient();
    widget_.reset();
  }

  Widget* widget() { return widget_.get(); }

  DesktopDragDropClientOzone* client() { return client_.get(); }

  base::WeakPtr<DesktopDragDropClientOzoneTest> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

  DragOperation StartDragAndDrop(
      int allowed_operations,
      ui::mojom::DragEventSource source = ui::mojom::DragEventSource::kMouse) {
    auto data = std::make_unique<ui::OSExchangeData>();
    data->SetString(u"Test");
    SkBitmap drag_bitmap;
    drag_bitmap.allocN32Pixels(10, 10);
    drag_bitmap.eraseARGB(0xFF, 0, 0, 0);
    gfx::ImageSkia drag_image(gfx::ImageSkia::CreateFrom1xBitmap(drag_bitmap));
    data->provider().SetDragImage(drag_image, gfx::Vector2d());

    return client_->StartDragAndDrop(
        std::move(data), widget_->GetNativeWindow()->GetRootWindow(),
        widget_->GetNativeWindow(), gfx::Point(), allowed_operations, source);
  }

  // ViewsTestBase:
  void SetUp() override {
    set_native_widget_type(NativeWidgetType::kDesktop);

    ViewsTestBase::SetUp();

    // Create widget to initiate the drags.
    widget_ = std::make_unique<Widget>();
    Widget::InitParams params(Widget::InitParams::CLIENT_OWNS_WIDGET,
                              Widget::InitParams::TYPE_WINDOW);
    params.bounds = kDragWidgetBounds;
    widget_->Init(std::move(params));
    widget_->Show();

    // Creates FakeDragDropDelegate and set it for |window|.
    aura::Window* window = widget_->GetNativeWindow();
    dragdrop_delegate_ = std::make_unique<FakeDragDropDelegate>();
    aura::client::SetDragDropDelegate(window, dragdrop_delegate_.get());

    platform_window_ = std::make_unique<FakePlatformWindow>();
    ui::WmDragHandler* drag_handler = ui::GetWmDragHandler(*(platform_window_));
    // Creates DesktopDragDropClientOzone with |window| and |drag_handler|.
    client_ =
        std::make_unique<DesktopDragDropClientOzone>(window, drag_handler);
    SetWmDropHandler(platform_window_.get(), client_.get());
  }

  void TearDown() override {
    client_.reset();
    platform_window_.reset();
    widget_.reset();
    ViewsTestBase::TearDown();
  }

 protected:
  std::unique_ptr<FakeDragDropDelegate> dragdrop_delegate_;
  std::unique_ptr<FakePlatformWindow> platform_window_;

 private:
  std::unique_ptr<DesktopDragDropClientOzone> client_;

  // The widget used to initiate drags.
  std::unique_ptr<Widget> widget_;

  base::WeakPtrFactory<DesktopDragDropClientOzoneTest> weak_factory_{this};
};

TEST_F(DesktopDragDropClientOzoneTest, StartDrag) {
  // Set the operation which the destination can accept.
  dragdrop_delegate_->SetOperation(DragOperation::kCopy);
  // Start Drag and Drop with the operations suggested.
  DragOperation operation = StartDragAndDrop(ui::DragDropTypes::DRAG_COPY |
                                             ui::DragDropTypes::DRAG_MOVE);
  // The |operation| decided through negotiation should be 'DRAG_COPY'.
  EXPECT_EQ(DragOperation::kCopy, operation);

  EXPECT_EQ(1, dragdrop_delegate_->num_enters());
  EXPECT_EQ(1, dragdrop_delegate_->num_updates());
  EXPECT_EQ(1, dragdrop_delegate_->num_drops());
  EXPECT_EQ(0, dragdrop_delegate_->num_exits());

  EXPECT_EQ(ui::EF_NONE, dragdrop_delegate_->last_event_flags());
}

// The platform's drag loop may consume the button release that ends the drag
// (e.g. X11), so aura::Env must not keep reporting the button as pressed once
// the drag is over.  See https://crbug.com/375959961.
TEST_F(DesktopDragDropClientOzoneTest, MouseButtonReleasedAfterDrag) {
  aura::Env* env = aura::Env::GetInstance();
  ui::test::EventGenerator generator(
      widget()->GetNativeWindow()->GetRootWindow());
  generator.MoveMouseTo(widget()->GetWindowBoundsInScreen().CenterPoint());
  generator.PressLeftButton();
  ASSERT_TRUE(env->IsMouseButtonDown());
  ASSERT_TRUE(widget()->IsMouseButtonDown());

  // The fake platform drag loop does not dispatch the release, emulating the
  // X11 drag loop.
  dragdrop_delegate_->SetOperation(DragOperation::kCopy);
  EXPECT_EQ(DragOperation::kCopy,
            StartDragAndDrop(ui::DragDropTypes::DRAG_COPY));

  EXPECT_FALSE(env->IsMouseButtonDown());
  EXPECT_FALSE(widget()->IsMouseButtonDown());
}

TEST_F(DesktopDragDropClientOzoneTest, StartDragCtrlPressed) {
  SetModifiers(ui::EF_CONTROL_DOWN);
  // Set the operation which the destination can accept.
  dragdrop_delegate_->SetOperation(DragOperation::kCopy);
  // Start Drag and Drop with the operations suggested.
  DragOperation operation = StartDragAndDrop(ui::DragDropTypes::DRAG_COPY |
                                             ui::DragDropTypes::DRAG_MOVE);
  // The |operation| decided through negotiation should be 'DRAG_COPY'.
  EXPECT_EQ(DragOperation::kCopy, operation);

  EXPECT_EQ(1, dragdrop_delegate_->num_enters());
  EXPECT_EQ(1, dragdrop_delegate_->num_updates());
  EXPECT_EQ(1, dragdrop_delegate_->num_drops());
  EXPECT_EQ(0, dragdrop_delegate_->num_exits());

  EXPECT_EQ(ui::EF_CONTROL_DOWN, dragdrop_delegate_->last_event_flags());
}

TEST_F(DesktopDragDropClientOzoneTest, ReceiveDrag) {
  // Set the operation which the destination can accept.
  auto operation = DragOperation::kMove;
  dragdrop_delegate_->SetOperation(operation);

  // Set the data which will be delivered.
  const std::u16string sample_data = u"ReceiveDrag";
  std::unique_ptr<ui::OSExchangeData> data =
      std::make_unique<ui::OSExchangeData>();
  data->SetString(sample_data);

  // Simulate that the drag enter/motion/drop/leave events happen with the
  // |suggested_operation|.
  int suggested_operation =
      ui::DragDropTypes::DRAG_COPY | ui::DragDropTypes::DRAG_MOVE;
  platform_window_->OnDragEnter(kStartDragLocation, std::move(data),
                                suggested_operation);
  int updated_operation =
      platform_window_->OnDragMotion(kStartDragLocation, suggested_operation);
  platform_window_->OnDragDrop();
  platform_window_->OnDragLeave();

  // The |updated_operation| decided through negotiation should be
  // 'ui::DragDropTypes::DRAG_MOVE'.
  EXPECT_EQ(static_cast<int>(operation), updated_operation);

  std::optional<std::u16string> string_data =
      dragdrop_delegate_->received_data()->GetString();
  EXPECT_EQ(sample_data, string_data);

  EXPECT_EQ(1, dragdrop_delegate_->num_enters());
  EXPECT_EQ(1, dragdrop_delegate_->num_updates());
  EXPECT_EQ(1, dragdrop_delegate_->num_drops());
  EXPECT_EQ(0, dragdrop_delegate_->num_exits());
}

// Verifies that when OnDragMotion arrives while drag data is still being
// fetched asynchronously (before OnDragDataAvailable) and OnDragDrop follows
// immediately once data becomes available without another OnDragMotion, the
// delegate still receives OnDragUpdated (updating current_drag_update_info_ for
// Data Leak Prevention) before GetDropCallback.
// Regression test for https://crbug.com/40238823.
TEST_F(DesktopDragDropClientOzoneTest,
       ReceiveDragMotionBeforeDataAvailableThenDrop) {
  const ui::DataTransferEndpoint expected_endpoint(GURL("https://example.com"));
  dragdrop_delegate_->SetOperation(DragOperation::kCopy);
  dragdrop_delegate_->SetEndpoint(expected_endpoint);

  MockDataTransferPolicyController dtp_controller;
  EXPECT_CALL(dtp_controller,
              DropIfAllowed(testing::_, testing::Optional(expected_endpoint),
                            testing::_, testing::_))
      .WillOnce([](std::optional<ui::DataTransferEndpoint> data_src,
                   std::optional<ui::DataTransferEndpoint> data_dst,
                   std::optional<std::vector<ui::FileInfo>> filenames,
                   base::OnceClosure drop_cb) { std::move(drop_cb).Run(); });

  const std::u16string sample_data = u"DeferredDrop";
  auto data = std::make_unique<ui::OSExchangeData>();
  data->SetString(sample_data);

  const int suggested_operation =
      ui::DragDropTypes::DRAG_COPY | ui::DragDropTypes::DRAG_MOVE;
  ui::WmDropHandler* drop_handler = ui::GetWmDropHandler(*platform_window_);
  ASSERT_TRUE(drop_handler);

  drop_handler->OnDragEnter(kStartDragLocation, suggested_operation,
                            ui::EF_NONE);
  EXPECT_EQ(ui::DragDropTypes::DRAG_COPY | ui::DragDropTypes::DRAG_MOVE,
            drop_handler->OnDragMotion(kStartDragLocation, suggested_operation,
                                       ui::EF_NONE));
  EXPECT_EQ(0, dragdrop_delegate_->num_enters());
  EXPECT_EQ(0, dragdrop_delegate_->num_updates());

  drop_handler->OnDragDataAvailable(std::move(data));
  EXPECT_EQ(1, dragdrop_delegate_->num_enters());
  EXPECT_EQ(1, dragdrop_delegate_->num_updates());

  drop_handler->OnDragDrop(ui::EF_NONE);
  drop_handler->OnDragLeave();

  ASSERT_NE(nullptr, dragdrop_delegate_->received_data());
  EXPECT_EQ(sample_data, dragdrop_delegate_->received_data()->GetString());
  EXPECT_EQ(1, dragdrop_delegate_->num_enters());
  EXPECT_EQ(1, dragdrop_delegate_->num_updates());
  EXPECT_EQ(1, dragdrop_delegate_->num_drops());
  EXPECT_EQ(0, dragdrop_delegate_->num_exits());
}

// Verifies that if `OnDragEntered()` synchronously cancels the incoming drag
// (clearing `data_to_drop_` via `OnDragLeave()`) while `OnDragDataAvailable()`
// has a pending drag update, `OnDragUpdated()` is not dispatched with a
// dangling `DropTargetEvent::data()` reference.
TEST_F(DesktopDragDropClientOzoneTest,
       CancelDuringOnDragEnteredWithPendingDragUpdate) {
  dragdrop_delegate_->SetOperation(DragOperation::kCopy);
  dragdrop_delegate_->set_on_enter_callback(base::BindRepeating(
      &DesktopDragDropClientOzoneTest::SendDragLeave, GetWeakPtr()));

  auto data = std::make_unique<ui::OSExchangeData>();
  data->SetString(u"CancelledOnEnter");

  const int suggested_operation =
      ui::DragDropTypes::DRAG_COPY | ui::DragDropTypes::DRAG_MOVE;
  ui::WmDropHandler* drop_handler = ui::GetWmDropHandler(*platform_window_);
  ASSERT_TRUE(drop_handler);

  drop_handler->OnDragEnter(kStartDragLocation, suggested_operation,
                            ui::EF_NONE);
  drop_handler->OnDragMotion(kStartDragLocation, suggested_operation,
                             ui::EF_NONE);
  drop_handler->OnDragDataAvailable(std::move(data));

  EXPECT_EQ(1, dragdrop_delegate_->num_enters());
  EXPECT_EQ(0, dragdrop_delegate_->num_updates());
  EXPECT_EQ(1, dragdrop_delegate_->num_exits());
}

TEST_F(DesktopDragDropClientOzoneTest, TargetDestroyedDuringDrag) {
  const int suggested_operation =
      ui::DragDropTypes::DRAG_COPY | ui::DragDropTypes::DRAG_MOVE;

  // Set the operation which the destination can accept.
  dragdrop_delegate_->SetOperation(DragOperation::kMove);

  // Set the data which will be delivered.
  const std::u16string sample_data = u"ReceiveDrag";
  std::unique_ptr<ui::OSExchangeData> data =
      std::make_unique<ui::OSExchangeData>();
  data->SetString(sample_data);

  // Simulate that the drag enter/motion/leave events happen with the
  // |suggested_operation| in the main window.
  platform_window_->OnDragEnter(kStartDragLocation, std::move(data),
                                suggested_operation);
  platform_window_->OnDragMotion(kStartDragLocation, suggested_operation);
  platform_window_->OnDragLeave();

  // Create another window with its own DnD facility and simulate that the drag
  // enters it and then the window is destroyed.
  auto another_widget = std::make_unique<Widget>();
  Widget::InitParams params(Widget::InitParams::CLIENT_OWNS_WIDGET,
                            Widget::InitParams::TYPE_WINDOW);
  params.bounds = gfx::Rect(100, 100);
  another_widget->Init(std::move(params));
  another_widget->Show();

  aura::Window* another_window = another_widget->GetNativeWindow();
  auto another_dragdrop_delegate = std::make_unique<FakeDragDropDelegate>();
  aura::client::SetDragDropDelegate(another_window,
                                    another_dragdrop_delegate.get());
  another_dragdrop_delegate->SetOperation(DragOperation::kCopy);

  auto another_platform_window = std::make_unique<FakePlatformWindow>();
  ui::WmDragHandler* drag_handler =
      ui::GetWmDragHandler(*(another_platform_window));
  auto another_client = std::make_unique<DesktopDragDropClientOzone>(
      another_window, drag_handler);
  SetWmDropHandler(another_platform_window.get(), another_client.get());

  std::unique_ptr<ui::OSExchangeData> another_data =
      std::make_unique<ui::OSExchangeData>();
  another_data->SetString(sample_data);
  another_platform_window->OnDragEnter(gfx::PointF(), std::move(another_data),
                                       suggested_operation);
  another_platform_window->OnDragMotion(gfx::PointF(), suggested_operation);

  another_widget->CloseWithReason(Widget::ClosedReason::kUnspecified);
  another_widget.reset();

  // The main window should have the typical record of a drag started and left.
  EXPECT_EQ(1, dragdrop_delegate_->num_enters());
  EXPECT_EQ(1, dragdrop_delegate_->num_updates());
  EXPECT_EQ(0, dragdrop_delegate_->num_drops());
  EXPECT_EQ(1, dragdrop_delegate_->num_exits());

  // As the target window has closed and we have never provided another one,
  // the number of exits should be zero despite that the platform window has
  // notified the client about leaving the drag.
  EXPECT_EQ(1, another_dragdrop_delegate->num_enters());
  EXPECT_EQ(1, another_dragdrop_delegate->num_updates());
  EXPECT_EQ(0, another_dragdrop_delegate->num_drops());
  EXPECT_EQ(0, another_dragdrop_delegate->num_exits());
}

// crbug.com/1151836 was null dereference during drag and drop.
//
// A possible reason was invalid sequence of events, so here we just drop data
// without any notifications that should come before (like drag enter or drag
// motion).  Before this change, that would hit some DCHECKS in the debug build
// or cause crash in the release one, now it is handled properly.  Methods of
// FakeDragDropDelegate ensure that data in the event is always valid.
//
// The error message rendered in the console when this test is running is the
// expected and valid side effect.
//
// See more information in the bug.
TEST_F(DesktopDragDropClientOzoneTest, Bug1151836) {
  platform_window_->OnDragDrop();
}

TEST_F(DesktopDragDropClientOzoneTest, DataLeakPreventionAllowDrop) {
  MockDataTransferPolicyController dtp_controller;

  // Data Leak Prevention stack allows the drop.
  EXPECT_CALL(dtp_controller,
              DropIfAllowed(testing::_, testing::_, testing::_, testing::_))
      .WillOnce([&](std::optional<ui::DataTransferEndpoint> data_src,
                    std::optional<ui::DataTransferEndpoint> data_dst,
                    std::optional<std::vector<ui::FileInfo>> filenames,
                    base::OnceClosure drop_cb) { std::move(drop_cb).Run(); });

  // Set the operation which the destination can accept.
  dragdrop_delegate_->SetOperation(DragOperation::kCopy);
  // Start Drag and Drop with the operations suggested.
  DragOperation operation = StartDragAndDrop(ui::DragDropTypes::DRAG_COPY |
                                             ui::DragDropTypes::DRAG_MOVE);
  // The |operation| decided through negotiation should be 'DRAG_COPY'.
  EXPECT_EQ(DragOperation::kCopy, operation);

  std::optional<std::u16string> string_data =
      dragdrop_delegate_->received_data()->GetString();
  EXPECT_EQ(u"Test", string_data);

  EXPECT_EQ(1, dragdrop_delegate_->num_enters());
  EXPECT_EQ(1, dragdrop_delegate_->num_updates());
  EXPECT_EQ(1, dragdrop_delegate_->num_drops());
  EXPECT_EQ(0, dragdrop_delegate_->num_exits());
}

TEST_F(DesktopDragDropClientOzoneTest, DataLeakPreventionBlockDrop) {
  MockDataTransferPolicyController dtp_controller;

  // Data Leak Prevention stack blocks the drop.
  EXPECT_CALL(dtp_controller,
              DropIfAllowed(testing::_, testing::_, testing::_, testing::_));

  // Set the operation which the destination can accept.
  dragdrop_delegate_->SetOperation(DragOperation::kCopy);
  // Start Drag and Drop with the operations suggested.
  DragOperation operation = StartDragAndDrop(ui::DragDropTypes::DRAG_COPY |
                                             ui::DragDropTypes::DRAG_MOVE);
  // The |operation| decided through negotiation should be 'DRAG_COPY'.
  EXPECT_EQ(DragOperation::kCopy, operation);

  EXPECT_EQ(nullptr, dragdrop_delegate_->received_data());

  EXPECT_EQ(1, dragdrop_delegate_->num_enters());
  EXPECT_EQ(1, dragdrop_delegate_->num_updates());
  EXPECT_EQ(0, dragdrop_delegate_->num_drops());
  EXPECT_EQ(1, dragdrop_delegate_->num_exits());
}

TEST_F(DesktopDragDropClientOzoneTest, RejectReentrantDrag) {
  // Set up a callback to be run while the drag is active.
  platform_window_->set_callback_during_drag(base::BindRepeating(
      [](DesktopDragDropClientOzoneTest* test) {
        // Attempt to start a second drag operation while the first is active.
        DragOperation reentrant_operation =
            test->StartDragAndDrop(ui::DragDropTypes::DRAG_COPY);
        // The reentrant drag should be rejected and return kNone.
        EXPECT_EQ(DragOperation::kNone, reentrant_operation);
      },
      base::Unretained(this)));

  // Set the operation which the destination can accept.
  dragdrop_delegate_->SetOperation(DragOperation::kCopy);

  // Start the first drag and drop.
  DragOperation operation = StartDragAndDrop(ui::DragDropTypes::DRAG_COPY |
                                             ui::DragDropTypes::DRAG_MOVE);

  // The first drag should succeed and complete as expected.
  EXPECT_EQ(DragOperation::kCopy, operation);
}

TEST_F(DesktopDragDropClientOzoneTest, RejectDragDuringWindowMove) {
  // Simulate that a window-move loop is in progress.
  auto suppress_drag =
      DesktopDragDropClientOzone::ScopedSuppressForWindowMove();

  // Attempt to start a drag operation. It should be rejected and return kNone.
  DragOperation operation = StartDragAndDrop(ui::DragDropTypes::DRAG_COPY);
  EXPECT_EQ(DragOperation::kNone, operation);
}

// Overlapping suppression scopes (e.g. a caption click-hold and a move loop)
// may be released in any order. Drags must stay suppressed until all scopes are
// gone, and must not remain suppressed afterwards.
TEST_F(DesktopDragDropClientOzoneTest, OverlappingWindowMoveSuppression) {
  EXPECT_FALSE(
      DesktopDragDropClientOzone::IsDragInProgressOrSuppressedForTesting());

  auto first = DesktopDragDropClientOzone::ScopedSuppressForWindowMove();
  auto second = DesktopDragDropClientOzone::ScopedSuppressForWindowMove();
  EXPECT_TRUE(
      DesktopDragDropClientOzone::IsDragInProgressOrSuppressedForTesting());

  // Release the outer scope first.
  first.RunAndReset();
  EXPECT_TRUE(
      DesktopDragDropClientOzone::IsDragInProgressOrSuppressedForTesting());
  EXPECT_EQ(DragOperation::kNone,
            StartDragAndDrop(ui::DragDropTypes::DRAG_COPY));

  second.RunAndReset();
  EXPECT_FALSE(
      DesktopDragDropClientOzone::IsDragInProgressOrSuppressedForTesting());

  // Drags work again once all scopes are released.
  dragdrop_delegate_->SetOperation(DragOperation::kCopy);
  EXPECT_EQ(DragOperation::kCopy,
            StartDragAndDrop(ui::DragDropTypes::DRAG_COPY));
}

TEST_F(DesktopDragDropClientOzoneTest, DestroyClientDuringDrop) {
  dragdrop_delegate_->SetOperation(DragOperation::kMove);
  dragdrop_delegate_->set_on_drop_callback(base::BindRepeating(
      &DesktopDragDropClientOzoneTest::ResetClient, GetWeakPtr()));

  const std::u16string sample_data = u"DestroyDuringDrop";
  std::unique_ptr<ui::OSExchangeData> data =
      std::make_unique<ui::OSExchangeData>();
  data->SetString(sample_data);

  int suggested_operation =
      ui::DragDropTypes::DRAG_COPY | ui::DragDropTypes::DRAG_MOVE;
  platform_window_->OnDragEnter(kStartDragLocation, std::move(data),
                                suggested_operation);
  platform_window_->OnDragMotion(kStartDragLocation, suggested_operation);
  platform_window_->OnDragDrop();
  platform_window_->OnDragLeave();

  EXPECT_EQ(1, dragdrop_delegate_->num_enters());
  EXPECT_EQ(1, dragdrop_delegate_->num_updates());
  EXPECT_EQ(1, dragdrop_delegate_->num_drops());
}

namespace {

// A window delegate that runs a closure when the window loses capture.
class CaptureLostDelegate : public aura::test::TestWindowDelegate {
 public:
  explicit CaptureLostDelegate(base::OnceClosure on_capture_lost)
      : on_capture_lost_(std::move(on_capture_lost)) {}

  CaptureLostDelegate(const CaptureLostDelegate&) = delete;
  CaptureLostDelegate& operator=(const CaptureLostDelegate&) = delete;

  ~CaptureLostDelegate() override = default;

  // aura::test::TestWindowDelegate:
  void OnCaptureLost() override {
    if (on_capture_lost_) {
      std::move(on_capture_lost_).Run();
    }
  }

 private:
  base::OnceClosure on_capture_lost_;
};

}  // namespace

// Starting a drag releases the capture, which synchronously dispatches a
// capture-changed event.  A handler of that event may tear down the UI that
// owns the drag source, including this client.  Verify that the drag is
// rejected instead of using the freed objects.
TEST_F(DesktopDragDropClientOzoneTest, CaptureReleaseDestroysDragSource) {
  // Create a second top-level widget that holds the capture, the way an open
  // menu or a tab drag does.
  auto capture_widget = std::make_unique<Widget>();
  Widget::InitParams params(Widget::InitParams::CLIENT_OWNS_WIDGET,
                            Widget::InitParams::TYPE_WINDOW);
  params.bounds = gfx::Rect(100, 100);
  capture_widget->Init(std::move(params));
  capture_widget->Show();

  CaptureLostDelegate capture_lost_delegate(base::BindOnce(
      &DesktopDragDropClientOzoneTest::DestroyDragSource, GetWeakPtr()));
  aura::Window capture_window(&capture_lost_delegate);
  capture_window.Init(ui::LAYER_NOT_DRAWN);
  capture_widget->GetNativeWindow()->AddChild(&capture_window);
  capture_window.Show();
  capture_window.SetCapture();
  ASSERT_TRUE(capture_window.HasCapture());

  EXPECT_EQ(DragOperation::kNone,
            StartDragAndDrop(ui::DragDropTypes::DRAG_COPY));
}

namespace {

class FixedCursorView : public View {
  METADATA_HEADER(FixedCursorView, View)

 public:
  explicit FixedCursorView(ui::mojom::CursorType cursor) : cursor_(cursor) {}

  ui::Cursor GetCursor(const ui::MouseEvent& event) override {
    return ui::Cursor(cursor_);
  }

 private:
  const ui::mojom::CursorType cursor_;
};

BEGIN_METADATA(FixedCursorView)
END_METADATA

}  // namespace

// Verifies that once OnDragFinished() runs, IsDragDropInProgress() is false so
// a pointer enter arriving before StartDrag() unwinds can update the cursor,
// and StartDragAndDrop() does not clobber that cursor with the pre-drag cursor.
TEST_F(DesktopDragDropClientOzoneTest,
       CursorUpdatedAfterDragFinishedNotClobbered) {
  View* cursor_view = widget()->GetContentsView()->AddChildView(
      std::make_unique<FixedCursorView>(ui::mojom::CursorType::kHand));
  cursor_view->SetBoundsRect(widget()->GetContentsView()->GetLocalBounds());
  ASSERT_FALSE(cursor_view->GetLocalBounds().IsEmpty());
  gfx::Point enter_point = cursor_view->GetLocalBounds().CenterPoint();
  View::ConvertPointToWidget(cursor_view, &enter_point);

  aura::Window* root_window = widget()->GetNativeWindow()->GetRootWindow();
  auto* cursor_client = aura::client::GetCursorClient(root_window);
  ASSERT_TRUE(cursor_client);
  cursor_client->SetCursor(ui::mojom::CursorType::kGrab);
  ASSERT_EQ(ui::mojom::CursorType::kGrab,
            widget()->GetNativeWindow()->GetHost()->last_cursor().type());

  aura::client::DragDropClient* old_drag_drop_client =
      aura::client::GetDragDropClient(root_window);
  aura::client::SetDragDropClient(root_window, client());
  base::ScopedClosureRunner restore_drag_drop_client(
      base::BindLambdaForTesting([&]() {
        aura::client::SetDragDropClient(root_window, old_drag_drop_client);
      }));

  platform_window_->set_callback_after_drag_finished(
      base::BindLambdaForTesting([&]() {
        EXPECT_FALSE(aura::client::GetDragDropClient(root_window)
                         ->IsDragDropInProgress());
        ui::MouseEvent entered(ui::EventType::kMouseEntered, enter_point,
                               enter_point, ui::EventTimeForNow(), ui::EF_NONE,
                               ui::EF_NONE);
        std::ignore =
            root_window->GetHost()->dispatcher()->OnEventFromSource(&entered);
        EXPECT_EQ(ui::mojom::CursorType::kHand,
                  cursor_client->GetCursor().type());
      }));

  dragdrop_delegate_->SetOperation(DragOperation::kCopy);
  EXPECT_EQ(DragOperation::kCopy,
            StartDragAndDrop(ui::DragDropTypes::DRAG_COPY));
  EXPECT_EQ(ui::mojom::CursorType::kHand, cursor_client->GetCursor().type());
}

// Verifies that when the platform refuses to start the drag, StartDragAndDrop()
// restores the pre-drag cursor instead of leaving kGrabbing set.
TEST_F(DesktopDragDropClientOzoneTest, CursorRestoredWhenDragFailsToStart) {
  aura::Window* root_window = widget()->GetNativeWindow()->GetRootWindow();
  auto* cursor_client = aura::client::GetCursorClient(root_window);
  ASSERT_TRUE(cursor_client);
  cursor_client->SetCursor(ui::mojom::CursorType::kGrab);

  platform_window_->set_start_drag_fails(true);
  EXPECT_EQ(DragOperation::kNone,
            StartDragAndDrop(ui::DragDropTypes::DRAG_COPY));
  EXPECT_EQ(ui::mojom::CursorType::kGrab, cursor_client->GetCursor().type());
}

// Verifies that Widget::SetCursor() does not overwrite the drag cursor while a
// drag is in progress.
TEST_F(DesktopDragDropClientOzoneTest, WidgetCursorIgnoredDuringDrag) {
  aura::Window* root_window = widget()->GetNativeWindow()->GetRootWindow();
  auto* cursor_client = aura::client::GetCursorClient(root_window);
  ASSERT_TRUE(cursor_client);

  aura::client::DragDropClient* old_drag_drop_client =
      aura::client::GetDragDropClient(root_window);
  aura::client::SetDragDropClient(root_window, client());
  base::ScopedClosureRunner restore_drag_drop_client(
      base::BindLambdaForTesting([&]() {
        aura::client::SetDragDropClient(root_window, old_drag_drop_client);
      }));

  platform_window_->set_callback_during_drag(base::BindLambdaForTesting([&]() {
    const ui::mojom::CursorType drag_cursor = cursor_client->GetCursor().type();
    widget()->SetCursor(ui::Cursor(ui::mojom::CursorType::kHand));
    EXPECT_EQ(drag_cursor, cursor_client->GetCursor().type());
  }));

  dragdrop_delegate_->SetOperation(DragOperation::kCopy);
  EXPECT_EQ(DragOperation::kCopy,
            StartDragAndDrop(ui::DragDropTypes::DRAG_COPY));
  // The drag cursor is cleared once the drag ends.
  EXPECT_NE(ui::mojom::CursorType::kGrabbing,
            cursor_client->GetCursor().type());
}

TEST_F(DesktopDragDropClientOzoneTest, TouchDragForwardsTouchId) {
  aura::Window* const window = widget()->GetNativeWindow();
  auto dispatch_touch = [&](ui::EventType type, ui::PointerId id) {
    ui::TouchEvent event(type, gfx::Point(10, 10), ui::EventTimeForNow(),
                         ui::PointerDetails(ui::EventPointerType::kTouch, id));
    aura::Env::GetInstance()->env_controller()->UpdateStateForTouchEvent(window,
                                                                         event);
  };
  dragdrop_delegate_->SetOperation(DragOperation::kCopy);

  // The only touch down is forwarded.
  dispatch_touch(ui::EventType::kTouchPressed, 4);
  EXPECT_EQ(DragOperation::kCopy,
            StartDragAndDrop(ui::DragDropTypes::DRAG_COPY,
                             ui::mojom::DragEventSource::kTouch));
  EXPECT_EQ(4, platform_window_->last_touch_id());

  // With several touches down, the initiating touch is ambiguous.
  dispatch_touch(ui::EventType::kTouchPressed, 2);
  EXPECT_EQ(DragOperation::kCopy,
            StartDragAndDrop(ui::DragDropTypes::DRAG_COPY,
                             ui::mojom::DragEventSource::kTouch));
  EXPECT_EQ(std::nullopt, platform_window_->last_touch_id());

  // Mouse drags have no touch id.
  dispatch_touch(ui::EventType::kTouchReleased, 2);
  EXPECT_EQ(DragOperation::kCopy,
            StartDragAndDrop(ui::DragDropTypes::DRAG_COPY));
  EXPECT_EQ(std::nullopt, platform_window_->last_touch_id());

  // A touch cancelled by ReleaseCapture() is not forwarded.
  CaptureLostDelegate capture_lost_delegate(base::BindLambdaForTesting(
      [&]() { dispatch_touch(ui::EventType::kTouchCancelled, 4); }));
  aura::Window capture_window(&capture_lost_delegate);
  capture_window.Init(ui::LAYER_NOT_DRAWN);
  window->AddChild(&capture_window);
  capture_window.Show();
  capture_window.SetCapture();
  ASSERT_TRUE(capture_window.HasCapture());
  EXPECT_EQ(DragOperation::kCopy,
            StartDragAndDrop(ui::DragDropTypes::DRAG_COPY,
                             ui::mojom::DragEventSource::kTouch));
  EXPECT_EQ(std::nullopt, platform_window_->last_touch_id());
}

TEST_F(DesktopDragDropClientOzoneTest, IgnoresTargetBlockedByModalTransient) {
  aura::Window* const root_window =
      widget()->GetNativeWindow()->GetRootWindow();
  FakePlatformWindow platform_window;
  DesktopDragDropClientOzone root_client(root_window,
                                         ui::GetWmDragHandler(platform_window));
  SetWmDropHandler(&platform_window, &root_client);

  auto make_data = []() {
    auto data = std::make_unique<ui::OSExchangeData>();
    data->SetString(u"Test");
    return data;
  };

  constexpr gfx::PointF kParentPoint(20, 20);
  constexpr gfx::PointF kDialogPoint(150, 150);

  dragdrop_delegate_->SetOperation(DragOperation::kCopy);
  platform_window.OnDragEnter(kParentPoint, make_data(),
                              ui::DragDropTypes::DRAG_COPY);
  EXPECT_EQ(1, dragdrop_delegate_->num_enters());
  EXPECT_EQ(
      ui::DragDropTypes::DRAG_COPY,
      platform_window.OnDragMotion(kParentPoint, ui::DragDropTypes::DRAG_COPY));
  EXPECT_EQ(1, dragdrop_delegate_->num_updates());

  FakeDragDropDelegate dialog_drop_delegate;
  dialog_drop_delegate.SetOperation(DragOperation::kCopy);
  auto dialog_delegate = std::make_unique<DialogDelegate>();
  dialog_delegate->SetModalType(ui::mojom::ModalType::kWindow);
  dialog_delegate->SetOwnershipOfNewWidget(
      Widget::InitParams::CLIENT_OWNS_WIDGET);
  std::unique_ptr<Widget> modal_dialog =
      base::WrapUnique(DialogDelegate::CreateDialogWidget(
          dialog_delegate.get(), nullptr, widget()->GetNativeWindow()));
  modal_dialog->SetBounds(gfx::Rect(
      widget()->GetWindowBoundsInScreen().origin() + gfx::Vector2d(100, 100),
      gfx::Size(100, 100)));
  aura::client::SetDragDropDelegate(modal_dialog->GetNativeWindow(),
                                    &dialog_drop_delegate);
  modal_dialog->Show();

  // If a drop arrives immediately after the modal dialog appears (even without
  // an intervening motion), it exits the prior target and does not drop.
  platform_window.OnDragDrop();
  EXPECT_EQ(1, dragdrop_delegate_->num_exits());
  EXPECT_EQ(0, dragdrop_delegate_->num_drops());
  platform_window.OnDragLeave();

  // Subsequent drags over the blocked parent window are also ignored.
  platform_window.OnDragEnter(kParentPoint, make_data(),
                              ui::DragDropTypes::DRAG_COPY);
  EXPECT_EQ(1, dragdrop_delegate_->num_enters());
  EXPECT_EQ(
      ui::DragDropTypes::DRAG_NONE,
      platform_window.OnDragMotion(kParentPoint, ui::DragDropTypes::DRAG_COPY));
  EXPECT_EQ(1, dragdrop_delegate_->num_updates());
  platform_window.OnDragDrop();
  EXPECT_EQ(0, dragdrop_delegate_->num_drops());
  platform_window.OnDragLeave();

  // The modal dialog itself still accepts drops.
  platform_window.OnDragEnter(kDialogPoint, make_data(),
                              ui::DragDropTypes::DRAG_COPY);
  EXPECT_EQ(
      ui::DragDropTypes::DRAG_COPY,
      platform_window.OnDragMotion(kDialogPoint, ui::DragDropTypes::DRAG_COPY));
  platform_window.OnDragDrop();
  EXPECT_EQ(1, dialog_drop_delegate.num_drops());
  platform_window.OnDragLeave();

  // Once the modal dialog closes, the parent window accepts drops again.
  modal_dialog->CloseNow();
  modal_dialog.reset();
  platform_window.OnDragEnter(kParentPoint, make_data(),
                              ui::DragDropTypes::DRAG_COPY);
  EXPECT_EQ(
      ui::DragDropTypes::DRAG_COPY,
      platform_window.OnDragMotion(kParentPoint, ui::DragDropTypes::DRAG_COPY));
  platform_window.OnDragDrop();
  EXPECT_EQ(1, dragdrop_delegate_->num_drops());
  platform_window.OnDragLeave();

  SetWmDropHandler(&platform_window, nullptr);
}

}  // namespace views
