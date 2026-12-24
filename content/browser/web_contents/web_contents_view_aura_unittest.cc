// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/web_contents/web_contents_view_aura.h"

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check_deref.h"
#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/files/file_util.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "content/browser/renderer_host/render_widget_host_view_base.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/common/features.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_drag_dest_delegate.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/fake_frame_widget.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "content/test/test_web_contents.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/aura/client/aura_constants.h"
#include "ui/aura/client/drag_drop_client.h"
#include "ui/aura/client/screen_position_client.h"
#include "ui/aura/env.h"
#include "ui/aura/env_input_state_controller.h"
#include "ui/aura/test/env_test_helper.h"
#include "ui/aura/test/test_windows.h"
#include "ui/aura/test/window_test_api.h"
#include "ui/aura/window.h"
#include "ui/base/data_transfer_policy/data_transfer_endpoint.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/base/dragdrop/drop_target_event.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom.h"
#include "ui/base/dragdrop/os_exchange_data.h"
#include "ui/base/ozone_buildflags.h"
#include "ui/display/display_switches.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/image/image_skia.h"
#include "url/origin.h"

#if BUILDFLAG(IS_WIN)
#include "ui/base/dragdrop/os_exchange_data_provider_win.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "base/pickle.h"
#include "ui/base/clipboard/clipboard_format_type.h"
#include "ui/base/clipboard/custom_data_helper.h"
#include "ui/base/dragdrop/os_exchange_data_provider_non_backed.h"
#endif

#if BUILDFLAG(IS_LINUX) && BUILDFLAG(SUPPORTS_OZONE_X11)
#include "ui/base/x/selection_utils.h"
#include "ui/base/x/x11_os_exchange_data_provider.h"
#include "ui/gfx/x/connection.h"
#include "ui/ozone/public/ozone_platform.h"
#endif  // BUILDFLAG(IS_LINUX) && BUILDFLAG(SUPPORTS_OZONE_X11)

namespace content {
namespace {

using ::ui::mojom::DragOperation;

constexpr gfx::Rect kBounds = gfx::Rect(0, 0, 20, 20);
constexpr gfx::PointF kClientPt = {5, 10};
constexpr gfx::PointF kScreenPt = {17, 3};

// Runs a specified callback when a ui::MouseEvent is received.
class RunCallbackOnActivation : public WebContentsDelegate {
 public:
  explicit RunCallbackOnActivation(base::OnceClosure closure)
      : closure_(std::move(closure)) {}

  RunCallbackOnActivation(const RunCallbackOnActivation&) = delete;
  RunCallbackOnActivation& operator=(const RunCallbackOnActivation&) = delete;

  ~RunCallbackOnActivation() override = default;

  // WebContentsDelegate:
  void ActivateContents(WebContents* contents) override {
    std::move(closure_).Run();
  }

 private:
  base::OnceClosure closure_;
};

class PrivilegedWebContentsDelegate : public WebContentsDelegate {
 public:
  // WebContentsDelegate:
  bool IsPrivileged() override { return true; }
};

// Updates aura's input state as if a touch event at `location_in_screen` had
// been dispatched to `target`.
void UpdateTouchState(aura::Window* target,
                      ui::EventType type,
                      const gfx::Point& location_in_screen) {
  aura::Window* root = target->GetRootWindow();
  gfx::Point location_in_root = location_in_screen;
  if (auto* client = aura::client::GetScreenPositionClient(root)) {
    client->ConvertPointFromScreen(root, &location_in_root);
  }
  ui::TouchEvent event(type, location_in_root, ui::EventTimeForNow(),
                       ui::PointerDetails(ui::EventPointerType::kTouch, 0));
  aura::Env::GetInstance()->env_controller()->UpdateStateForTouchEvent(target,
                                                                       event);
}

// Updates aura's input state as if a left mouse button event of `type` with
// `flags` had been dispatched to `target`. The last mouse location is not
// updated.
void UpdateLeftMouseState(aura::Window* target,
                          ui::EventType type,
                          int flags = ui::EF_NONE) {
  ui::MouseEvent event(type, gfx::Point(), gfx::Point(), ui::EventTimeForNow(),
                       ui::EF_LEFT_MOUSE_BUTTON | flags,
                       ui::EF_LEFT_MOUSE_BUTTON);
  aura::Env::GetInstance()->env_controller()->UpdateStateForMouseEvent(
      /*window=*/nullptr, target, event);
}

class TestDragDropClient : public aura::client::DragDropClient {
 public:
  explicit TestDragDropClient(aura::Window* root_window)
      : root_window_(root_window) {
    aura::client::SetDragDropClient(root_window, this);
  }
  ~TestDragDropClient() override {
    aura::client::SetDragDropClient(root_window_, nullptr);
  }

  // aura::client::DragDropClient:
  DragOperation StartDragAndDrop(std::unique_ptr<ui::OSExchangeData> data,
                                 aura::Window* root_window,
                                 aura::Window* source_window,
                                 const gfx::Point& screen_location,
                                 int allowed_operations,
                                 ui::mojom::DragEventSource source) override {
    drag_in_progress_ = true;
    drag_drop_data_ = std::move(data);
    last_screen_location_ = screen_location;
    last_source_ = source;
    return DragOperation::kCopy;
  }
#if BUILDFLAG(IS_LINUX)
  void UpdateDragImage(const gfx::ImageSkia& image,
                       const gfx::Vector2d& offset) override {}
#endif
  void DragCancel() override { drag_in_progress_ = false; }
  bool IsDragDropInProgress() override { return drag_in_progress_; }
  void AddObserver(aura::client::DragDropClientObserver* observer) override {}
  void RemoveObserver(aura::client::DragDropClientObserver* observer) override {
  }

  ui::OSExchangeData* GetDragDropData() { return drag_drop_data_.get(); }
  const gfx::Point& last_screen_location() const {
    return last_screen_location_;
  }
  std::optional<ui::mojom::DragEventSource> last_source() const {
    return last_source_;
  }

 private:
  raw_ptr<aura::Window> root_window_ = nullptr;
  bool drag_in_progress_ = false;
  std::unique_ptr<ui::OSExchangeData> drag_drop_data_;
  gfx::Point last_screen_location_;
  std::optional<ui::mojom::DragEventSource> last_source_;
};

#if BUILDFLAG(IS_WIN)
// An OSExchangeDataProvider that exposes virtual files but lets the test
// control when the temp-file retrieval callback is invoked.
class DeferredVirtualFileProvider : public ui::OSExchangeDataProviderWin {
 public:
  using TempFilesCallback = base::OnceCallback<void(
      const std::vector<std::pair<base::FilePath, base::FilePath>>&)>;

  bool HasVirtualFilenames() const override { return true; }

  std::optional<std::vector<ui::FileInfo>> GetVirtualFilenames()
      const override {
    return std::vector<ui::FileInfo>{
        {base::FilePath(FILE_PATH_LITERAL("temp.tmp")),
         base::FilePath(FILE_PATH_LITERAL("file.txt"))}};
  }

  void GetVirtualFilesAsTempFiles(TempFilesCallback callback) const override {
    pending_callback_ = std::move(callback);
  }

  TempFilesCallback TakePendingCallback() {
    return std::move(pending_callback_);
  }

 private:
  mutable TempFilesCallback pending_callback_;
};
#endif  // BUILDFLAG(IS_WIN)

}  // namespace

class WebContentsViewAuraTest : public RenderViewHostTestHarness {
 public:
  WebContentsViewAuraTest(const WebContentsViewAuraTest&) = delete;
  WebContentsViewAuraTest& operator=(const WebContentsViewAuraTest&) = delete;

  void OnDropComplete(RenderWidgetHostImpl* target_rwh,
                      const DropData& drop_data,
                      const gfx::PointF& client_pt,
                      const gfx::PointF& screen_pt,
                      int key_modifiers,
                      bool drop_allowed) {
    // Cache the data for verification.
    drop_complete_data_ = std::make_unique<DropCompleteData>(
        target_rwh, drop_data, client_pt, screen_pt, key_modifiers,
        drop_allowed);

    std::move(async_drop_closure_).Run();
  }

 protected:
  WebContentsViewAuraTest() = default;
  ~WebContentsViewAuraTest() override = default;

  void SetUp() override {
    RenderViewHostTestHarness::SetUp();
    root_window()->SetBounds(kBounds);
    GetNativeView()->SetBounds(kBounds);
    GetNativeView()->Show();
    GetView()->GetContentNativeView()->Show();
    root_window()->AddChild(GetNativeView());
    occluding_window_ = aura::test::CreateTestWindow(
        {.parent = root_window(),
         .bounds = kBounds,
         .window_type = aura::client::WINDOW_TYPE_NORMAL,
         .window_id = 0,
         .show = false});
    // Force Env's IsMouseButtonDown to rely on mouse_button_flags_ instead of
    // querying the native OS system (which would return false in headless/unit
    // tests).
    aura::test::EnvTestHelper(aura::Env::GetInstance())
        .SetInputStateLookup(nullptr);
    aura::Env::GetInstance()->set_mouse_button_flags(ui::EF_LEFT_MOUSE_BUTTON);
    drag_data_ = std::make_unique<ui::OSExchangeData>();
    drag_data_->SetString(u"Current drag");
  }

  void TearDown() override {
    occluding_window_.reset();
    drag_data_.reset();
    aura::Env::GetInstance()->SetLastMouseLocation(gfx::Point());
    aura::test::EnvTestHelper(aura::Env::GetInstance())
        .SetInputStateLookup(aura::InputStateLookup::Create());
    aura::test::EnvTestHelper(aura::Env::GetInstance())
        .SetLeftMousePressTarget(nullptr);
    aura::Env::GetInstance()->set_mouse_button_flags(0);
    RenderViewHostTestHarness::TearDown();
  }

  WebContentsViewAura* GetView() {
    WebContentsImpl* contents = static_cast<WebContentsImpl*>(web_contents());
    return static_cast<WebContentsViewAura*>(contents->GetView());
  }

  aura::Window* GetNativeView() { return web_contents()->GetNativeView(); }

  ui::DropTargetEvent DragEvent() const {
    return ui::DropTargetEvent(*drag_data_, kClientPt, kScreenPt,
                               ui::DragDropTypes::DRAG_COPY);
  }

  void EnterDrag() { GetView()->OnDragEntered(DragEvent()); }

  RenderWidgetHostImpl* InitiateSourceDrag() {
    auto* source =
        RenderWidgetHostImpl::From(main_rfh()->GetRenderWidgetHost());
    DropData data;
    data.text = u"Source drag";
    GetView()->drag_security_info_.OnDragInitiated(source, data);
    return source;
  }

  void ExpectDeferredSourceDrag(uint64_t session_id) {
    auto* view = GetView();
    EXPECT_TRUE(view->end_drag_runner_);
    EXPECT_EQ(session_id, view->end_drag_runner_session_id_);
    EXPECT_TRUE(view->drag_security_info_.did_initiate());
  }

  void ExpectCompletedSourceDrag() {
    auto* view = GetView();
    EXPECT_FALSE(view->end_drag_runner_);
    EXPECT_FALSE(view->end_drag_runner_session_id_);
    EXPECT_FALSE(view->drag_security_info_.did_initiate());
  }

  base::OnceClosure TargetingCallback(bool enter, uint64_t session_id) {
    auto* view = GetView();
    auto* target = static_cast<RenderWidgetHostViewBase*>(
        main_rfh()->GetRenderWidgetHost()->GetView());
    auto drop_data = std::make_unique<DropData>();
    drop_data->text = u"Stale drag";
    return base::BindOnce(enter ? &WebContentsViewAura::DragEnteredCallback
                                : &WebContentsViewAura::DragUpdatedCallback,
                          view->weak_ptr_factory_.GetWeakPtr(), session_id,
                          WebContentsViewAura::DropMetadata(DragEvent()),
                          std::move(drop_data), target->GetWeakPtr(),
                          kClientPt);
  }

  void ExpectCurrentDrag(uint64_t session_id, const DropData* data) {
    auto* view = GetView();
    EXPECT_NE(nullptr, data);
    EXPECT_EQ(session_id, view->drag_session_id_);
    EXPECT_TRUE(view->drag_in_progress_);
    EXPECT_EQ(data, view->current_drag_data_.get());
    EXPECT_EQ(main_rfh()->GetRenderWidgetHost(),
              view->current_rwh_for_drag_.get());
    if (view->current_drag_data_) {
      EXPECT_EQ(u"Current drag", view->current_drag_data_->text);
    }
  }

  void CheckDropData(WebContentsViewAura* view) const {
    EXPECT_EQ(nullptr, view->current_drag_data_);
    ASSERT_NE(nullptr, drop_complete_data_);
    EXPECT_TRUE(drop_complete_data_->drop_allowed);
    EXPECT_EQ(view->current_rwh_for_drag_.get(),
              drop_complete_data_->target_rwh.get());
    EXPECT_EQ(kClientPt, drop_complete_data_->client_pt);
    // Screen point of event is ignored, instead cursor position used.
    EXPECT_EQ(gfx::PointF(aura::Env::GetInstance()->last_mouse_location()),
              drop_complete_data_->screen_pt);
    EXPECT_EQ(0, drop_complete_data_->key_modifiers);
  }

  // |occluding_window_| occludes |web_contents()| when it's shown.
  std::unique_ptr<aura::Window> occluding_window_;
  std::unique_ptr<ui::OSExchangeData> drag_data_;

  // A closure indicating that async drop operation has completed.
  base::OnceClosure async_drop_closure_;

  struct DropCompleteData {
    DropCompleteData(RenderWidgetHostImpl* target_rwh,
                     const DropData& drop_data,
                     const gfx::PointF& client_pt,
                     const gfx::PointF& screen_pt,
                     int key_modifiers,
                     bool drop_allowed)
        : target_rwh(target_rwh->GetWeakPtr()),
          drop_data(drop_data),
          client_pt(client_pt),
          screen_pt(screen_pt),
          key_modifiers(key_modifiers),
          drop_allowed(drop_allowed) {}

    base::WeakPtr<RenderWidgetHostImpl> target_rwh;
    const DropData drop_data;
    const gfx::PointF client_pt;
    const gfx::PointF screen_pt;
    const int key_modifiers;
    const bool drop_allowed;
  };
  std::unique_ptr<DropCompleteData> drop_complete_data_;
};

class WebContentsViewAuraSessionIdTest : public WebContentsViewAuraTest {
 private:
  base::test::ScopedFeatureList feature_list_{features::kAuraDragDropSessionId};
};

TEST_F(WebContentsViewAuraTest, EnableDisableOverscroll) {
  WebContentsViewAura* view = GetView();
  view->SetOverscrollControllerEnabled(false);
  EXPECT_FALSE(view->gesture_nav_simple_);
  view->SetOverscrollControllerEnabled(true);
  EXPECT_TRUE(view->gesture_nav_simple_);
}

TEST_F(WebContentsViewAuraTest, ShowHideParent) {
  EXPECT_EQ(web_contents()->GetVisibility(), content::Visibility::VISIBLE);
  root_window()->Hide();
  EXPECT_EQ(web_contents()->GetVisibility(), content::Visibility::HIDDEN);
  root_window()->Show();
  EXPECT_EQ(web_contents()->GetVisibility(), content::Visibility::VISIBLE);
}

// The host window and the WindowTreeHost are observed for bounds changes only
// while the view's window is visible, whether it is the window itself or an
// ancestor that is hidden.
TEST_F(WebContentsViewAuraTest, ObservesHostsOnlyWhileVisible) {
  WebContentsViewAura* view = GetView();
  EXPECT_TRUE(view->IsObservingHostWindowForTesting());
  EXPECT_TRUE(view->IsObservingWindowTreeHostForTesting());

  GetNativeView()->Hide();
  EXPECT_FALSE(view->IsObservingHostWindowForTesting());
  EXPECT_FALSE(view->IsObservingWindowTreeHostForTesting());
  GetNativeView()->Show();
  EXPECT_TRUE(view->IsObservingHostWindowForTesting());
  EXPECT_TRUE(view->IsObservingWindowTreeHostForTesting());

  root_window()->Hide();
  EXPECT_FALSE(view->IsObservingHostWindowForTesting());
  EXPECT_FALSE(view->IsObservingWindowTreeHostForTesting());
  root_window()->Show();
  EXPECT_TRUE(view->IsObservingHostWindowForTesting());
  EXPECT_TRUE(view->IsObservingWindowTreeHostForTesting());

  // Out of the window tree there is nothing to observe, visible or not.
  root_window()->RemoveChild(GetNativeView());
  EXPECT_FALSE(view->IsObservingHostWindowForTesting());
  EXPECT_FALSE(view->IsObservingWindowTreeHostForTesting());
  root_window()->AddChild(GetNativeView());
  EXPECT_TRUE(view->IsObservingHostWindowForTesting());
  EXPECT_TRUE(view->IsObservingWindowTreeHostForTesting());
}

// A hidden WebContents that is still rendered, because it is captured or has
// picture-in-picture content for instance, keeps its widget shown, and the
// renderer keeps taking screen rects. RenderWidgetHostViewAura shows the
// widget's window, a child of the view's window, for exactly as long as that
// lasts, so the hosts are observed while a child window is shown even though
// the view's window is hidden.
TEST_F(WebContentsViewAuraTest, ObservesHostsWhileWidgetWindowShown) {
  WebContentsViewAura* view = GetView();
  // The test RenderWidgetHostView's window is not a child of the view's
  // window, unlike one made by RenderWidgetHostViewAura::InitAsChild().
  aura::Window* const widget_window =
      web_contents()->GetRenderWidgetHostView()->GetNativeView();
  widget_window->Hide();
  GetNativeView()->AddChild(widget_window);

  GetNativeView()->Hide();
  EXPECT_FALSE(view->IsObservingHostWindowForTesting());
  EXPECT_FALSE(view->IsObservingWindowTreeHostForTesting());

  widget_window->Show();
  EXPECT_TRUE(view->IsObservingHostWindowForTesting());
  EXPECT_TRUE(view->IsObservingWindowTreeHostForTesting());

  widget_window->Hide();
  EXPECT_FALSE(view->IsObservingHostWindowForTesting());
  EXPECT_FALSE(view->IsObservingWindowTreeHostForTesting());

  // A visible view's window is observed whatever the state of its widget.
  GetNativeView()->Show();
  EXPECT_TRUE(view->IsObservingHostWindowForTesting());
  EXPECT_TRUE(view->IsObservingWindowTreeHostForTesting());

  GetNativeView()->RemoveChild(widget_window);
  widget_window->Show();
}

TEST_F(WebContentsViewAuraTest, WebContentsDestroyedDuringClick) {
  RunCallbackOnActivation delegate(base::BindOnce(
      &RenderViewHostTestHarness::DeleteContents, base::Unretained(this)));
  web_contents()->SetDelegate(&delegate);

  // Simulates the mouse press.
  ui::MouseEvent mouse_event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(),
                             ui::EF_LEFT_MOUSE_BUTTON, 0);
  ui::EventHandler* event_handler = GetView();
  event_handler->OnMouseEvent(&mouse_event);
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  // The web-content is not activated during mouse-press on Linux.
  // See comment in WebContentsViewAura::OnMouseEvent() for more details.
  EXPECT_NE(web_contents(), nullptr);
#endif
}

TEST_F(WebContentsViewAuraTest, OccludeView) {
  EXPECT_EQ(web_contents()->GetVisibility(), Visibility::VISIBLE);
  occluding_window_->Show();
  EXPECT_EQ(web_contents()->GetVisibility(), Visibility::OCCLUDED);
  occluding_window_->Hide();
  EXPECT_EQ(web_contents()->GetVisibility(), Visibility::VISIBLE);
}

// TODO(crbug.com/40190725): Enable these tests on Fuchsia when
// OSExchangeDataProviderFactory::CreateProvider is implemented.
#if BUILDFLAG(IS_FUCHSIA)
#define MAYBE_DragDropFiles DISABLED_DragDropFiles
#define MAYBE_DragDropFilesOriginateFromRenderer \
  DISABLED_DragDropFilesOriginateFromRenderer
#define MAYBE_DragDropImageFromRenderer DISABLED_DragDropImageFromRenderer
#define MAYBE_DragDropImageFromRenderer_InaccessibleImageOmitted \
  DISABLED_DragDropImageFromRenderer_InaccessibleImageOmitted
#else
#define MAYBE_DragDropFiles DragDropFiles
#define MAYBE_DragDropFilesOriginateFromRenderer \
  DragDropFilesOriginateFromRenderer
#define MAYBE_DragDropImageFromRenderer DragDropImageFromRenderer
#define MAYBE_DragDropImageFromRenderer_InaccessibleImageOmitted \
  DragDropImageFromRenderer_InaccessibleImageOmitted
#endif

TEST_F(WebContentsViewAuraTest, MAYBE_DragDropFiles) {
  WebContentsViewAura* view = GetView();
  auto data = std::make_unique<ui::OSExchangeData>();

  const std::u16string string_data = u"Some string data";
  data->SetString(string_data);

#if BUILDFLAG(IS_WIN)
  const std::vector<ui::FileInfo> test_file_infos = {
      {base::FilePath(FILE_PATH_LITERAL("C:\\tmp\\test_file1")),
       base::FilePath()},
      {base::FilePath(FILE_PATH_LITERAL("C:\\tmp\\test_file2")),
       base::FilePath()},
      {
          base::FilePath(FILE_PATH_LITERAL("C:\\tmp\\test_file3")),
          base::FilePath(),
      },
  };
#else
  const std::vector<ui::FileInfo> test_file_infos = {
      {base::FilePath(FILE_PATH_LITERAL("/tmp/test_file1")), base::FilePath()},
      {base::FilePath(FILE_PATH_LITERAL("/tmp/test_file2")), base::FilePath()},
      {base::FilePath(FILE_PATH_LITERAL("/tmp/test_file3")), base::FilePath()},
  };
#endif
  data->SetFilenames(test_file_infos);
  data->SetFileContents(base::FilePath(FILE_PATH_LITERAL("ignored")),
                        base::byte_span_from_cstring("ignored"));

  ui::DropTargetEvent event(*data.get(), kClientPt, kScreenPt,
                            ui::DragDropTypes::DRAG_COPY);

  // Simulate drag enter.
  EXPECT_EQ(nullptr, view->current_drag_data_);
  view->OnDragEntered(event);
  ASSERT_NE(nullptr, view->current_drag_data_);

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  // By design, Linux implementations return an empty string if file data
  // is also present.
  EXPECT_TRUE(!view->current_drag_data_->text ||
              view->current_drag_data_->text->empty());
#else
  EXPECT_EQ(string_data, view->current_drag_data_->text);
#endif

  // FileContents should be ignored when Filenames exists
  // (https://crbug.com/1251482).
  EXPECT_FALSE(view->current_drag_data_->file_contents_source_url.is_valid());
  EXPECT_TRUE(view->current_drag_data_->file_contents.empty());

  std::vector<ui::FileInfo> retrieved_file_infos =
      view->current_drag_data_->filenames;
  ASSERT_EQ(test_file_infos.size(), retrieved_file_infos.size());
  for (size_t i = 0; i < retrieved_file_infos.size(); i++) {
    EXPECT_EQ(test_file_infos[i].path, retrieved_file_infos[i].path);
    EXPECT_EQ(test_file_infos[i].display_name,
              retrieved_file_infos[i].display_name);
  }

  // Simulate drop.
  auto callback = base::BindOnce(&WebContentsViewAuraTest::OnDropComplete,
                                 base::Unretained(this));
  view->RegisterDropCallbackForTesting(std::move(callback));

  base::RunLoop run_loop;
  async_drop_closure_ = run_loop.QuitClosure();

  auto drop_cb = view->GetDropCallback(event);
  ASSERT_TRUE(drop_cb);
  ui::mojom::DragOperation output_drag_op = ui::mojom::DragOperation::kNone;
  std::move(drop_cb).Run(std::move(data), output_drag_op,
                         /*drag_image_layer_owner=*/nullptr);
  run_loop.Run();

  CheckDropData(view);

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  // By design, Linux implementations returns an empty string if file data
  // is also present.
  EXPECT_TRUE(!drop_complete_data_->drop_data.text ||
              drop_complete_data_->drop_data.text->empty());
#else
  EXPECT_EQ(string_data, drop_complete_data_->drop_data.text);
#endif

  retrieved_file_infos = drop_complete_data_->drop_data.filenames;
  ASSERT_EQ(test_file_infos.size(), retrieved_file_infos.size());
  for (size_t i = 0; i < retrieved_file_infos.size(); i++) {
    EXPECT_EQ(test_file_infos[i].path, retrieved_file_infos[i].path);
    EXPECT_EQ(test_file_infos[i].display_name,
              retrieved_file_infos[i].display_name);
  }
}

TEST_F(WebContentsViewAuraTest, MAYBE_DragDropFilesOriginateFromRenderer) {
  WebContentsViewAura* view = GetView();
  auto data = std::make_unique<ui::OSExchangeData>();

  const std::u16string string_data = u"Some string data";
  data->SetString(string_data);

#if BUILDFLAG(IS_WIN)
  const std::vector<ui::FileInfo> test_file_infos = {
      {base::FilePath(FILE_PATH_LITERAL("C:\\tmp\\test_file1")),
       base::FilePath()},
      {base::FilePath(FILE_PATH_LITERAL("C:\\tmp\\test_file2")),
       base::FilePath()},
      {
          base::FilePath(FILE_PATH_LITERAL("C:\\tmp\\test_file3")),
          base::FilePath(),
      },
  };
#else
  const std::vector<ui::FileInfo> test_file_infos = {
      {base::FilePath(FILE_PATH_LITERAL("/tmp/test_file1")), base::FilePath()},
      {base::FilePath(FILE_PATH_LITERAL("/tmp/test_file2")), base::FilePath()},
      {base::FilePath(FILE_PATH_LITERAL("/tmp/test_file3")), base::FilePath()},
  };
#endif
  data->SetFilenames(test_file_infos);

  // Simulate the drag originating in the renderer process, in which case
  // any file data should be filtered out (anchor drag scenario) except in
  // CHROMEOS.
  data->MarkRendererTaintedFromOrigin(url::Origin());

  ui::DropTargetEvent event(*data.get(), kClientPt, kScreenPt,
                            ui::DragDropTypes::DRAG_COPY);

  // Simulate drag enter.
  EXPECT_EQ(nullptr, view->current_drag_data_);
  view->OnDragEntered(event);
  ASSERT_NE(nullptr, view->current_drag_data_);

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  // By design, Linux implementations return an empty string if file data
  // is also present.
  EXPECT_TRUE(!view->current_drag_data_->text ||
              view->current_drag_data_->text->empty());
#else
  EXPECT_EQ(string_data, view->current_drag_data_->text);
#endif

#if BUILDFLAG(IS_CHROMEOS)
  ASSERT_FALSE(view->current_drag_data_->filenames.empty());
#else
  ASSERT_TRUE(view->current_drag_data_->filenames.empty());
#endif

  // Simulate drop.
  auto callback = base::BindOnce(&WebContentsViewAuraTest::OnDropComplete,
                                 base::Unretained(this));
  view->RegisterDropCallbackForTesting(std::move(callback));

  base::RunLoop run_loop;
  async_drop_closure_ = run_loop.QuitClosure();

  auto drop_cb = view->GetDropCallback(event);
  ASSERT_TRUE(drop_cb);
  ui::mojom::DragOperation output_drag_op = ui::mojom::DragOperation::kNone;
  std::move(drop_cb).Run(std::move(data), output_drag_op,
                         /*drag_image_layer_owner=*/nullptr);
  run_loop.Run();

  CheckDropData(view);

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  // By design, Linux implementations returns an empty string if file data is
  // also present.
  EXPECT_TRUE(!drop_complete_data_->drop_data.text ||
              drop_complete_data_->drop_data.text->empty());
#else
  EXPECT_EQ(string_data, drop_complete_data_->drop_data.text);
#endif

#if BUILDFLAG(IS_CHROMEOS)
  // CHROMEOS never filters out files from a drop, even if the drag
  // originated from a renderer, because otherwise, it breaks the Files app.
  ASSERT_FALSE(drop_complete_data_->drop_data.filenames.empty());
#else
  ASSERT_TRUE(drop_complete_data_->drop_data.filenames.empty());
#endif
}

TEST_F(WebContentsViewAuraTest, MAYBE_DragDropImageFromRenderer) {
  WebContentsViewAura* view = GetView();

  const base::FilePath filename(FILE_PATH_LITERAL("image.jpg"));
  const GURL source_url("file:///image.jpg");
  const base::span<const uint8_t> file_contents =
      base::byte_span_from_cstring("contents");
  const std::string url_spec = "http://example.com/image.jpg";
  const GURL url(url_spec);
  const std::u16string url_title = u"";
  const std::u16string html = u"<img src='http://example.com/image.jpg'>";

  auto data = std::make_unique<ui::OSExchangeData>();

#if BUILDFLAG(IS_LINUX) && BUILDFLAG(SUPPORTS_OZONE_X11)
  // FileContents drag-drop in X relies on XDragDropClient::InitDrag() setting
  // window property 'XdndDirectSave0' to filename. Since XDragDropClient is not
  // created in this unittest, we will set this property manually to allow
  // XOSExchangeDataProvider::GetFileContents() to succeed.
  if (ui::OzonePlatform::GetPlatformNameForTest() == "x11") {
    auto* connection = x11::Connection::Get();
    x11::Window xwindow = connection->CreateDummyWindow("Test Window");
    connection->SetStringProperty(
        xwindow, connection->GetAtom("XdndDirectSave0"),
        connection->GetAtom("text/plain"), "image.jpg");
    data = std::make_unique<ui::OSExchangeData>(
        std::make_unique<ui::XOSExchangeDataProvider>(
            xwindow, xwindow, ui::SelectionFormatMap()));
  }
#endif  // BUILDFLAG(IS_LINUX) && BUILDFLAG(SUPPORTS_OZONE_X11)

  // As per WebContentsViewAura::PrepareDragData(), we must call
  // SetFileContents() before SetURL() to get the expected contents since
  // SetURL() creates a synthesized <filename>.url shortcut.
  data->SetFileContents(filename, file_contents);
  data->SetURL(url, url_title);
  data->SetHtml(html, GURL());
  data->MarkRendererTaintedFromOrigin(url::Origin());

  ui::DropTargetEvent event(*data.get(), kClientPt, kScreenPt,
                            ui::DragDropTypes::DRAG_COPY);

  // Simulate drag enter.
  EXPECT_EQ(nullptr, view->current_drag_data_);
  view->OnDragEntered(event);
  ASSERT_NE(nullptr, view->current_drag_data_);

  EXPECT_EQ(base::ASCIIToUTF16(url_spec), *view->current_drag_data_->text);
  EXPECT_EQ(url_spec, view->current_drag_data_->url_infos.front().url);
  EXPECT_EQ(url_title, view->current_drag_data_->url_infos.front().title);
  EXPECT_TRUE(view->current_drag_data_->filenames.empty());
  EXPECT_EQ(file_contents, view->current_drag_data_->file_contents);
  EXPECT_TRUE(view->current_drag_data_->file_contents_image_accessible);
  EXPECT_EQ(source_url, view->current_drag_data_->file_contents_source_url);
  EXPECT_EQ(FILE_PATH_LITERAL("jpg"),
            view->current_drag_data_->file_contents_filename_extension);
  EXPECT_EQ("", view->current_drag_data_->file_contents_content_disposition);

  // Simulate drop.
  auto callback = base::BindOnce(&WebContentsViewAuraTest::OnDropComplete,
                                 base::Unretained(this));
  view->RegisterDropCallbackForTesting(std::move(callback));

  base::RunLoop run_loop;
  async_drop_closure_ = run_loop.QuitClosure();

  auto drop_cb = view->GetDropCallback(event);
  ASSERT_TRUE(drop_cb);
  ui::mojom::DragOperation output_drag_op = ui::mojom::DragOperation::kNone;
  std::move(drop_cb).Run(std::move(data), output_drag_op,
                         /*drag_image_layer_owner=*/nullptr);
  run_loop.Run();

  CheckDropData(view);

  EXPECT_EQ(base::ASCIIToUTF16(url_spec), drop_complete_data_->drop_data.text);
  EXPECT_EQ(url_spec, drop_complete_data_->drop_data.url_infos.front().url);
  EXPECT_EQ(url_title, drop_complete_data_->drop_data.url_infos.front().title);
  EXPECT_TRUE(drop_complete_data_->drop_data.filenames.empty());
  EXPECT_EQ(file_contents, drop_complete_data_->drop_data.file_contents);
  EXPECT_TRUE(drop_complete_data_->drop_data.file_contents_image_accessible);
  EXPECT_EQ(source_url,
            drop_complete_data_->drop_data.file_contents_source_url);
  EXPECT_EQ(FILE_PATH_LITERAL("jpg"),
            drop_complete_data_->drop_data.file_contents_filename_extension);
  EXPECT_EQ("",
            drop_complete_data_->drop_data.file_contents_content_disposition);
}

TEST_F(WebContentsViewAuraTest,
       MAYBE_DragDropImageFromRenderer_InaccessibleImageOmitted) {
  WebContentsViewAura* view = GetView();

  DropData initiating_drop_data;
  initiating_drop_data.file_contents = {0x89, 0x50, 0x4E, 0x47};
  initiating_drop_data.file_contents_image_accessible = false;

  view->drag_security_info_.OnDragInitiated(
      static_cast<RenderWidgetHostImpl*>(main_rfh()->GetRenderWidgetHost()),
      initiating_drop_data);

  EXPECT_TRUE(view->drag_security_info_.did_initiate());
  EXPECT_FALSE(view->drag_security_info_.IsImageAccessibleFromFrame());

  const base::FilePath filename(FILE_PATH_LITERAL("image.jpg"));
  const base::span<const uint8_t> file_contents =
      base::byte_span_from_cstring("contents");
  const std::string url_spec = "http://example.com/image.jpg";
  const GURL url(url_spec);

  auto data = std::make_unique<ui::OSExchangeData>();

#if BUILDFLAG(IS_LINUX) && BUILDFLAG(SUPPORTS_OZONE_X11)
  if (ui::OzonePlatform::GetPlatformNameForTest() == "x11") {
    auto* connection = x11::Connection::Get();
    x11::Window xwindow = connection->CreateDummyWindow("Test Window");
    connection->SetStringProperty(
        xwindow, connection->GetAtom("XdndDirectSave0"),
        connection->GetAtom("text/plain"), "image.jpg");
    data = std::make_unique<ui::OSExchangeData>(
        std::make_unique<ui::XOSExchangeDataProvider>(
            xwindow, xwindow, ui::SelectionFormatMap()));
  }
#endif  // BUILDFLAG(IS_LINUX) && BUILDFLAG(SUPPORTS_OZONE_X11)

  data->SetFileContents(filename, file_contents);
  data->SetURL(url, u"");
  data->MarkRendererTaintedFromOrigin(url::Origin());

  ui::DropTargetEvent event(*data.get(), kClientPt, kScreenPt,
                            ui::DragDropTypes::DRAG_COPY);

  view->OnDragEntered(event);
  EXPECT_NE(nullptr, view->current_drag_data_);
  if (view->current_drag_data_) {
    EXPECT_TRUE(view->current_drag_data_->file_contents.empty());
    EXPECT_FALSE(view->current_drag_data_->file_contents_image_accessible);
  }

  auto callback = base::BindOnce(&WebContentsViewAuraTest::OnDropComplete,
                                 base::Unretained(this));
  view->RegisterDropCallbackForTesting(std::move(callback));

  base::RunLoop run_loop;
  async_drop_closure_ = run_loop.QuitClosure();

  auto drop_cb = view->GetDropCallback(event);
  EXPECT_TRUE(drop_cb);
  if (drop_cb) {
    ui::mojom::DragOperation output_drag_op = ui::mojom::DragOperation::kNone;
    std::move(drop_cb).Run(std::move(data), output_drag_op,
                           /*drag_image_layer_owner=*/nullptr);
    run_loop.Run();

    CheckDropData(view);
    EXPECT_TRUE(drop_complete_data_->drop_data.file_contents.empty());
    EXPECT_FALSE(drop_complete_data_->drop_data.file_contents_image_accessible);
  }
}

#if BUILDFLAG(IS_WIN)

TEST_F(WebContentsViewAuraTest, DragDropVirtualFiles) {
  WebContentsViewAura* view = GetView();
  auto data = std::make_unique<ui::OSExchangeData>();

  const std::u16string string_data = u"Some string data";
  data->SetString(string_data);

  const std::vector<std::pair<base::FilePath, base::span<const uint8_t>>>
      test_filenames_and_contents = {
          {base::FilePath(FILE_PATH_LITERAL("filename.txt")),
           base::byte_span_from_cstring("just some data")},
          {base::FilePath(FILE_PATH_LITERAL("another filename.txt")),
           base::byte_span_from_cstring("just some data\0with\0nulls")},
          {base::FilePath(FILE_PATH_LITERAL("and another filename.txt")),
           base::byte_span_from_cstring("just some more data")},
      };

  // Simulate windows explorer behavior for files from zip
  data->provider().SetVirtualFileContentsForTesting(
      test_filenames_and_contents, TYMED_ISTREAM,
      /*show_cfhdrop_without_data=*/true);
  ui::DropTargetEvent event(*data.get(), kClientPt, kScreenPt,
                            ui::DragDropTypes::DRAG_COPY);

  // Simulate drag enter.
  EXPECT_EQ(nullptr, view->current_drag_data_);
  view->OnDragEntered(event);
  ASSERT_NE(nullptr, view->current_drag_data_);

  EXPECT_EQ(string_data, view->current_drag_data_->text);

  const base::FilePath path_placeholder(FILE_PATH_LITERAL("temp.tmp"));
  std::vector<ui::FileInfo> retrieved_file_infos =
      view->current_drag_data_->filenames;
  ASSERT_EQ(test_filenames_and_contents.size(), retrieved_file_infos.size());
  for (size_t i = 0; i < retrieved_file_infos.size(); i++) {
    EXPECT_EQ(test_filenames_and_contents[i].first,
              retrieved_file_infos[i].display_name);
    EXPECT_EQ(path_placeholder, retrieved_file_infos[i].path);
  }

  // Simulate drop (completes asynchronously since virtual file data is
  // present).
  auto callback = base::BindOnce(&WebContentsViewAuraTest::OnDropComplete,
                                 base::Unretained(this));
  view->RegisterDropCallbackForTesting(std::move(callback));

  base::RunLoop run_loop;
  async_drop_closure_ = run_loop.QuitClosure();

  auto drop_cb = view->GetDropCallback(event);
  ASSERT_TRUE(drop_cb);
  ui::mojom::DragOperation output_drag_op = ui::mojom::DragOperation::kNone;
  std::move(drop_cb).Run(std::move(data), output_drag_op,
                         /*drag_image_layer_owner=*/nullptr);
  run_loop.Run();

  CheckDropData(view);

  EXPECT_EQ(string_data, drop_complete_data_->drop_data.text);

  base::FilePath temp_dir;
  EXPECT_TRUE(base::GetTempDir(&temp_dir));

  retrieved_file_infos = drop_complete_data_->drop_data.filenames;
  ASSERT_EQ(test_filenames_and_contents.size(), retrieved_file_infos.size());
  for (size_t i = 0; i < retrieved_file_infos.size(); i++) {
    EXPECT_EQ(test_filenames_and_contents[i].first,
              retrieved_file_infos[i].display_name);
    // Check if the temp files that back the virtual files are actually created
    // in the temp directory. Need to compare long file paths here because
    // GetTempDir can return a short ("8.3") path if the test is run
    // under a username that is too long.
    EXPECT_EQ(base::MakeLongFilePath(temp_dir),
              base::MakeLongFilePath(retrieved_file_infos[i].path.DirName()));
    EXPECT_EQ(test_filenames_and_contents[i].first.Extension(),
              retrieved_file_infos[i].path.Extension());
    std::optional<std::vector<uint8_t>> read_contents =
        ReadFileToBytes(retrieved_file_infos[i].path);
    ASSERT_TRUE(read_contents.has_value());
    EXPECT_EQ(test_filenames_and_contents[i].second, read_contents.value());
  }
}

// Ensures that when two virtual file drops overlap, navigations during the
// first drop's extraction are correctly respected and disallow the drop.
// This is a regression test for https://crbug.com/503720291.
TEST_F(WebContentsViewAuraSessionIdTest,
       DragDropVirtualFilesNavigationObservedAcrossOverlappingDrops) {
  WebContentsViewAura* view = GetView();

  // First virtual file drop.
  auto first_provider = std::make_unique<DeferredVirtualFileProvider>();
  DeferredVirtualFileProvider* first_provider_ptr = first_provider.get();
  auto first_data =
      std::make_unique<ui::OSExchangeData>(std::move(first_provider));
  ui::DropTargetEvent first_event(*first_data.get(), kClientPt, kScreenPt,
                                  ui::DragDropTypes::DRAG_COPY);
  view->OnDragEntered(first_event);
  ASSERT_NE(nullptr, view->current_drag_data_);

  std::optional<bool> first_drop_allowed;
  view->RegisterDropCallbackForTesting(base::BindLambdaForTesting(
      [&](RenderWidgetHostImpl*, const DropData&, const gfx::PointF&,
          const gfx::PointF&, int,
          bool drop_allowed) { first_drop_allowed = drop_allowed; }));

  ui::mojom::DragOperation output_drag_op = ui::mojom::DragOperation::kNone;
  auto first_drop_cb = view->GetDropCallback(first_event);
  ASSERT_TRUE(first_drop_cb);
  std::move(first_drop_cb)
      .Run(std::move(first_data), output_drag_op,
           /*drag_image_layer_owner=*/nullptr);
  DeferredVirtualFileProvider::TempFilesCallback first_temp_files_cb =
      first_provider_ptr->TakePendingCallback();
  ASSERT_TRUE(first_temp_files_cb);

  // A navigation completes while the first drop's temp-file retrieval is
  // pending.
  NavigateAndCommit(GURL("https://b.test/"));

  // A second virtual file drag enters and is dropped while the first drop's
  // temp-file retrieval is still pending.
  auto second_provider = std::make_unique<DeferredVirtualFileProvider>();
  DeferredVirtualFileProvider* second_provider_ptr = second_provider.get();
  auto second_data =
      std::make_unique<ui::OSExchangeData>(std::move(second_provider));
  ui::DropTargetEvent second_event(*second_data.get(), kClientPt, kScreenPt,
                                   ui::DragDropTypes::DRAG_COPY);
  view->OnDragEntered(second_event);
  ASSERT_NE(nullptr, view->current_drag_data_);

  auto second_drop_cb = view->GetDropCallback(second_event);
  ASSERT_TRUE(second_drop_cb);
  std::move(second_drop_cb)
      .Run(std::move(second_data), output_drag_op,
           /*drag_image_layer_owner=*/nullptr);
  DeferredVirtualFileProvider::TempFilesCallback second_temp_files_cb =
      second_provider_ptr->TakePendingCallback();
  ASSERT_TRUE(second_temp_files_cb);
  const uint64_t second_drag_session_id = view->drag_session_id_;

  // Temp-file retrieval for the first drop completes.
  std::move(first_temp_files_cb)
      .Run({{base::FilePath(FILE_PATH_LITERAL("first.tmp")),
             base::FilePath(FILE_PATH_LITERAL("file.txt"))}});

  // The first drop must be disallowed because the page navigated after that
  // drop was initiated, regardless of any later drag activity.
  ASSERT_TRUE(first_drop_allowed.has_value());
  EXPECT_FALSE(first_drop_allowed.value());
  EXPECT_EQ(second_drag_session_id, view->drag_session_id_);
  EXPECT_TRUE(view->drag_in_progress_);
}

TEST_F(WebContentsViewAuraTest, DragDropVirtualFiles_DestroyDuringExtraction) {
  WebContentsViewAura* view = GetView();

  // First virtual file drop.
  auto provider = std::make_unique<DeferredVirtualFileProvider>();
  DeferredVirtualFileProvider* provider_ptr = provider.get();
  auto data = std::make_unique<ui::OSExchangeData>(std::move(provider));
  ui::DropTargetEvent event(*data.get(), kClientPt, kScreenPt,
                            ui::DragDropTypes::DRAG_COPY);
  view->OnDragEntered(event);

  auto drop_cb = view->GetDropCallback(event);
  ASSERT_TRUE(drop_cb);
  ui::mojom::DragOperation output_drag_op = ui::mojom::DragOperation::kNone;
  std::move(drop_cb).Run(std::move(data), output_drag_op,
                         /*drag_image_layer_owner=*/nullptr);
  DeferredVirtualFileProvider::TempFilesCallback temp_files_cb =
      provider_ptr->TakePendingCallback();
  ASSERT_TRUE(temp_files_cb);

  // Destroy WebContents (and thus WebContentsViewAura) while extraction is
  // pending.
  DeleteContents();

  // Now run the callback. It should not crash.
  std::move(temp_files_cb)
      .Run({{base::FilePath(FILE_PATH_LITERAL("first.tmp")),
             base::FilePath(FILE_PATH_LITERAL("file.txt"))}});
}

TEST_F(WebContentsViewAuraTest, DragDropVirtualFiles_UnrelatedNavigation) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAuraDragDropSessionId);
  WebContentsViewAura* view = GetView();

  NavigateAndCommit(GURL("https://a.test/"));

  // First virtual file drop.
  auto provider = std::make_unique<DeferredVirtualFileProvider>();
  DeferredVirtualFileProvider* provider_ptr = provider.get();
  auto data = std::make_unique<ui::OSExchangeData>(std::move(provider));
  ui::DropTargetEvent event(*data.get(), kClientPt, kScreenPt,
                            ui::DragDropTypes::DRAG_COPY);
  view->OnDragEntered(event);

  std::optional<bool> drop_allowed;
  view->RegisterDropCallbackForTesting(base::BindLambdaForTesting(
      [&](RenderWidgetHostImpl*, const DropData& drop, const gfx::PointF&,
          const gfx::PointF&, int, bool allowed) {
        drop_allowed = allowed;
        ASSERT_EQ(1u, drop.filenames.size());
        EXPECT_EQ(base::FilePath(FILE_PATH_LITERAL("first.tmp")),
                  drop.filenames.front().path);
      }));

  auto drop_cb = view->GetDropCallback(event);
  ASSERT_TRUE(drop_cb);
  ui::mojom::DragOperation output_drag_op = ui::mojom::DragOperation::kNone;
  std::move(drop_cb).Run(std::move(data), output_drag_op,
                         /*drag_image_layer_owner=*/nullptr);
  DeferredVirtualFileProvider::TempFilesCallback temp_files_cb =
      provider_ptr->TakePendingCallback();
  ASSERT_TRUE(temp_files_cb);

  // The target exits during extraction, but the original document stays live.
  view->OnDragExited();
  // Create and navigate an unrelated WebContents.
  std::unique_ptr<WebContents> unrelated_contents = CreateTestWebContents();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      unrelated_contents.get(), GURL("https://unrelated.test/"));

  // Temp-file retrieval for the drop completes.
  std::move(temp_files_cb)
      .Run({{base::FilePath(FILE_PATH_LITERAL("first.tmp")),
             base::FilePath(FILE_PATH_LITERAL("file.txt"))}});

  // The drop should still be allowed because the navigation was in an unrelated
  // WebContents.
  ASSERT_TRUE(drop_allowed.has_value());
  EXPECT_TRUE(drop_allowed.value());
}

TEST_F(WebContentsViewAuraTest, DragDropVirtualFilesOriginateFromRenderer) {
  WebContentsViewAura* view = GetView();
  auto data = std::make_unique<ui::OSExchangeData>();

  const std::u16string string_data = u"Some string data";
  data->SetString(string_data);

  const std::vector<std::pair<base::FilePath, base::span<const uint8_t>>>
      test_filenames_and_contents = {
          {base::FilePath(FILE_PATH_LITERAL("filename.txt")),
           base::byte_span_from_cstring("just some data")},
          {base::FilePath(FILE_PATH_LITERAL("another filename.txt")),
           base::byte_span_from_cstring("just some data\0with\0nulls")},
          {base::FilePath(FILE_PATH_LITERAL("and another filename.txt")),
           base::byte_span_from_cstring("just some more data")},
      };

  data->provider().SetVirtualFileContentsForTesting(test_filenames_and_contents,
                                                    TYMED_ISTREAM);

  // Simulate the drag originating in the renderer process, in which case
  // any file data should be filtered out (anchor drag scenario).
  data->MarkRendererTaintedFromOrigin(url::Origin());

  ui::DropTargetEvent event(*data.get(), kClientPt, kScreenPt,
                            ui::DragDropTypes::DRAG_COPY);

  // Simulate drag enter.
  EXPECT_EQ(nullptr, view->current_drag_data_);
  view->OnDragEntered(event);
  ASSERT_NE(nullptr, view->current_drag_data_);

  EXPECT_EQ(string_data, view->current_drag_data_->text);

  ASSERT_TRUE(view->current_drag_data_->filenames.empty());

  // Simulate drop (completes asynchronously since virtual file data is
  // present).
  auto callback = base::BindOnce(&WebContentsViewAuraTest::OnDropComplete,
                                 base::Unretained(this));
  view->RegisterDropCallbackForTesting(std::move(callback));

  base::RunLoop run_loop;
  async_drop_closure_ = run_loop.QuitClosure();

  auto drop_cb = view->GetDropCallback(event);
  ASSERT_TRUE(drop_cb);
  ui::mojom::DragOperation output_drag_op = ui::mojom::DragOperation::kNone;
  std::move(drop_cb).Run(std::move(data), output_drag_op,
                         /*drag_image_layer_owner=*/nullptr);
  run_loop.Run();

  CheckDropData(view);

  EXPECT_EQ(string_data, drop_complete_data_->drop_data.text);

  ASSERT_TRUE(drop_complete_data_->drop_data.filenames.empty());
}

TEST_F(WebContentsViewAuraTest, DragDropUrlData) {
  WebContentsViewAura* view = GetView();
  auto data = std::make_unique<ui::OSExchangeData>();
  data->MarkRendererTaintedFromOrigin(url::Origin());

  const std::string url_spec = "https://www.wikipedia.org/";
  const GURL url(url_spec);
  const std::u16string url_title = u"Wikipedia";
  data->SetURL(url, url_title);

  // SetUrl should also add a virtual .url (internet shortcut) file.
  std::optional<std::vector<ui::FileInfo>> file_infos =
      data->GetVirtualFilenames();
  ASSERT_TRUE(file_infos.has_value());
  ASSERT_EQ(1ULL, file_infos.value().size());
  EXPECT_EQ(base::FilePath(base::UTF16ToWide(url_title) + L".download"),
            file_infos.value()[0].display_name);

  ui::DropTargetEvent event(*data.get(), kClientPt, kScreenPt,
                            ui::DragDropTypes::DRAG_COPY);

  // Simulate drag enter.
  EXPECT_EQ(nullptr, view->current_drag_data_);
  view->OnDragEntered(event);
  ASSERT_NE(nullptr, view->current_drag_data_);

  EXPECT_EQ(url_spec, view->current_drag_data_->url_infos.front().url);
  EXPECT_EQ(url_title, view->current_drag_data_->url_infos.front().title);

  // Virtual files should not have been retrieved if url data present.
  EXPECT_TRUE(view->current_drag_data_->filenames.empty());
  // Shortcut *.url file contents created by SetURL() should be ignored
  // (https://crbug.com/1274395).
  EXPECT_TRUE(view->current_drag_data_->file_contents_source_url.is_empty());
  EXPECT_TRUE(view->current_drag_data_->file_contents.empty());

  // Simulate drop (completes asynchronously since virtual file data is
  // present).
  auto callback = base::BindOnce(&WebContentsViewAuraTest::OnDropComplete,
                                 base::Unretained(this));
  view->RegisterDropCallbackForTesting(std::move(callback));

  base::RunLoop run_loop;
  async_drop_closure_ = run_loop.QuitClosure();

  auto drop_cb = view->GetDropCallback(event);
  ASSERT_TRUE(drop_cb);
  ui::mojom::DragOperation output_drag_op = ui::mojom::DragOperation::kNone;
  std::move(drop_cb).Run(std::move(data), output_drag_op,
                         /*drag_image_layer_owner=*/nullptr);
  run_loop.Run();

  CheckDropData(view);

  EXPECT_EQ(url_spec, drop_complete_data_->drop_data.url_infos.front().url);
  EXPECT_EQ(url_title, drop_complete_data_->drop_data.url_infos.front().title);

  // Virtual files should not have been retrieved if url data present.
  EXPECT_TRUE(drop_complete_data_->drop_data.filenames.empty());
  EXPECT_TRUE(
      drop_complete_data_->drop_data.file_contents_source_url.is_empty());
  EXPECT_TRUE(drop_complete_data_->drop_data.file_contents.empty());
}
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_CHROMEOS)

TEST_F(WebContentsViewAuraTest, StartDragging) {
  const char kGmailUrl[] = "http://mail.google.com/";
  NavigateAndCommit(GURL(kGmailUrl));
  FocusWebContentsOnMainFrame();

  TestDragDropClient drag_drop_client(root_window());

  WebContentsViewAura* view = GetView();
  // This condition is needed to avoid calling WebContentsViewAura::EndDrag
  // which will result NOTREACHED being called in
  // `RenderWidgetHostViewBase::TransformPointToCoordSpaceForView`.
  view->drag_in_progress_ = true;

  DropData drop_data;
  drop_data.text.emplace(u"Hello World!");
  UpdateLeftMouseState(view->GetContentNativeView(),
                       ui::EventType::kMousePressed);
  view->StartDragging(*main_rfh(), drop_data,
                      blink::DragOperationsMask::kDragOperationNone,
                      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(),
                      blink::mojom::DragEventSourceInfo());

  ui::OSExchangeData* exchange_data = drag_drop_client.GetDragDropData();
  EXPECT_TRUE(exchange_data);
  EXPECT_TRUE(exchange_data->GetSource());
  EXPECT_TRUE(exchange_data->GetSource()->IsUrlType());
  EXPECT_EQ(*(exchange_data->GetSource()->GetURL()), GURL(kGmailUrl));
}

namespace {

std::unique_ptr<ui::OSExchangeData> MakeExchangeDataWithFilesAppCustomTypes(
    const GURL& source_url) {
  std::unordered_map<std::u16string, std::u16string> custom_data;
  custom_data[u"fs/tag"] = u"filemanager-data";
  custom_data[u"fs/sources"] =
      u"filesystem:chrome://file-manager/external/Downloads-hash/a.txt";
  custom_data[u"fs/sourceRootURL"] =
      u"filesystem:chrome://file-manager/external/Downloads-hash/";
  custom_data[u"text/custom"] = u"other";
  base::Pickle pickle;
  ui::WriteCustomDataToPickle(custom_data, &pickle);

  auto data = std::make_unique<ui::OSExchangeData>(
      std::make_unique<ui::OSExchangeDataProviderNonBacked>());
  data->SetPickledData(ui::ClipboardFormatType::DataTransferCustomType(),
                       pickle);
  data->SetSource(std::make_unique<ui::DataTransferEndpoint>(source_url));
  return data;
}

}  // namespace

// The 'fs/*' DataTransfer custom-data types are used by the ChromeOS Files app
// to carry filesystem URLs between its own windows. They must only be honoured
// when the drag source is a WebUI page; drags from ordinary web content should
// have them removed before reaching the drop target so that targets which
// resolve them (e.g. the Files app) only act on data the app itself produced.
TEST_F(WebContentsViewAuraTest, DragEnterFilesAppCustomTypesFromWebSource) {
  WebContentsViewAura* view = GetView();
  auto data =
      MakeExchangeDataWithFilesAppCustomTypes(GURL("https://www.example.com/"));

  ui::DropTargetEvent event(*data.get(), kClientPt, kScreenPt,
                            ui::DragDropTypes::DRAG_COPY);
  EXPECT_EQ(nullptr, view->current_drag_data_);
  view->OnDragEntered(event);
  ASSERT_NE(nullptr, view->current_drag_data_);

  const auto& custom_data = view->current_drag_data_->custom_data;
  EXPECT_EQ(custom_data.end(), custom_data.find(u"fs/tag"));
  EXPECT_EQ(custom_data.end(), custom_data.find(u"fs/sources"));
  EXPECT_EQ(custom_data.end(), custom_data.find(u"fs/sourceRootURL"));
  ASSERT_NE(custom_data.end(), custom_data.find(u"text/custom"));
  EXPECT_EQ(u"other", custom_data.at(u"text/custom"));
}

TEST_F(WebContentsViewAuraTest, DragEnterFilesAppCustomTypesFromWebUISource) {
  WebContentsViewAura* view = GetView();
  auto data =
      MakeExchangeDataWithFilesAppCustomTypes(GURL("chrome://file-manager/"));

  ui::DropTargetEvent event(*data.get(), kClientPt, kScreenPt,
                            ui::DragDropTypes::DRAG_COPY);
  EXPECT_EQ(nullptr, view->current_drag_data_);
  view->OnDragEntered(event);
  ASSERT_NE(nullptr, view->current_drag_data_);

  const auto& custom_data = view->current_drag_data_->custom_data;
  EXPECT_NE(custom_data.end(), custom_data.find(u"fs/tag"));
  EXPECT_NE(custom_data.end(), custom_data.find(u"fs/sources"));
  EXPECT_NE(custom_data.end(), custom_data.find(u"fs/sourceRootURL"));
  EXPECT_NE(custom_data.end(), custom_data.find(u"text/custom"));
}

#endif  // BUILDFLAG(IS_CHROMEOS)

class BlockDragContentBrowserClient : public ContentBrowserClient {
 public:
  bool IsDragAllowedByPolicy(const ClipboardEndpoint& source,
                             const DropData& drop_data) override {
    return false;
  }
};

TEST_F(WebContentsViewAuraTest, StartDraggingBlockedByPolicy) {
  const char kGmailUrl[] = "http://mail.google.com/";
  NavigateAndCommit(GURL(kGmailUrl));
  FocusWebContentsOnMainFrame();

  BlockDragContentBrowserClient block_drag_client;
  ContentBrowserClient* old_client = SetBrowserClientForTesting(&block_drag_client);

  TestDragDropClient drag_drop_client(root_window());

  WebContentsViewAura* view = GetView();
  view->drag_in_progress_ = true;

  DropData drop_data;
  drop_data.text.emplace(u"Restricted Text");

  // Verify initial state
  EXPECT_FALSE(view->drag_security_info_.did_initiate());

  // Attempt the first drag. It should be blocked by policy.
  view->StartDragging(*main_rfh(), drop_data,
                      blink::DragOperationsMask::kDragOperationNone,
                      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(),
                      blink::mojom::DragEventSourceInfo());

  // Verify that the state was properly cleared after being blocked.
  // If the bug is present, did_initiate() would incorrectly remain true.
  EXPECT_FALSE(view->drag_security_info_.did_initiate());

  // Attempt a second drag to ensure it doesn't early-return due to dirty state.
  view->StartDragging(*main_rfh(), drop_data,
                      blink::DragOperationsMask::kDragOperationNone,
                      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(),
                      blink::mojom::DragEventSourceInfo());

  EXPECT_FALSE(view->drag_security_info_.did_initiate());

  SetBrowserClientForTesting(old_client);
}

// Returns an off-the-record BrowserContext as the user BrowserContext of any
// frame.
class OffTheRecordUserContentBrowserClient : public ContentBrowserClient {
 public:
  OffTheRecordUserContentBrowserClient() {
    browser_context_.set_is_off_the_record(true);
  }

  // ContentBrowserClient:
  BrowserContext* GetUserBrowserContext(WebContents& web_contents) override {
    return &browser_context_;
  }

 private:
  TestBrowserContext browser_context_;
};

#if BUILDFLAG(IS_CHROMEOS)
// Tests that the source endpoint of a drag uses the off-the-record state of the
// user BrowserContext, instead of that of the WebContents.
TEST_F(WebContentsViewAuraTest, StartDraggingUsesUserBrowserContext) {
  NavigateAndCommit(GURL("https://google.com/"));
  FocusWebContentsOnMainFrame();

  OffTheRecordUserContentBrowserClient browser_client;
  ScopedContentBrowserClientSetting browser_client_setting(&browser_client);

  TestDragDropClient drag_drop_client(root_window());

  WebContentsViewAura* view = GetView();
  view->drag_in_progress_ = true;

  DropData drop_data;
  drop_data.text.emplace(u"Hello World!");
  UpdateLeftMouseState(view->GetContentNativeView(),
                       ui::EventType::kMousePressed);
  view->StartDragging(*main_rfh(), drop_data,
                      blink::DragOperationsMask::kDragOperationNone,
                      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(),
                      blink::mojom::DragEventSourceInfo());

  ui::OSExchangeData* exchange_data = drag_drop_client.GetDragDropData();
  ASSERT_TRUE(exchange_data);
  ASSERT_TRUE(exchange_data->GetSource());
  EXPECT_TRUE(exchange_data->GetSource()->off_the_record());
}
#endif  // BUILDFLAG(IS_CHROMEOS)

// Tests that the destination endpoint of a drag uses the off-the-record state
// of the user BrowserContext, instead of that of the WebContents.
TEST_F(WebContentsViewAuraTest, DragUpdatedUsesUserBrowserContext) {
  NavigateAndCommit(GURL("https://google.com/"));
  FocusWebContentsOnMainFrame();

  WebContentsViewAura* view = GetView();
  auto data = std::make_unique<ui::OSExchangeData>();
  ui::DropTargetEvent event(*data.get(), kClientPt, kScreenPt,
                            ui::DragDropTypes::DRAG_COPY);
  EXPECT_TRUE(view->OnDragUpdated(event).data_endpoint.IsUrlType());

  OffTheRecordUserContentBrowserClient browser_client;
  ScopedContentBrowserClientSetting browser_client_setting(&browser_client);
  EXPECT_FALSE(view->OnDragUpdated(event).data_endpoint.IsUrlType());
}

TEST_F(WebContentsViewAuraTest,
       RejectDragFromPrivilegedWebContentsToNonPrivilegedWebContents) {
  WebContentsViewAura* view = GetView();
  auto data = std::make_unique<ui::OSExchangeData>();
  data->MarkAsFromPrivileged();
  ui::DropTargetEvent event(*data.get(), kClientPt, kScreenPt,
                            ui::DragDropTypes::DRAG_MOVE);
  // Simulate drag enter.
  EXPECT_EQ(nullptr, view->current_drag_data_);
  view->OnDragEntered(event);
  ASSERT_EQ(nullptr, view->current_drag_data_);
}

TEST_F(WebContentsViewAuraTest,
       AcceptDragFromPrivilegedWebContentsToPrivilegedWebContents) {
  WebContentsViewAura* view = GetView();
  PrivilegedWebContentsDelegate delegate;
  web_contents()->SetDelegate(&delegate);
  auto data = std::make_unique<ui::OSExchangeData>();
  data->MarkAsFromPrivileged();
  ui::DropTargetEvent event(*data.get(), kClientPt, kScreenPt,
                            ui::DragDropTypes::DRAG_MOVE);
  // Simulate drag enter.
  EXPECT_EQ(nullptr, view->current_drag_data_);
  view->OnDragEntered(event);
  ASSERT_NE(nullptr, view->current_drag_data_);
}

TEST_F(WebContentsViewAuraTest,
       RejectDragFromNonPrivilegedWebContentsToPrivilegedWebContents) {
  WebContentsViewAura* view = GetView();
  PrivilegedWebContentsDelegate delegate;
  web_contents()->SetDelegate(&delegate);
  auto data = std::make_unique<ui::OSExchangeData>();
  ui::DropTargetEvent event(*data.get(), kClientPt, kScreenPt,
                            ui::DragDropTypes::DRAG_MOVE);
  // Simulate drag enter.
  EXPECT_EQ(nullptr, view->current_drag_data_);
  view->OnDragEntered(event);
  ASSERT_EQ(nullptr, view->current_drag_data_);
}

TEST_F(WebContentsViewAuraTest, StartDragFromPrivilegedWebContents) {
  const char kGoogleUrl[] = "https://google.com/";
  NavigateAndCommit(GURL(kGoogleUrl));

  TestDragDropClient drag_drop_client(root_window());

  // Mark the Web Contents as native UI.
  WebContentsViewAura* view = GetView();
  PrivilegedWebContentsDelegate delegate;
  web_contents()->SetDelegate(&delegate);

  // This condition is needed to avoid calling WebContentsViewAura::EndDrag
  // which will result NOTREACHED being called in
  // `RenderWidgetHostViewBase::TransformPointToCoordSpaceForView`.
  view->drag_in_progress_ = true;

  DropData drop_data;
  aura::Env::GetInstance()->SetLastMouseLocation(
      view->GetContentNativeView()->GetBoundsInScreen().CenterPoint());
  UpdateLeftMouseState(view->GetContentNativeView(),
                       ui::EventType::kMousePressed);
  view->StartDragging(*main_rfh(), drop_data,
                      blink::DragOperationsMask::kDragOperationNone,
                      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(),
                      blink::mojom::DragEventSourceInfo());

  ui::OSExchangeData* exchange_data = drag_drop_client.GetDragDropData();
  EXPECT_TRUE(exchange_data);
  EXPECT_TRUE(exchange_data->IsFromPrivileged());
}

TEST_F(WebContentsViewAuraTest, RejectDragFromHiddenWebContents) {
  const char kGoogleUrl[] = "https://google.com/";

  NavigateAndCommit(GURL(kGoogleUrl));

  TestDragDropClient drag_drop_client(root_window());

  // Mark the Web Contents as native UI.
  WebContentsViewAura* view = GetView();

  DropData drop_data;
  drop_data.url_infos = {ui::ClipboardUrlInfo{GURL(kGoogleUrl), u""}};

  view->GetContentNativeView()->Hide();
  UpdateLeftMouseState(view->GetContentNativeView(),
                       ui::EventType::kMousePressed);
  view->StartDragging(*main_rfh(), drop_data,
                      blink::DragOperationsMask::kDragOperationNone,
                      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(),
                      blink::mojom::DragEventSourceInfo());

  ui::OSExchangeData* exchange_data = drag_drop_client.GetDragDropData();
  EXPECT_FALSE(exchange_data);
}

// For a mouse-initiated drag, the renderer-supplied screen location must
// not flow through to DragDropClient::StartDragAndDrop. Instead the trusted
// browser-observed last mouse location (aura::Env) must be used.
TEST_F(WebContentsViewAuraTest, ClampMouseLocationToBrowserObservedPoint) {
  const char kGoogleUrl[] = "https://google.com/";

  NavigateAndCommit(GURL(kGoogleUrl));

  TestDragDropClient drag_drop_client(root_window());

  // Mark the Web Contents as native UI.
  WebContentsViewAura* view = GetView();

  const auto view_bounds_on_screen =
      view->GetContentNativeView()->GetBoundsInScreen();

  DropData drop_data;
  drop_data.url_infos = {ui::ClipboardUrlInfo{GURL(kGoogleUrl), u""}};

  // This condition is needed to avoid calling WebContentsViewAura::EndDrag
  // which will result NOTREACHED being called in
  // `RenderWidgetHostViewBase::TransformPointToCoordSpaceForView`.
  view->drag_in_progress_ = true;

  const gfx::Point trusted_location(view_bounds_on_screen.x() + 3,
                                    view_bounds_on_screen.y() + 4);
  aura::Env::GetInstance()->SetLastMouseLocation(trusted_location);

  UpdateLeftMouseState(view->GetContentNativeView(),
                       ui::EventType::kMousePressed);
  view->StartDragging(
      *main_rfh(), drop_data, blink::DragOperationsMask::kDragOperationNone,
      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(),
      blink::mojom::DragEventSourceInfo(
          {view_bounds_on_screen.x() + view_bounds_on_screen.width() + 1,
           view_bounds_on_screen.y() + 1},
          ui::mojom::DragEventSource::kMouse));

  ui::OSExchangeData* exchange_data = drag_drop_client.GetDragDropData();
  EXPECT_TRUE(exchange_data);
  EXPECT_EQ(ui::mojom::DragEventSource::kMouse, drag_drop_client.last_source());
  EXPECT_EQ(trusted_location, drag_drop_client.last_screen_location())
      << "Renderer-supplied screen location must be clamped to the "
         "browser-observed last mouse point.";
}

// For a touch-initiated drag, the renderer-supplied screen location must
// not flow through to DragDropClient::StartDragAndDrop. Instead the trusted
// browser-observed last touch location (aura::Env) must be used.
TEST_F(WebContentsViewAuraTest, ClampTouchLocationToBrowserObservedPoint) {
  NavigateAndCommit(GURL("https://example.com/"));

  TestDragDropClient drag_drop_client(root_window());

  WebContentsViewAura* view = GetView();
  view->drag_in_progress_ = true;

  aura::Window* const content = view->GetContentNativeView();
  const gfx::Rect bounds = content->GetBoundsInScreen();
  const gfx::Point trusted(bounds.x() + 3, bounds.y() + 4);
  const gfx::Point spoofed(bounds.right() - 2, bounds.bottom() - 2);
  ASSERT_NE(trusted, spoofed);
  ASSERT_TRUE(bounds.Contains(trusted));
  ASSERT_TRUE(bounds.Contains(spoofed));

  UpdateTouchState(content, ui::EventType::kTouchPressed, trusted);

  DropData drop_data;
  view->StartDragging(*main_rfh(), drop_data,
                      blink::DragOperationsMask::kDragOperationNone,
                      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(),
                      blink::mojom::DragEventSourceInfo(
                          spoofed, ui::mojom::DragEventSource::kTouch));

  EXPECT_TRUE(drag_drop_client.GetDragDropData());
  EXPECT_EQ(ui::mojom::DragEventSource::kTouch, drag_drop_client.last_source());
  EXPECT_EQ(trusted, drag_drop_client.last_screen_location())
      << "Renderer-supplied screen location must be clamped to the "
         "browser-observed last touch point.";

  UpdateTouchState(content, ui::EventType::kTouchReleased, trusted);
}

// A renderer-initiated touch drag must be backed by a touch that was pressed on
// the web contents itself. A touch on another window, e.g. on the window
// caption to move the window, must not satisfy the check, even though a touch
// is down.
TEST_F(WebContentsViewAuraTest, TouchDragRequiresTouchOnWebContents) {
  NavigateAndCommit(GURL("https://example.com/"));

  TestDragDropClient drag_drop_client(root_window());

  WebContentsViewAura* view = GetView();
  // Needed to avoid calling WebContentsViewAura::EndDrag, which results in
  // NOTREACHED being called in
  // `RenderWidgetHostViewBase::TransformPointToCoordSpaceForView`.
  view->drag_in_progress_ = true;

  aura::Window* const content = view->GetContentNativeView();
  const gfx::Point location = content->GetBoundsInScreen().CenterPoint();
  const blink::mojom::DragEventSourceInfo event_info(
      location, ui::mojom::DragEventSource::kTouch);
  DropData drop_data;

  UpdateTouchState(root_window(), ui::EventType::kTouchPressed, location);
  ASSERT_TRUE(aura::Env::GetInstance()->is_touch_down());
  view->StartDragging(
      *main_rfh(), drop_data, blink::DragOperationsMask::kDragOperationNone,
      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(), event_info);
  EXPECT_FALSE(drag_drop_client.GetDragDropData())
      << "A touch on another window must not allow a web contents drag.";
  EXPECT_FALSE(view->drag_security_info_.did_initiate());
  UpdateTouchState(root_window(), ui::EventType::kTouchReleased, location);

  // The same drag is allowed with a touch on the web contents.
  UpdateTouchState(content, ui::EventType::kTouchPressed, location);
  view->StartDragging(
      *main_rfh(), drop_data, blink::DragOperationsMask::kDragOperationNone,
      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(), event_info);
  EXPECT_TRUE(drag_drop_client.GetDragDropData());
  UpdateTouchState(content, ui::EventType::kTouchReleased, location);
}

// Blink only ever starts a mouse drag from a left-button gesture, so a
// renderer-initiated mouse drag while a different button is held must be
// refused. This matters most on Windows, where the OLE drag loop would turn
// such a gesture into an unprompted drop (see
// DragSourceWin::QueryContinueDrag).
TEST_F(WebContentsViewAuraTest, StartDraggingMouseRequiresLeftButton) {
  NavigateAndCommit(GURL("https://google.com/"));

  TestDragDropClient drag_drop_client(root_window());

  WebContentsViewAura* view = GetView();
  aura::Env* const env = aura::Env::GetInstance();
  const gfx::Point location =
      view->GetContentNativeView()->GetBoundsInScreen().CenterPoint();
  env->SetLastMouseLocation(location);

  DropData drop_data;
  drop_data.text.emplace(u"Hello World!");
  const blink::mojom::DragEventSourceInfo event_info(
      location, ui::mojom::DragEventSource::kMouse);

  // Needed to avoid calling WebContentsViewAura::EndDrag, which results in
  // NOTREACHED being called in
  // `RenderWidgetHostViewBase::TransformPointToCoordSpaceForView`.
  view->drag_in_progress_ = true;

  // The left button was pressed on the web contents, but only other buttons
  // are held now.
  UpdateLeftMouseState(view->GetContentNativeView(),
                       ui::EventType::kMousePressed);
  env->set_mouse_button_flags(ui::EF_MIDDLE_MOUSE_BUTTON |
                              ui::EF_RIGHT_MOUSE_BUTTON |
                              ui::EF_BACK_MOUSE_BUTTON);
  view->StartDragging(
      *main_rfh(), drop_data, blink::DragOperationsMask::kDragOperationNone,
      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(), event_info);

  EXPECT_FALSE(drag_drop_client.GetDragDropData())
      << "A mouse drag started without the left button held must not reach "
         "the platform drag and drop client.";

  // The same drag is allowed once the left button is held.
  env->set_mouse_button_flags(ui::EF_LEFT_MOUSE_BUTTON);
  view->StartDragging(
      *main_rfh(), drop_data, blink::DragOperationsMask::kDragOperationNone,
      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(), event_info);

  EXPECT_TRUE(drag_drop_client.GetDragDropData());
}

// A renderer-initiated mouse drag must be backed by a left button press that
// was dispatched to the web contents itself. A press on another window, e.g. on
// the window caption to move the window, or a non-client press, e.g. on a
// draggable region of a frameless app window, must not satisfy the check, even
// though the left button is held.
TEST_F(WebContentsViewAuraTest, MouseDragRequiresPressOnWebContents) {
  NavigateAndCommit(GURL("https://example.com/"));

  TestDragDropClient drag_drop_client(root_window());

  WebContentsViewAura* view = GetView();
  // Needed to avoid calling WebContentsViewAura::EndDrag, which results in
  // NOTREACHED being called in
  // `RenderWidgetHostViewBase::TransformPointToCoordSpaceForView`.
  view->drag_in_progress_ = true;

  aura::Window* const content = view->GetContentNativeView();
  const gfx::Point location = content->GetBoundsInScreen().CenterPoint();
  aura::Env* const env = aura::Env::GetInstance();
  env->SetLastMouseLocation(location);
  const blink::mojom::DragEventSourceInfo event_info(
      location, ui::mojom::DragEventSource::kMouse);
  DropData drop_data;

  UpdateLeftMouseState(root_window(), ui::EventType::kMousePressed);
  ASSERT_TRUE(env->IsLeftMouseButtonDown());
  view->StartDragging(
      *main_rfh(), drop_data, blink::DragOperationsMask::kDragOperationNone,
      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(), event_info);
  EXPECT_FALSE(drag_drop_client.GetDragDropData())
      << "A press on another window must not allow a web contents drag.";
  EXPECT_FALSE(view->drag_security_info_.did_initiate());
  UpdateLeftMouseState(root_window(), ui::EventType::kMouseReleased);

  UpdateLeftMouseState(content, ui::EventType::kMousePressed,
                       ui::EF_IS_NON_CLIENT);
  ASSERT_TRUE(env->IsLeftMouseButtonDown());
  view->StartDragging(
      *main_rfh(), drop_data, blink::DragOperationsMask::kDragOperationNone,
      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(), event_info);
  EXPECT_FALSE(drag_drop_client.GetDragDropData())
      << "A non-client press must not allow a web contents drag.";
  EXPECT_FALSE(view->drag_security_info_.did_initiate());
  UpdateLeftMouseState(content, ui::EventType::kMouseReleased);

  // A press on the web contents ends once the web contents loses capture,
  // since its release may then never be seen. The test view's window is not in
  // a root window, so the capture loss is reported to the controller directly.
  UpdateLeftMouseState(content, ui::EventType::kMousePressed);
  env->env_controller()->UpdateStateForCaptureLoss(content,
                                                   /*new_capture=*/nullptr);
  ASSERT_TRUE(env->IsLeftMouseButtonDown());
  view->StartDragging(
      *main_rfh(), drop_data, blink::DragOperationsMask::kDragOperationNone,
      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(), event_info);
  EXPECT_FALSE(drag_drop_client.GetDragDropData())
      << "A press whose capture was lost must not allow a web contents drag.";
  EXPECT_FALSE(view->drag_security_info_.did_initiate());
  UpdateLeftMouseState(content, ui::EventType::kMouseReleased);

  // The same drag is allowed with a press on the web contents.
  UpdateLeftMouseState(content, ui::EventType::kMousePressed);
  view->StartDragging(
      *main_rfh(), drop_data, blink::DragOperationsMask::kDragOperationNone,
      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(), event_info);
  EXPECT_TRUE(drag_drop_client.GetDragDropData());
  UpdateLeftMouseState(content, ui::EventType::kMouseReleased);
}

// A drag that is refused before it starts must not leave `drag_security_info_`
// initiated, or every later drag from this WebContents would be dropped by the
// reentrancy check. Covers both refusal paths in StartDragging: a mismatched
// input state, and a hidden source view.
TEST_F(WebContentsViewAuraTest, RefusedDragDoesNotBlockSubsequentDrags) {
  NavigateAndCommit(GURL("https://google.com/"));

  TestDragDropClient drag_drop_client(root_window());

  WebContentsViewAura* view = GetView();
  aura::Env* const env = aura::Env::GetInstance();
  const gfx::Point location =
      view->GetContentNativeView()->GetBoundsInScreen().CenterPoint();
  env->SetLastMouseLocation(location);

  DropData drop_data;
  drop_data.text.emplace(u"Hello World!");
  const blink::mojom::DragEventSourceInfo event_info(
      location, ui::mojom::DragEventSource::kMouse);

  // Needed to avoid calling WebContentsViewAura::EndDrag, which results in
  // NOTREACHED being called in
  // `RenderWidgetHostViewBase::TransformPointToCoordSpaceForView`.
  view->drag_in_progress_ = true;

  // No button is held, e.g. because the user released it before the renderer's
  // StartDragging message arrived, so the drag is refused.
  env->set_mouse_button_flags(ui::EF_NONE);
  view->StartDragging(
      *main_rfh(), drop_data, blink::DragOperationsMask::kDragOperationNone,
      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(), event_info);

  ASSERT_FALSE(drag_drop_client.GetDragDropData());
  EXPECT_FALSE(view->drag_security_info_.did_initiate());

  // A hidden source view is refused by the second check, which must not latch
  // the state either.
  UpdateLeftMouseState(view->GetContentNativeView(),
                       ui::EventType::kMousePressed);
  view->GetContentNativeView()->Hide();
  view->StartDragging(
      *main_rfh(), drop_data, blink::DragOperationsMask::kDragOperationNone,
      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(), event_info);

  ASSERT_FALSE(drag_drop_client.GetDragDropData());
  EXPECT_FALSE(view->drag_security_info_.did_initiate());

  // A subsequent genuine drag gesture, which starts with a new press, must
  // still be able to start.
  view->GetContentNativeView()->Show();
  UpdateLeftMouseState(view->GetContentNativeView(),
                       ui::EventType::kMouseReleased);
  UpdateLeftMouseState(view->GetContentNativeView(),
                       ui::EventType::kMousePressed);
  view->StartDragging(
      *main_rfh(), drop_data, blink::DragOperationsMask::kDragOperationNone,
      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(), event_info);

  EXPECT_TRUE(drag_drop_client.GetDragDropData());
}

// Test that a drag from an event located outside the source view doesn't start.
TEST_F(WebContentsViewAuraTest, EmptyTextInDropDataIsNonNullInOSExchangeData) {
  const char kGoogleUrl[] = "https://google.com/";

  // Declare an empty but NON-NULL string
  std::u16string empty_string;
  NavigateAndCommit(GURL(kGoogleUrl));

  TestDragDropClient drag_drop_client(root_window());

  // Mark the Web Contents as native UI.
  WebContentsViewAura* view = GetView();
  // This condition is needed to avoid calling WebContentsViewAura::EndDrag
  // which will result NOTREACHED being called in
  // `RenderWidgetHostViewBase::TransformPointToCoordSpaceForView`.
  view->drag_in_progress_ = true;

  DropData drop_data;
  drop_data.text = empty_string;

  aura::Env::GetInstance()->SetLastMouseLocation(
      view->GetContentNativeView()->GetBoundsInScreen().CenterPoint());
  UpdateLeftMouseState(view->GetContentNativeView(),
                       ui::EventType::kMousePressed);
  view->StartDragging(*main_rfh(), drop_data,
                      blink::DragOperationsMask::kDragOperationNone,
                      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(),
                      blink::mojom::DragEventSourceInfo());

  ui::OSExchangeData* exchange_data = drag_drop_client.GetDragDropData();
  EXPECT_TRUE(exchange_data);
  EXPECT_EQ(exchange_data->GetString(), empty_string);
}

TEST_F(WebContentsViewAuraTest,
       EmptyTextWithUrlInDropDataIsEmptyInOSExchangeDataGetString) {
  const char kGoogleUrl[] = "https://google.com/";

  // Declare an empty but NON-NULL string
  std::u16string empty_string;
  NavigateAndCommit(GURL(kGoogleUrl));

  TestDragDropClient drag_drop_client(root_window());

  // Mark the Web Contents as native UI.
  WebContentsViewAura* view = GetView();

  // This condition is needed to avoid calling WebContentsViewAura::EndDrag
  // which will result NOTREACHED being called in
  // `RenderWidgetHostViewBase::TransformPointToCoordSpaceForView`.
  view->drag_in_progress_ = true;

  DropData drop_data;
  drop_data.text = empty_string;
  drop_data.url_infos = {ui::ClipboardUrlInfo{GURL(kGoogleUrl), u""}};

  aura::Env::GetInstance()->SetLastMouseLocation(
      view->GetContentNativeView()->GetBoundsInScreen().CenterPoint());
  UpdateLeftMouseState(view->GetContentNativeView(),
                       ui::EventType::kMousePressed);
  view->StartDragging(*main_rfh(), drop_data,
                      blink::DragOperationsMask::kDragOperationNone,
                      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(),
                      blink::mojom::DragEventSourceInfo());

  ui::OSExchangeData* exchange_data = drag_drop_client.GetDragDropData();
  EXPECT_TRUE(exchange_data);
  EXPECT_EQ(exchange_data->GetString(), empty_string);
}

TEST_F(WebContentsViewAuraTest,
       UrlInDropDataReturnsUrlInOSExchangeDataGetString) {
  const char kGoogleUrl[] = "https://google.com/";

  std::u16string url_string = u"https://google.com/";

  NavigateAndCommit(GURL(kGoogleUrl));

  TestDragDropClient drag_drop_client(root_window());

  // Mark the Web Contents as native UI.
  WebContentsViewAura* view = GetView();

  // This condition is needed to avoid calling WebContentsViewAura::EndDrag
  // which will result NOTREACHED being called in
  // `RenderWidgetHostViewBase::TransformPointToCoordSpaceForView`.
  view->drag_in_progress_ = true;

  DropData drop_data;
  drop_data.url_infos = {ui::ClipboardUrlInfo{GURL(kGoogleUrl), u""}};

  aura::Env::GetInstance()->SetLastMouseLocation(
      view->GetContentNativeView()->GetBoundsInScreen().CenterPoint());
  UpdateLeftMouseState(view->GetContentNativeView(),
                       ui::EventType::kMousePressed);
  view->StartDragging(*main_rfh(), drop_data,
                      blink::DragOperationsMask::kDragOperationNone,
                      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(),
                      blink::mojom::DragEventSourceInfo());

  ui::OSExchangeData* exchange_data = drag_drop_client.GetDragDropData();
  EXPECT_TRUE(exchange_data);
  EXPECT_EQ(exchange_data->GetString(), url_string);
}

TEST_F(WebContentsViewAuraTest, EndDragIsCalledAfterAsyncDrop) {
  const char kGoogleUrl[] = "https://google.com/";

  // Declare an empty but NON-NULL string
  std::u16string empty_string;
  NavigateAndCommit(GURL(kGoogleUrl));
  DropData drop_data;
  drop_data.text = empty_string;
  drop_data.url_infos = {ui::ClipboardUrlInfo{GURL(kGoogleUrl), u""}};

  TestDragDropClient drag_drop_client(root_window());

  // Mark the Web Contents as native UI.
  WebContentsViewAura* view = GetView();

  // Make sure EndDrag() is called async.
  view->drag_in_progress_ = true;

  auto data = std::make_unique<ui::OSExchangeData>();
  const std::u16string string_data = u"Some string data";
  data->SetString(string_data);
  ui::DropTargetEvent event(*data.get(), kClientPt, kScreenPt,
                            ui::DragDropTypes::DRAG_COPY);

  aura::Env::GetInstance()->SetLastMouseLocation(
      view->GetContentNativeView()->GetBoundsInScreen().CenterPoint());
  UpdateLeftMouseState(view->GetContentNativeView(),
                       ui::EventType::kMousePressed);
  view->StartDragging(*main_rfh(), drop_data,
                      blink::DragOperationsMask::kDragOperationNone,
                      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(),
                      blink::mojom::DragEventSourceInfo());

  // Simulate drop.
  auto callback = base::BindOnce(&WebContentsViewAuraTest::OnDropComplete,
                                 base::Unretained(this));
  view->RegisterDropCallbackForTesting(std::move(callback));

  // Simulate `EndDrag`.
  base::RunLoop end_drag_run_loop;
  view->end_drag_runner_.ReplaceClosure(end_drag_run_loop.QuitClosure());
  view->end_drag_runner_session_id_ = view->drag_session_id_;

  base::RunLoop end_drop_run_loop;
  async_drop_closure_ = end_drop_run_loop.QuitClosure();
  auto drop_cb = view->GetDropCallback(event);
  ASSERT_TRUE(drop_cb);
  ui::mojom::DragOperation output_drag_op = ui::mojom::DragOperation::kNone;

  // Post `drop_cb` to simulate an async drop processing. This happens
  // when `PerformDropOrExitDrag` or `PerformDropCallback` is async.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(drop_cb), std::move(data),
                                std::ref(output_drag_op),
                                /*drag_image_layer_owner=*/nullptr));

  end_drop_run_loop.Run();
  CheckDropData(view);

  end_drag_run_loop.Run();
}

class MockWebContentsViewAura : public WebContentsViewAura {
 public:
  using WebContentsViewAura::WebContentsViewAura;

  bool allowed_ = false;
  void set_allowed(bool allowed) { allowed_ = allowed; }

  bool IsDragAllowedByDataControlPolicy(
      const content::ClipboardEndpoint& source,
      const content::DropData& drop_data) override {
    return allowed_;
  }
  // Override to avoid calling
  // `RenderWidgetHostViewBase::TransformPointToCoordSpaceForView` which will
  // result NOTREACHED being called.
  void EndDrag(base::WeakPtr<RenderWidgetHostImpl> source_rwh_weak_ptr,
               ui::mojom::DragOperation op,
               bool drag_started) override {}
};

TEST_F(WebContentsViewAuraTest, StartDragBlockedByPolicy) {
  const char kGoogleUrl[] = "https://google.com/";
  NavigateAndCommit(GURL(kGoogleUrl));

  TestDragDropClient drag_drop_client(root_window());

  MockWebContentsViewAura mock_view(
      static_cast<WebContentsImpl*>(web_contents()), nullptr);

  WebContentsView* view_interface = &mock_view;
  view_interface->CreateView(nullptr);
  view_interface->GetNativeView()->SetBounds(kBounds);
  root_window()->AddChild(view_interface->GetNativeView());
  mock_view.set_allowed(false);

  DropData drop_data;
  drop_data.text = u"Blocked Data";

  static_cast<RenderViewHostDelegateView*>(&mock_view)
      ->StartDragging(*main_rfh(), drop_data,
                      blink::DragOperationsMask::kDragOperationCopy,
                      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(),
                      blink::mojom::DragEventSourceInfo());

  EXPECT_FALSE(drag_drop_client.GetDragDropData());
}

TEST_F(WebContentsViewAuraTest, StartDragAllowedByPolicy) {
  const char kGoogleUrl[] = "https://google.com/";
  NavigateAndCommit(GURL(kGoogleUrl));

  TestDragDropClient drag_drop_client(root_window());

  MockWebContentsViewAura mock_view(
      static_cast<WebContentsImpl*>(web_contents()), nullptr);

  WebContentsView* view_interface = &mock_view;
  view_interface->CreateView(nullptr);
  view_interface->GetNativeView()->SetBounds(kBounds);
  root_window()->AddChild(view_interface->GetNativeView());
  mock_view.set_allowed(true);

  DropData drop_data;
  drop_data.text = u"Allowed Data";

  aura::Env::GetInstance()->SetLastMouseLocation(
      view_interface->GetNativeView()->GetBoundsInScreen().CenterPoint());
  UpdateLeftMouseState(
      web_contents()->GetRenderWidgetHostView()->GetNativeView(),
      ui::EventType::kMousePressed);
  static_cast<RenderViewHostDelegateView*>(&mock_view)
      ->StartDragging(*main_rfh(), drop_data,
                      blink::DragOperationsMask::kDragOperationCopy,
                      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(),
                      blink::mojom::DragEventSourceInfo());

  EXPECT_TRUE(drag_drop_client.GetDragDropData());
}

class TestDragEndedWebContentsDelegate : public WebContentsDelegate {
 public:
  void HandleDragEnded() override {
    ++handle_drag_ended_count_;
    if (on_drag_ended_) {
      std::move(on_drag_ended_).Run();
    }
  }
  void SetOnDragEnded(base::OnceClosure callback) {
    on_drag_ended_ = std::move(callback);
  }
  bool handle_drag_ended_called() const {
    return handle_drag_ended_count_ != 0;
  }
  int DragEndedCount() const { return handle_drag_ended_count_; }

 private:
  int handle_drag_ended_count_ = 0;
  base::OnceClosure on_drag_ended_;
};

class TestAsyncDropWebContentsViewDelegate : public WebContentsViewDelegate {
 public:
  void OnPerformingDrop(const DropData& drop_data,
                        DropCompletionCallback callback) override {
    drop_completion_ = std::move(callback);
  }

  DropCompletionCallback drop_completion_;
};

class TestDragDestDelegate : public WebDragDestDelegate {
 public:
  void DragInitialize(WebContents*) override {}
  void OnDragOver() override {}
  void OnDragEnter() override {}
  void OnDrop() override {
    ++drop_count_;
    drag_text_.clear();
  }
  void OnDragLeave() override { drag_text_.clear(); }
  void OnReceiveDragData(const ui::OSExchangeData& data) override {
    drag_text_ = data.GetString().value_or(std::u16string());
  }

  int drop_count() const { return drop_count_; }
  const std::u16string& drag_text() const { return drag_text_; }

 private:
  int drop_count_ = 0;
  std::u16string drag_text_;
};

class TestDragEndedFrameWidget : public FakeFrameWidget {
 public:
  explicit TestDragEndedFrameWidget(
      mojo::PendingAssociatedReceiver<blink::mojom::FrameWidget> receiver)
      : FakeFrameWidget(std::move(receiver)) {}

  void DragTargetDragEnter(blink::mojom::DragDataPtr drag_data,
                           const gfx::PointF& point_in_viewport,
                           const gfx::PointF& screen_point,
                           blink::DragOperationsMask operations_allowed,
                           uint32_t key_modifiers,
                           DragTargetDragEnterCallback callback) override {
    std::move(callback).Run(DragOperation::kNone, false);
  }

  void DragTargetDragOver(const gfx::PointF& point_in_viewport,
                          const gfx::PointF& screen_point,
                          blink::DragOperationsMask operations_allowed,
                          uint32_t key_modifiers,
                          DragTargetDragOverCallback callback) override {
    drag_target_drag_over_called_ = true;
    if (delay_next_drag_target_drag_over_) {
      delay_next_drag_target_drag_over_ = false;
      pending_drag_target_drag_over_callback_ = std::move(callback);
      return;
    }
    std::move(callback).Run(DragOperation::kNone, false);
  }

  void DragTargetDrop(blink::mojom::DragDataPtr drag_data,
                      const gfx::PointF& point_in_viewport,
                      const gfx::PointF& screen_point,
                      uint32_t key_modifiers,
                      base::OnceClosure callback) override {
    ++drag_target_drop_count_;
    std::move(callback).Run();
  }

  void DragSourceEndedAt(const std::optional<gfx::PointF>& client_point,
                         const std::optional<gfx::PointF>& screen_point,
                         ui::mojom::DragOperation operation,
                         base::OnceClosure callback) override {
    drag_source_ended_at_called_ = true;
    last_drag_source_ended_client_point_ = client_point;
    last_drag_source_ended_screen_point_ = screen_point;
    operation_ = operation;
    std::move(callback).Run();
  }

  void DragSourceSystemDragEnded() override {
    system_drag_ended_called_ = true;
    if (quit_closure_) {
      std::move(quit_closure_).Run();
    }
  }

  void set_quit_closure(base::OnceClosure quit_closure) {
    quit_closure_ = std::move(quit_closure);
  }
  bool drag_source_ended_at_called() const {
    return drag_source_ended_at_called_;
  }
  const std::optional<gfx::PointF>& last_drag_source_ended_client_point()
      const {
    return last_drag_source_ended_client_point_;
  }
  const std::optional<gfx::PointF>& last_drag_source_ended_screen_point()
      const {
    return last_drag_source_ended_screen_point_;
  }
  bool system_drag_ended_called() const { return system_drag_ended_called_; }
  bool drag_target_drag_over_called() const {
    return drag_target_drag_over_called_;
  }
  void DelayNextDragTargetDragOver() {
    delay_next_drag_target_drag_over_ = true;
  }
  bool has_pending_drag_target_drag_over_callback() const {
    return !pending_drag_target_drag_over_callback_.is_null();
  }
  void RespondToPendingDragTargetDragOver(DragOperation operation,
                                          bool document_is_handling_drag) {
    std::move(pending_drag_target_drag_over_callback_)
        .Run(operation, document_is_handling_drag);
  }
  int drag_target_drop_count() const { return drag_target_drop_count_; }
  ui::mojom::DragOperation operation() const { return operation_; }

 private:
  bool drag_source_ended_at_called_ = false;
  std::optional<gfx::PointF> last_drag_source_ended_client_point_;
  std::optional<gfx::PointF> last_drag_source_ended_screen_point_;
  bool system_drag_ended_called_ = false;
  bool drag_target_drag_over_called_ = false;
  bool delay_next_drag_target_drag_over_ = false;
  DragTargetDragOverCallback pending_drag_target_drag_over_callback_;
  int drag_target_drop_count_ = 0;
  ui::mojom::DragOperation operation_ = ui::mojom::DragOperation::kCopy;
  base::OnceClosure quit_closure_;
};

namespace {
class AsyncDropDelegate : public WebContentsViewDelegate {
 public:
  void OnPerformingDrop(const DropData&,
                        DropCompletionCallback callback) override {
    completion_.SetValue(std::move(callback));
  }

  base::test::TestFuture<DropCompletionCallback>& completion() LIFETIME_BOUND {
    return completion_;
  }

 private:
  base::test::TestFuture<DropCompletionCallback> completion_;
};

class ReentrantDragDestDelegate : public TestDragDestDelegate {
 public:
  void OnReceiveDragData(const ui::OSExchangeData& data) override {
    TestDragDestDelegate::OnReceiveDragData(data);
    if (on_receive_drag_data_) {
      std::move(on_receive_drag_data_).Run();
    }
  }

  void SetOnReceiveDragData(base::OnceClosure callback) {
    on_receive_drag_data_ = std::move(callback);
  }

 private:
  base::OnceClosure on_receive_drag_data_;
};
}  // namespace

enum class DragExitTarget { kSame, kNew, kReentrant, kReentrantOnReceive };

struct DragExitParams {
  bool ignore_input_events;
  DragExitTarget target;
  bool session_ids_enabled;
};

std::vector<DragExitParams> DragExitCases() {
  constexpr std::array kOptions = {false, true};
  constexpr std::array kTargets = {DragExitTarget::kSame, DragExitTarget::kNew};
  // Re-entry happens before input suppression. Exercise it with stale-reply
  // filtering disabled so it cannot hide a clobbered target.
  std::vector<DragExitParams> cases = {
      {.ignore_input_events = false,
       .target = DragExitTarget::kReentrant,
       .session_ids_enabled = false},
      {.ignore_input_events = false,
       .target = DragExitTarget::kReentrantOnReceive,
       .session_ids_enabled = false}};
  cases.reserve(cases.size() +
                kOptions.size() * kTargets.size() * kOptions.size());
  for (bool ignore_input_events : kOptions) {
    for (auto target : kTargets) {
      for (bool session_ids_enabled : kOptions) {
        cases.push_back({.ignore_input_events = ignore_input_events,
                         .target = target,
                         .session_ids_enabled = session_ids_enabled});
      }
    }
  }
  return cases;
}

class WebContentsViewAuraDragExitTest
    : public WebContentsViewAuraTest,
      public testing::WithParamInterface<DragExitParams> {
 public:
  static std::string ParamName(
      const testing::TestParamInfo<DragExitParams>& info) {
    const auto [ignore_input_events, target, session_ids_enabled] = info.param;
    std::string_view target_name;
    switch (target) {
      case DragExitTarget::kSame:
        target_name = "SameTarget";
        break;
      case DragExitTarget::kNew:
        target_name = "NewTarget";
        break;
      case DragExitTarget::kReentrant:
        target_name = "ReentrantTarget";
        break;
      case DragExitTarget::kReentrantOnReceive:
        target_name = "ReentrantOnReceive";
        break;
    }
    return base::StrCat(
        {ignore_input_events ? "IgnoreInput" : "HandleInput", target_name,
         session_ids_enabled ? "SessionIdsEnabled" : "SessionIdsDisabled"});
  }

 protected:
  void SetUp() override {
    feature_list_.InitWithFeatureState(features::kAuraDragDropSessionId,
                                       GetParam().session_ids_enabled);
    WebContentsViewAuraTest::SetUp();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_P(WebContentsViewAuraDragExitTest, HandlesDeferredSourceDrag) {
  const bool ignore_input_events = GetParam().ignore_input_events;
  const auto target = GetParam().target;
  NavigateAndCommit(GURL("https://example.com/"));
  TestDragEndedWebContentsDelegate delegate;
  web_contents()->SetDelegate(&delegate);
  base::ScopedClosureRunner reset_delegate(base::BindLambdaForTesting(
      [&] { web_contents()->SetDelegate(nullptr); }));
  TestDragEndedFrameWidget frame_widget(
      BindFakeFrameWidgetInterfaces(main_rfh()));
  auto* view = GetView();
  auto* source_rwh = InitiateSourceDrag();
  EnterDrag();
  frame_widget.FlushForTesting();
  EXPECT_TRUE(view->drag_in_progress_);

  // The target is still active when the native loop ends, so source cleanup
  // must wait.
  view->EndDragAfterNativeLoop(source_rwh->GetWeakPtr(), DragOperation::kNone);
  EXPECT_TRUE(view->end_drag_runner_);
  EXPECT_EQ(0, delegate.DragEndedCount());

  const uint64_t source_session_id = view->drag_session_id_;
  auto enter_nested_drag = base::BindLambdaForTesting([&] {
    ui::OSExchangeData nested_drag_data;
    nested_drag_data.SetString(u"Reentrant drag");
    ui::DropTargetEvent event(nested_drag_data, kClientPt, kScreenPt,
                              ui::DragDropTypes::DRAG_COPY);
    view->OnDragEntered(event);
  });
  ReentrantDragDestDelegate dest_delegate;
  base::ScopedClosureRunner reset_dest_delegate(base::BindLambdaForTesting(
      [&] { view->SetDragDestDelegateForTesting(nullptr); }));
  if (target == DragExitTarget::kReentrant) {
    delegate.SetOnDragEnded(std::move(enter_nested_drag));
  } else if (target == DragExitTarget::kReentrantOnReceive) {
    dest_delegate.SetOnReceiveDragData(std::move(enter_nested_drag));
    view->SetDragDestDelegateForTesting(&dest_delegate);
  }
  if (target != DragExitTarget::kSame) {
    // Replace the target session before the original source drag is finished.
    EnterDrag();
    frame_widget.FlushForTesting();
    EXPECT_NE(source_session_id, view->drag_session_id_);
    ASSERT_TRUE(view->current_drag_data_);
    if (target == DragExitTarget::kReentrant ||
        target == DragExitTarget::kReentrantOnReceive) {
      EXPECT_EQ(u"Reentrant drag", view->current_drag_data_->text);
    }
    EXPECT_FALSE(view->end_drag_runner_);
    EXPECT_EQ(1, delegate.DragEndedCount());
  }

  std::optional<WebContents::ScopedIgnoreInputEvents> ignore_input;
  if (ignore_input_events) {
    ignore_input.emplace(web_contents()->IgnoreInputEvents(std::nullopt));
  }
  view->OnDragExited();
  frame_widget.FlushForTesting();

  EXPECT_FALSE(view->drag_in_progress_);
  ExpectCompletedSourceDrag();
  EXPECT_EQ(1, delegate.DragEndedCount());
  EXPECT_TRUE(frame_widget.drag_source_ended_at_called());
  EXPECT_TRUE(frame_widget.system_drag_ended_called());
}

INSTANTIATE_TEST_SUITE_P(All,
                         WebContentsViewAuraDragExitTest,
                         testing::ValuesIn(DragExitCases()),
                         WebContentsViewAuraDragExitTest::ParamName);

enum class PendingDropOutcome {
  kAccepted,
  kRejected,
  kCancelled,
};

struct PendingDropParams {
  bool ignore_input_events;
  bool session_ids_enabled;
  bool exit_before_loop_end;
  PendingDropOutcome outcome;
};

constexpr std::array<PendingDropParams, 3> kPendingDropCases = {
    {{.ignore_input_events = true,
      .session_ids_enabled = true,
      .exit_before_loop_end = true,
      .outcome = PendingDropOutcome::kAccepted},
     {.ignore_input_events = false,
      .session_ids_enabled = false,
      .exit_before_loop_end = false,
      .outcome = PendingDropOutcome::kRejected},
     {.ignore_input_events = true,
      .session_ids_enabled = true,
      .exit_before_loop_end = false,
      .outcome = PendingDropOutcome::kCancelled}}};

class WebContentsViewAuraPendingDropCleanupTest
    : public WebContentsViewAuraTest,
      public testing::WithParamInterface<PendingDropParams> {
 public:
  static std::string ParamName(
      const testing::TestParamInfo<PendingDropParams>& info) {
    const auto [ignore_input_events, session_ids_enabled, exit_before_loop_end,
                outcome] = info.param;
    std::string_view outcome_name;
    switch (outcome) {
      case PendingDropOutcome::kAccepted:
        outcome_name = "Accepted";
        break;
      case PendingDropOutcome::kRejected:
        outcome_name = "Rejected";
        break;
      case PendingDropOutcome::kCancelled:
        outcome_name = "Cancelled";
        break;
    }
    return base::StrCat(
        {ignore_input_events ? "IgnoreInput" : "HandleInput",
         session_ids_enabled ? "SessionIdsEnabled" : "SessionIdsDisabled",
         exit_before_loop_end ? "ExitBeforeLoopEnd" : "LoopEndBeforeExit",
         outcome_name});
  }

 protected:
  void SetUp() override {
    feature_list_.InitWithFeatureState(features::kAuraDragDropSessionId,
                                       GetParam().session_ids_enabled);
    WebContentsViewAuraTest::SetUp();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_P(WebContentsViewAuraPendingDropCleanupTest,
       PendingDropRetainsDeferredSourceDragOnExit) {
  const auto [ignore_input_events, session_ids_enabled, exit_before_loop_end,
              outcome] = GetParam();
  NavigateAndCommit(GURL("https://example.com/"));
  TestDragEndedWebContentsDelegate delegate;
  web_contents()->SetDelegate(&delegate);
  base::ScopedClosureRunner reset_delegate(base::BindLambdaForTesting(
      [&] { web_contents()->SetDelegate(nullptr); }));
  TestDragEndedFrameWidget frame_widget(
      BindFakeFrameWidgetInterfaces(main_rfh()));
  auto* view = GetView();
  auto async_drop_delegate = std::make_unique<AsyncDropDelegate>();
  auto* drop_delegate = async_drop_delegate.get();
  view->SetDelegateForTesting(std::move(async_drop_delegate));
  auto* source_rwh = InitiateSourceDrag();
  EnterDrag();
  frame_widget.FlushForTesting();
  ASSERT_TRUE(view->drag_in_progress_);
  ASSERT_TRUE(view->current_drag_data_);

  const uint64_t session_id = view->drag_session_id_;
  std::optional<DropData> accepted_data = *view->current_drag_data_;
  auto drop_cb = view->GetDropCallback(DragEvent());
  ASSERT_TRUE(drop_cb);

  if (outcome != PendingDropOutcome::kCancelled) {
    DragOperation output_op = DragOperation::kNone;
    std::move(drop_cb).Run(
        std::make_unique<ui::OSExchangeData>(drag_data_->provider().Clone()),
        output_op, /*drag_image_layer_owner=*/nullptr);
    ASSERT_TRUE(drop_delegate->completion().Wait());
  }

  auto exit_target = [&] {
    std::optional<WebContents::ScopedIgnoreInputEvents> ignore_input;
    if (ignore_input_events) {
      ignore_input.emplace(web_contents()->IgnoreInputEvents(std::nullopt));
    }
    view->OnDragExited();
    frame_widget.FlushForTesting();
    EXPECT_FALSE(view->drag_in_progress_);
  };

  if (exit_before_loop_end) {
    // Target exit clears `drag_in_progress_` and advances `drag_session_id_`
    // before the native drag loop returns; `EndDragAfterNativeLoop()` must
    // still defer source completion to the pending drop session.
    exit_target();
    view->EndDragAfterNativeLoop(source_rwh->GetWeakPtr(),
                                 DragOperation::kCopy);
  } else {
    // Native drag loop returns first; subsequent target exit must clear
    // `drag_in_progress_` without eagerly firing `end_drag_runner_`.
    view->EndDragAfterNativeLoop(source_rwh->GetWeakPtr(),
                                 DragOperation::kCopy);
    ExpectDeferredSourceDrag(session_id);
    EXPECT_EQ(0, delegate.DragEndedCount());
    exit_target();
  }

  ExpectDeferredSourceDrag(session_id);
  EXPECT_EQ(0, delegate.DragEndedCount());
  EXPECT_FALSE(frame_widget.drag_source_ended_at_called());
  EXPECT_FALSE(frame_widget.system_drag_ended_called());
  EXPECT_EQ(0, frame_widget.drag_target_drop_count());

  // Finishing or cancelling the pending drop runs source completion once,
  // after any allowed target drop delivery.
  switch (outcome) {
    case PendingDropOutcome::kAccepted:
      drop_delegate->completion().Take().Run(std::move(accepted_data));
      frame_widget.FlushForTesting();
      EXPECT_EQ(1, frame_widget.drag_target_drop_count());
      EXPECT_TRUE(view->dropped_in_this_web_contents_);
      break;
    case PendingDropOutcome::kRejected:
      drop_delegate->completion().Take().Run(std::nullopt);
      frame_widget.FlushForTesting();
      EXPECT_EQ(0, frame_widget.drag_target_drop_count());
      EXPECT_FALSE(view->dropped_in_this_web_contents_);
      break;
    case PendingDropOutcome::kCancelled:
      drop_cb.Reset();
      frame_widget.FlushForTesting();
      EXPECT_EQ(0, frame_widget.drag_target_drop_count());
      EXPECT_FALSE(view->dropped_in_this_web_contents_);
      break;
  }

  ExpectCompletedSourceDrag();
  EXPECT_TRUE(view->pending_drop_session_ids_.empty());
  EXPECT_EQ(1, delegate.DragEndedCount());
  EXPECT_TRUE(frame_widget.drag_source_ended_at_called());
  EXPECT_TRUE(frame_widget.system_drag_ended_called());
}

INSTANTIATE_TEST_SUITE_P(All,
                         WebContentsViewAuraPendingDropCleanupTest,
                         testing::ValuesIn(kPendingDropCases),
                         WebContentsViewAuraPendingDropCleanupTest::ParamName);

// Tests that if the user releases the mouse before WebContentsViewAura::
// StartDragging is called, the drag is aborted and WebContents is notified via
// SystemDragEnded and DragSourceEndedAt without leaking cursor coordinates.
TEST_F(WebContentsViewAuraTest, StartDraggingMouseReleasedEndsDrag) {
  const char kGoogleUrl[] = "https://google.com/";
  NavigateAndCommit(GURL(kGoogleUrl));

  TestDragDropClient drag_drop_client(root_window());

  TestDragEndedWebContentsDelegate delegate;
  web_contents()->SetDelegate(&delegate);

  TestDragEndedFrameWidget frame_widget(
      BindFakeFrameWidgetInterfaces(main_rfh()));
  base::RunLoop run_loop;
  frame_widget.set_quit_closure(run_loop.QuitClosure());

  WebContentsViewAura* view = GetView();

  DropData drop_data;
  drop_data.url_infos = {ui::ClipboardUrlInfo{GURL(kGoogleUrl), u""}};

  // Simulate the user releasing the mouse button before StartDragging is
  // called on the browser side.
  aura::Env::GetInstance()->set_mouse_button_flags(0);
  aura::Env::GetInstance()->SetLastMouseLocation(
      view->GetContentNativeView()->GetBoundsInScreen().CenterPoint());

  view->StartDragging(*main_rfh(), drop_data,
                      blink::DragOperationsMask::kDragOperationCopy,
                      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(),
                      blink::mojom::DragEventSourceInfo(
                          gfx::Point(), ui::mojom::DragEventSource::kMouse));

  EXPECT_FALSE(drag_drop_client.GetDragDropData());
  EXPECT_FALSE(view->drag_security_info_.did_initiate());
  EXPECT_TRUE(delegate.handle_drag_ended_called());

  run_loop.Run();
  EXPECT_TRUE(frame_widget.drag_source_ended_at_called());
  EXPECT_EQ(std::nullopt, frame_widget.last_drag_source_ended_client_point());
  EXPECT_EQ(std::nullopt, frame_widget.last_drag_source_ended_screen_point());
  EXPECT_EQ(ui::mojom::DragOperation::kNone, frame_widget.operation());
  EXPECT_TRUE(frame_widget.system_drag_ended_called());

  web_contents()->SetDelegate(nullptr);
}

// Tests that if StartDragging is called for a touch drag without an active
// touch press on the web contents, the drag is aborted and DragSourceEndedAt
// is sent without cursor coordinates.
TEST_F(WebContentsViewAuraTest,
       StartDraggingTouchNotPressedEndsDragWithoutCoordinates) {
  const char kGoogleUrl[] = "https://google.com/";
  NavigateAndCommit(GURL(kGoogleUrl));

  TestDragDropClient drag_drop_client(root_window());

  TestDragEndedWebContentsDelegate delegate;
  web_contents()->SetDelegate(&delegate);

  TestDragEndedFrameWidget frame_widget(
      BindFakeFrameWidgetInterfaces(main_rfh()));
  base::RunLoop run_loop;
  frame_widget.set_quit_closure(run_loop.QuitClosure());

  WebContentsViewAura* view = GetView();

  DropData drop_data;
  drop_data.url_infos = {ui::ClipboardUrlInfo{GURL(kGoogleUrl), u""}};

  view->StartDragging(*main_rfh(), drop_data,
                      blink::DragOperationsMask::kDragOperationCopy,
                      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(),
                      blink::mojom::DragEventSourceInfo(
                          gfx::Point(), ui::mojom::DragEventSource::kTouch));

  EXPECT_FALSE(drag_drop_client.GetDragDropData());
  EXPECT_FALSE(view->drag_security_info_.did_initiate());
  EXPECT_TRUE(delegate.handle_drag_ended_called());

  run_loop.Run();
  EXPECT_TRUE(frame_widget.drag_source_ended_at_called());
  EXPECT_EQ(std::nullopt, frame_widget.last_drag_source_ended_client_point());
  EXPECT_EQ(std::nullopt, frame_widget.last_drag_source_ended_screen_point());
  EXPECT_EQ(ui::mojom::DragOperation::kNone, frame_widget.operation());
  EXPECT_TRUE(frame_widget.system_drag_ended_called());

  web_contents()->SetDelegate(nullptr);
}

// Tests that if StartDragging is called while the view is hidden, the drag is
// aborted and DragSourceEndedAt is sent without cursor coordinates.
TEST_F(WebContentsViewAuraTest,
       StartDraggingHiddenViewEndsDragWithoutCoordinates) {
  const char kGoogleUrl[] = "https://google.com/";
  NavigateAndCommit(GURL(kGoogleUrl));

  TestDragDropClient drag_drop_client(root_window());

  TestDragEndedWebContentsDelegate delegate;
  web_contents()->SetDelegate(&delegate);

  TestDragEndedFrameWidget frame_widget(
      BindFakeFrameWidgetInterfaces(main_rfh()));
  base::RunLoop run_loop;
  frame_widget.set_quit_closure(run_loop.QuitClosure());

  WebContentsViewAura* view = GetView();
  aura::Env::GetInstance()->SetLastMouseLocation(
      view->GetContentNativeView()->GetBoundsInScreen().CenterPoint());
  UpdateLeftMouseState(view->GetContentNativeView(),
                       ui::EventType::kMousePressed);
  view->GetContentNativeView()->Hide();

  DropData drop_data;
  drop_data.url_infos = {ui::ClipboardUrlInfo{GURL(kGoogleUrl), u""}};

  view->StartDragging(*main_rfh(), drop_data,
                      blink::DragOperationsMask::kDragOperationCopy,
                      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(),
                      blink::mojom::DragEventSourceInfo(
                          gfx::Point(), ui::mojom::DragEventSource::kMouse));

  EXPECT_FALSE(drag_drop_client.GetDragDropData());
  EXPECT_FALSE(view->drag_security_info_.did_initiate());
  EXPECT_TRUE(delegate.handle_drag_ended_called());

  run_loop.Run();
  EXPECT_TRUE(frame_widget.drag_source_ended_at_called());
  EXPECT_EQ(std::nullopt, frame_widget.last_drag_source_ended_client_point());
  EXPECT_EQ(std::nullopt, frame_widget.last_drag_source_ended_screen_point());
  EXPECT_EQ(ui::mojom::DragOperation::kNone, frame_widget.operation());
  EXPECT_TRUE(frame_widget.system_drag_ended_called());

  web_contents()->SetDelegate(nullptr);
}

// Tests that if StartDragging is called when the trusted pointer location is
// outside the view bounds, the drag is aborted and DragSourceEndedAt is sent
// without cursor coordinates.
TEST_F(WebContentsViewAuraTest,
       StartDraggingOutsideBoundsEndsDragWithoutCoordinates) {
  const char kGoogleUrl[] = "https://google.com/";
  NavigateAndCommit(GURL(kGoogleUrl));

  TestDragDropClient drag_drop_client(root_window());

  TestDragEndedWebContentsDelegate delegate;
  web_contents()->SetDelegate(&delegate);

  TestDragEndedFrameWidget frame_widget(
      BindFakeFrameWidgetInterfaces(main_rfh()));
  base::RunLoop run_loop;
  frame_widget.set_quit_closure(run_loop.QuitClosure());

  WebContentsViewAura* view = GetView();
  const gfx::Rect bounds = view->GetContentNativeView()->GetBoundsInScreen();
  aura::Env::GetInstance()->SetLastMouseLocation(
      gfx::Point(bounds.right() + 50, bounds.bottom() + 50));
  UpdateLeftMouseState(view->GetContentNativeView(),
                       ui::EventType::kMousePressed);

  DropData drop_data;
  drop_data.url_infos = {ui::ClipboardUrlInfo{GURL(kGoogleUrl), u""}};

  view->StartDragging(*main_rfh(), drop_data,
                      blink::DragOperationsMask::kDragOperationCopy,
                      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(),
                      blink::mojom::DragEventSourceInfo(
                          gfx::Point(), ui::mojom::DragEventSource::kMouse));

  EXPECT_FALSE(drag_drop_client.GetDragDropData());
  EXPECT_FALSE(view->drag_security_info_.did_initiate());
  EXPECT_TRUE(delegate.handle_drag_ended_called());

  run_loop.Run();
  EXPECT_TRUE(frame_widget.drag_source_ended_at_called());
  EXPECT_EQ(std::nullopt, frame_widget.last_drag_source_ended_client_point());
  EXPECT_EQ(std::nullopt, frame_widget.last_drag_source_ended_screen_point());
  EXPECT_EQ(ui::mojom::DragOperation::kNone, frame_widget.operation());
  EXPECT_TRUE(frame_widget.system_drag_ended_called());

  web_contents()->SetDelegate(nullptr);
}

// Regression test ensuring `drag_drop_client_owner_` is cleared as soon as
// `StartDragAndDrop()` returns, even when `EndDrag()` is deferred. A later
// `CancelDrag()` (e.g. from navigation or renderer termination) must not cancel
// a new, unrelated drag running on the same `DragDropClient`, and a subsequent
// drag must start cleanly once the deferred `EndDrag()` completes.
TEST_F(WebContentsViewAuraTest,
       CancelDragDoesNotCancelSubsequentDragAfterNativeLoop) {
  NavigateAndCommit(GURL("https://example.com/"));

  TestDragDropClient drag_drop_client(root_window());
  TestDragEndedFrameWidget frame_widget(
      BindFakeFrameWidgetInterfaces(main_rfh()));

  WebContentsViewAura* view = GetView();
  // Reserve a source session so `EndDragAfterNativeLoop()` defers `EndDrag()`
  // after `StartDragAndDrop()` returns.
  view->end_drag_runner_session_id_ = view->drag_session_id_;

  const gfx::Point location =
      view->GetContentNativeView()->GetBoundsInScreen().CenterPoint();
  aura::Env::GetInstance()->SetLastMouseLocation(location);
  UpdateLeftMouseState(view->GetContentNativeView(),
                       ui::EventType::kMousePressed);

  DropData drop_data;
  drop_data.text = u"First drag";
  const blink::mojom::DragEventSourceInfo event_info(
      location, ui::mojom::DragEventSource::kMouse);

  view->StartDragging(
      *main_rfh(), drop_data, blink::DragOperationsMask::kDragOperationCopy,
      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(), event_info);

  // Even while `EndDrag()` is deferred (`did_initiate()` is still true), the
  // native drag loop has returned so `drag_drop_client_owner_` must be cleared.
  ASSERT_TRUE(view->drag_security_info_.did_initiate());
  EXPECT_FALSE(view->drag_drop_client_owner_);

  // Start a new, unrelated drag on the same DragDropClient (e.g. a tab drag).
  drag_drop_client.DragCancel();
  ASSERT_FALSE(drag_drop_client.IsDragDropInProgress());
  drag_drop_client.StartDragAndDrop(std::make_unique<ui::OSExchangeData>(),
                                    root_window(), root_window(), location,
                                    ui::DragDropTypes::DRAG_MOVE,
                                    ui::mojom::DragEventSource::kMouse);
  ASSERT_TRUE(drag_drop_client.IsDragDropInProgress());

  // `CancelDrag()` should not cancel the new drag on DragDropClient.
  view->CancelDrag();
  EXPECT_TRUE(drag_drop_client.IsDragDropInProgress());

  // Complete the deferred `EndDrag()` and verify `view` can start a new drag.
  view->end_drag_runner_.RunAndReset();
  EXPECT_FALSE(view->drag_security_info_.did_initiate());

  UpdateLeftMouseState(view->GetContentNativeView(),
                       ui::EventType::kMouseReleased);
  UpdateLeftMouseState(view->GetContentNativeView(),
                       ui::EventType::kMousePressed);
  const std::u16string second_drag_text = u"Second drag";
  DropData second_drop_data;
  second_drop_data.text = second_drag_text;
  view->StartDragging(*main_rfh(), second_drop_data,
                      blink::DragOperationsMask::kDragOperationCopy,
                      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(),
                      event_info);
  ASSERT_TRUE(drag_drop_client.GetDragDropData());
  EXPECT_EQ(second_drag_text, drag_drop_client.GetDragDropData()->GetString());
  EXPECT_FALSE(view->drag_drop_client_owner_);

  view->end_drag_runner_.RunAndReset();
}

// Tests that a delayed enter-targeting reply after exit cannot restore drag
// state or prevent drag-ended notifications when the native drag loop returns.
TEST_F(WebContentsViewAuraSessionIdTest,
       DragEnterCallbackAfterExitEndsSourceDrag) {
  NavigateAndCommit(GURL("https://example.com/"));
  TestDragEndedWebContentsDelegate delegate;
  web_contents()->SetDelegate(&delegate);
  TestDragEndedFrameWidget frame_widget(
      BindFakeFrameWidgetInterfaces(main_rfh()));
  WebContentsViewAura* view = GetView();
  auto* source_rwh =
      static_cast<RenderWidgetHostImpl*>(main_rfh()->GetRenderWidgetHost());
  DropData drop_data;
  drop_data.text = u"Source drag";
  auto delayed_enter =
      TargetingCallback(/*enter=*/true, view->drag_session_id_);

  view->drag_security_info_.OnDragInitiated(source_rwh, drop_data);
  view->OnDragExited();
  std::move(delayed_enter).Run();
  view->EndDragAfterNativeLoop(source_rwh->GetWeakPtr(), DragOperation::kNone);
  frame_widget.FlushForTesting();

  // The stale reply must not revive the drag or delay source completion.
  EXPECT_FALSE(view->drag_in_progress_);
  EXPECT_FALSE(static_cast<bool>(view->end_drag_runner_));
  EXPECT_FALSE(view->drag_security_info_.did_initiate());
  EXPECT_TRUE(delegate.handle_drag_ended_called());
  EXPECT_TRUE(frame_widget.drag_source_ended_at_called());
  EXPECT_TRUE(frame_widget.last_drag_source_ended_client_point().has_value());
  EXPECT_TRUE(frame_widget.last_drag_source_ended_screen_point().has_value());
  EXPECT_TRUE(frame_widget.system_drag_ended_called());

  view->end_drag_runner_.RunAndReset();
  web_contents()->SetDelegate(nullptr);
}

// Tests that updates before the enter reply and stale enter/update replies are
// ignored.
TEST_F(WebContentsViewAuraSessionIdTest,
       DragTargetingCallbacksFromPreviousDragAreIgnored) {
  NavigateAndCommit(GURL("https://example.com/"));
  TestDragEndedFrameWidget frame_widget(
      BindFakeFrameWidgetInterfaces(main_rfh()));

  auto* view = GetView();
  // An update arriving before the initial enter reply must not start a drag.
  const uint64_t pending_session_id = ++view->drag_session_id_;
  TargetingCallback(/*enter=*/false, pending_session_id).Run();
  EXPECT_FALSE(view->drag_in_progress_);
  EXPECT_FALSE(view->current_drag_data_);

  // Hold the old replies while the pointer exits and enters a new session.
  auto delayed_enter = TargetingCallback(/*enter=*/true, pending_session_id);
  auto delayed_update = TargetingCallback(/*enter=*/false, pending_session_id);
  view->OnDragExited();
  EnterDrag();
  frame_widget.FlushForTesting();
  ASSERT_TRUE(view->current_drag_data_);
  const uint64_t session_id = view->drag_session_id_;
  ASSERT_NE(pending_session_id, session_id);
  const DropData* current_data = view->current_drag_data_.get();

  // Old replies must neither replace the new data nor send a drag-over IPC.
  std::move(delayed_enter).Run();
  std::move(delayed_update).Run();
  frame_widget.FlushForTesting();
  ExpectCurrentDrag(session_id, current_data);
  EXPECT_FALSE(frame_widget.drag_target_drag_over_called());

  view->OnDragExited();
}

// Tests that a renderer drag-over reply from an earlier session cannot update
// the operation or handling state of a newer drag.
TEST_F(WebContentsViewAuraSessionIdTest,
       RendererDragReplyFromPreviousSessionIsIgnored) {
  NavigateAndCommit(GURL("https://example.com/"));
  TestDragEndedFrameWidget frame_widget(
      BindFakeFrameWidgetInterfaces(main_rfh()));
  auto* view = GetView();

  EnterDrag();
  frame_widget.FlushForTesting();
  frame_widget.DelayNextDragTargetDragOver();
  view->OnDragUpdated(DragEvent());
  frame_widget.FlushForTesting();
  ASSERT_TRUE(frame_widget.has_pending_drag_target_drag_over_callback());

  view->OnDragExited();
  EnterDrag();
  frame_widget.FlushForTesting();
  ASSERT_TRUE(view->current_drag_data_);
  view->current_drag_data_->operation = DragOperation::kCopy;
  view->current_drag_data_->document_is_handling_drag = false;
  const uint64_t session_id = view->drag_session_id_;
  const DropData* current_data = view->current_drag_data_.get();

  frame_widget.RespondToPendingDragTargetDragOver(
      DragOperation::kMove, /*document_is_handling_drag=*/true);
  frame_widget.FlushForTesting();

  ExpectCurrentDrag(session_id, current_data);
  EXPECT_EQ(DragOperation::kCopy, current_data->operation);
  EXPECT_FALSE(current_data->document_is_handling_drag);
  view->OnDragExited();
}

// Completes an older accepted drop after a new drag enters. The old drop may
// reach the renderer without changing the new drag or its delegate state.
TEST_F(WebContentsViewAuraSessionIdTest, OldDropCompletionDoesNotEndNewDrag) {
  NavigateAndCommit(GURL("https://example.com/"));
  TestDragEndedFrameWidget frame_widget(
      BindFakeFrameWidgetInterfaces(main_rfh()));
  auto* view = GetView();
  auto async_drop_delegate =
      std::make_unique<TestAsyncDropWebContentsViewDelegate>();
  auto* delegate = async_drop_delegate.get();
  view->SetDelegateForTesting(std::move(async_drop_delegate));
  TestDragDestDelegate drag_dest_delegate;
  view->SetDragDestDelegateForTesting(&drag_dest_delegate);

  EnterDrag();
  frame_widget.FlushForTesting();
  ASSERT_TRUE(view->current_drag_data_);
  std::optional<DropData> result = *view->current_drag_data_;
  DragOperation output_drag_op = DragOperation::kNone;
  view->GetDropCallback(DragEvent())
      .Run(std::make_unique<ui::OSExchangeData>(drag_data_->provider().Clone()),
           output_drag_op, /*drag_image_layer_owner=*/nullptr);
  ASSERT_TRUE(delegate->drop_completion_);

  EnterDrag();
  frame_widget.FlushForTesting();
  const uint64_t session_id = view->drag_session_id_;
  const DropData* current_data = view->current_drag_data_.get();
  ASSERT_TRUE(current_data->text);
  EXPECT_EQ(*current_data->text, drag_dest_delegate.drag_text());
  bool end_drag_called = false;
  view->end_drag_runner_.ReplaceClosure(
      base::BindLambdaForTesting([&] { end_drag_called = true; }));
  view->end_drag_runner_session_id_ = session_id;
  const int drop_count = frame_widget.drag_target_drop_count();
  const int delegate_drop_count = drag_dest_delegate.drop_count();

  std::move(delegate->drop_completion_).Run(std::move(result));
  frame_widget.FlushForTesting();
  ExpectCurrentDrag(session_id, current_data);
  EXPECT_EQ(drop_count + 1, frame_widget.drag_target_drop_count());
  EXPECT_EQ(delegate_drop_count, drag_dest_delegate.drop_count());
  EXPECT_EQ(*current_data->text, drag_dest_delegate.drag_text());
  EXPECT_FALSE(end_drag_called);

  view->OnDropExit(session_id);
  EXPECT_TRUE(end_drag_called);

  view->SetDragDestDelegateForTesting(nullptr);
}

// Deferred drop cleanup must affect only its originating session, whether the
// callback is cancelled or its delayed targeting reply eventually arrives.
TEST_F(WebContentsViewAuraSessionIdTest,
       OldDropTargetingReplyDoesNotEndNewDrag) {
  NavigateAndCommit(GURL("https://example.com/"));
  TestDragEndedFrameWidget frame_widget(
      BindFakeFrameWidgetInterfaces(main_rfh()));
  WebContentsViewAura* view = GetView();
  auto* target = static_cast<RenderWidgetHostViewBase*>(
      main_rfh()->GetRenderWidgetHost()->GetView());

  // Hold a drop callback and its targeting reply until a newer drag enters.
  EnterDrag();
  frame_widget.FlushForTesting();
  const uint64_t old_session_id = view->drag_session_id_;
  auto cancelled_callback = view->GetDropCallback(DragEvent());
  auto callback = base::BindOnce(
      &WebContentsViewAura::PerformDropCallback,
      view->weak_ptr_factory_.GetWeakPtr(),
      WebContentsViewAura::DropMetadata(DragEvent()), old_session_id,
      std::make_unique<ui::OSExchangeData>(drag_data_->provider().Clone()),
      base::ScopedClosureRunner(
          base::BindOnce(&WebContentsViewAura::OnDropExit,
                         view->weak_ptr_factory_.GetWeakPtr(), old_session_id)),
      target->GetWeakPtr(), kClientPt);

  EnterDrag();
  frame_widget.FlushForTesting();
  const uint64_t session_id = view->drag_session_id_;
  const DropData* current_data = view->current_drag_data_.get();
  bool end_drag_called = false;
  view->end_drag_runner_.ReplaceClosure(
      base::BindLambdaForTesting([&] { end_drag_called = true; }));
  view->end_drag_runner_session_id_ = old_session_id;

  cancelled_callback.Reset();
  ExpectCurrentDrag(session_id, current_data);
  EXPECT_TRUE(end_drag_called);

  end_drag_called = false;
  view->end_drag_runner_.ReplaceClosure(
      base::BindLambdaForTesting([&] { end_drag_called = true; }));
  view->end_drag_runner_session_id_ = session_id;

  std::move(callback).Run();
  frame_widget.FlushForTesting();
  ExpectCurrentDrag(session_id, current_data);
  EXPECT_EQ(0, frame_widget.drag_target_drop_count());
  EXPECT_FALSE(end_drag_called);
  EXPECT_TRUE(view->end_drag_runner_);
  EXPECT_EQ(session_id, view->end_drag_runner_session_id_);

  // Only the newer drag's own cleanup should run its completion runner.
  view->OnDropExit(session_id);
  EXPECT_TRUE(end_drag_called);
}

// Verifies that if asynchronous drop hit-testing discards its callback without
// invoking `PerformDropCallback()`, destroying the bound cleanup still clears
// pending drop state and completes the deferred source drag.
TEST_F(WebContentsViewAuraSessionIdTest,
       DiscardedDropTargetingCallbackClearsPendingDrop) {
  NavigateAndCommit(GURL("https://example.com/"));
  TestDragEndedWebContentsDelegate delegate;
  web_contents()->SetDelegate(&delegate);
  base::ScopedClosureRunner reset_delegate(base::BindLambdaForTesting(
      [&] { web_contents()->SetDelegate(nullptr); }));
  TestDragEndedFrameWidget frame_widget(
      BindFakeFrameWidgetInterfaces(main_rfh()));
  WebContentsViewAura* view = GetView();
  auto* source_rwh = InitiateSourceDrag();
  EnterDrag();
  frame_widget.FlushForTesting();
  const uint64_t session_id = view->drag_session_id_;
  auto drop_cb = view->GetDropCallback(DragEvent());
  ASSERT_TRUE(drop_cb);

  auto* test_contents = static_cast<TestWebContents*>(web_contents());
  test_contents->SetDeferGetRenderWidgetHostAtPoint(true);
  DragOperation output_op = DragOperation::kNone;
  std::move(drop_cb).Run(
      std::make_unique<ui::OSExchangeData>(drag_data_->provider().Clone()),
      output_op, /*drag_image_layer_owner=*/nullptr);

  view->OnDragExited();
  frame_widget.FlushForTesting();
  view->EndDragAfterNativeLoop(source_rwh->GetWeakPtr(), DragOperation::kCopy);
  ExpectDeferredSourceDrag(session_id);
  EXPECT_EQ(0, delegate.DragEndedCount());

  // Overwriting the deferred targeting task destroys the outgoing
  // `PerformDropCallback` without invoking it; `drop_exit_cleanup` must still
  // invoke `OnDropExit()` and complete the source drag.
  auto* target = static_cast<RenderWidgetHostViewBase*>(source_rwh->GetView());
  ASSERT_TRUE(target);
  test_contents->GetRenderWidgetHostAtPointAsynchronously(target, kClientPt,
                                                          base::DoNothing());
  test_contents->SetDeferGetRenderWidgetHostAtPoint(false);
  frame_widget.FlushForTesting();

  ExpectCompletedSourceDrag();
  EXPECT_TRUE(view->pending_drop_session_ids_.empty());
  EXPECT_EQ(1, delegate.DragEndedCount());
  EXPECT_TRUE(frame_widget.drag_source_ended_at_called());
  EXPECT_TRUE(frame_widget.system_drag_ended_called());
}

class WebContentsViewAuraMissingViewTest
    : public WebContentsViewAuraTest,
      public testing::WithParamInterface<bool> {
 protected:
  void SetUp() override {
    IsolateAllSitesForTesting(command_line_.GetProcessCommandLine());
    WebContentsViewAuraTest::SetUp();
  }

 private:
  base::test::ScopedCommandLine command_line_;
};

TEST_P(WebContentsViewAuraMissingViewTest, EndDragOmitsCoordinates) {
  NavigateAndCommit(GURL("https://a.test/"));
  auto* child = NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://b.test/"),
      RenderFrameHostTester::For(main_rfh())->AppendChild("source"));
  ASSERT_TRUE(child);
  auto* main = RenderWidgetHostImpl::From(main_rfh()->GetRenderWidgetHost());
  auto* source = RenderWidgetHostImpl::From(child->GetRenderWidgetHost());
  ASSERT_NE(main, source);
  ASSERT_TRUE(main->GetView());
  ASSERT_TRUE(source->GetView());
  TestDragEndedFrameWidget widget(BindFakeFrameWidgetInterfaces(child));
  auto* view = GetView();
  view->drag_security_info_.OnDragInitiated(source, DropData());

  const bool detach_source = GetParam();
  auto* host = detach_source ? source : main;
  auto* saved_view = static_cast<RenderWidgetHostViewBase*>(host->GetView());
  host->SetView(nullptr);
  base::ScopedClosureRunner restore(
      base::BindLambdaForTesting([&] { host->SetView(saved_view); }));
  ASSERT_EQ(detach_source, !!view->GetContentNativeView());
  ASSERT_EQ(!detach_source, !!source->GetView());

  view->EndDrag(source->GetWeakPtr(), DragOperation::kCopy,
                /*drag_started=*/true);
  widget.FlushForTesting();
  EXPECT_TRUE(widget.drag_source_ended_at_called());
  EXPECT_TRUE(widget.system_drag_ended_called());
  EXPECT_FALSE(widget.last_drag_source_ended_client_point());
  EXPECT_FALSE(widget.last_drag_source_ended_screen_point());
}

INSTANTIATE_TEST_SUITE_P(All,
                         WebContentsViewAuraMissingViewTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& p) {
                           return p.param ? "MissingSubframeView"
                                          : "MissingContentView";
                         });

namespace {
class CallbackDragDropClient : public TestDragDropClient {
 public:
  using TestDragDropClient::TestDragDropClient;

  DragOperation StartDragAndDrop(std::unique_ptr<ui::OSExchangeData> data,
                                 aura::Window* root_window,
                                 aura::Window* source_window,
                                 const gfx::Point& screen_location,
                                 int allowed_operations,
                                 ui::mojom::DragEventSource source) override {
    const DragOperation result = TestDragDropClient::StartDragAndDrop(
        std::move(data), root_window, source_window, screen_location,
        allowed_operations, source);
    if (enter_target_) {
      std::move(enter_target_).Run();
    }
    return result;
  }

  void SetEnterTarget(base::OnceClosure callback) {
    enter_target_ = std::move(callback);
  }

 private:
  base::OnceClosure enter_target_;
};
}  // namespace

class WebContentsViewAuraPendingDropIsolationTest
    : public WebContentsViewAuraTest {
 protected:
  void SetUp() override {
    // Older callbacks must not affect another session even without stale
    // callback filtering.
    feature_list_.InitAndDisableFeature(features::kAuraDragDropSessionId);
    WebContentsViewAuraTest::SetUp();
  }

  struct Harness {
    explicit Harness(WebContentsViewAuraPendingDropIsolationTest& fixture)
        : contents(CHECK_DEREF(fixture.web_contents())),
          view(CHECK_DEREF(fixture.GetView())) {
      fixture.NavigateAndCommit(GURL("https://example.com/"));
      fixture.web_contents()->SetDelegate(&delegate);
      frame_widget.emplace(BindFakeFrameWidgetInterfaces(fixture.main_rfh()));
      auto async_drop_delegate = std::make_unique<AsyncDropDelegate>();
      drop_delegate = async_drop_delegate.get();
      view->SetDelegateForTesting(std::move(async_drop_delegate));
    }

    ~Harness() { contents->SetDelegate(nullptr); }

    const raw_ref<WebContents> contents;
    TestDragEndedWebContentsDelegate delegate;
    std::optional<TestDragEndedFrameWidget> frame_widget;
    const raw_ref<WebContentsViewAura> view;
    raw_ptr<AsyncDropDelegate> drop_delegate;
  };

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(WebContentsViewAuraPendingDropIsolationTest,
       ExternalDropTargetingDuringSourceLoop) {
  Harness h(*this);
  CallbackDragDropClient drag_drop_client(root_window());
  auto* contents = static_cast<TestWebContents*>(web_contents());
  contents->SetDeferGetRenderWidgetHostAtPoint(true);
  EnterDrag();
  DragOperation output_op = DragOperation::kNone;
  h.view->GetDropCallback(DragEvent())
      .Run(std::make_unique<ui::OSExchangeData>(drag_data_->provider().Clone()),
           output_op, /*drag_image_layer_owner=*/nullptr);
  contents->SetDeferGetRenderWidgetHostAtPoint(false);

  // The earlier external drop finds its target during the source's native
  // loop. No target entry was dispatched for the source itself.
  drag_drop_client.SetEnterTarget(base::BindLambdaForTesting([&] {
    contents->TriggerGetRenderWidgetHostAtPointAsynchronouslyCallback();
    ASSERT_TRUE(h.drop_delegate->completion().Wait());
    EXPECT_TRUE(h.view->drag_in_progress_);
  }));
  aura::Env::GetInstance()->SetLastMouseLocation(
      h.view->GetContentNativeView()->GetBoundsInScreen().CenterPoint());
  UpdateLeftMouseState(h.view->GetContentNativeView(),
                       ui::EventType::kMousePressed);
  h.view->StartDragging(*main_rfh(), DropData(),
                        blink::DragOperationsMask::kDragOperationCopy,
                        gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(),
                        blink::mojom::DragEventSourceInfo(
                            gfx::Point(), ui::mojom::DragEventSource::kMouse));
  EXPECT_TRUE(h.view->drag_in_progress_);
  ExpectCompletedSourceDrag();
  EXPECT_EQ(1, h.delegate.DragEndedCount());
  ASSERT_TRUE(h.drop_delegate->completion().IsReady());
  h.drop_delegate->completion().Take().Run(std::nullopt);
  EXPECT_FALSE(h.view->drag_in_progress_);
  EXPECT_EQ(1, h.delegate.DragEndedCount());
}

TEST_F(WebContentsViewAuraPendingDropIsolationTest,
       StaleDropDoesNotReportReplacementOperation) {
  Harness h(*this);
  EnterDrag();
  ASSERT_TRUE(h.view->drag_in_progress_);
  auto stale_drop = h.view->GetDropCallback(DragEvent());
  auto* contents = static_cast<TestWebContents*>(web_contents());
  contents->SetDeferGetRenderWidgetHostAtPoint(true);
  EnterDrag();
  EXPECT_FALSE(h.view->drag_in_progress_);
  contents->SetDeferGetRenderWidgetHostAtPoint(false);
  contents->TriggerGetRenderWidgetHostAtPointAsynchronouslyCallback();
  ASSERT_TRUE(base::test::RunUntil([&] { return h.view->drag_in_progress_; }));

  ASSERT_TRUE(h.view->current_drag_data_);
  h.view->current_drag_data_->operation = DragOperation::kCopy;
  DragOperation op = DragOperation::kCopy;
  std::move(stale_drop)
      .Run(std::make_unique<ui::OSExchangeData>(drag_data_->provider().Clone()),
           op, /*drag_image_layer_owner=*/nullptr);
  EXPECT_EQ(DragOperation::kNone, op);
  EXPECT_FALSE(h.drop_delegate->completion().IsReady());
  EXPECT_TRUE(h.view->drag_in_progress_);
  h.view->OnDragExited();
}

TEST_F(WebContentsViewAuraPendingDropIsolationTest,
       RejectedExternalDropPreservesNewSource) {
  Harness h(*this);
  EnterDrag();
  h.frame_widget->FlushForTesting();
  DragOperation op = DragOperation::kNone;
  h.view->GetDropCallback(DragEvent())
      .Run(std::make_unique<ui::OSExchangeData>(drag_data_->provider().Clone()),
           op, /*drag_image_layer_owner=*/nullptr);
  ASSERT_TRUE(h.drop_delegate->completion().Wait());

  auto* source = InitiateSourceDrag();
  EnterDrag();
  h.frame_widget->FlushForTesting();
  const uint64_t session = h.view->drag_session_id_;
  const DropData* data = h.view->current_drag_data_.get();
  ASSERT_TRUE(data);
  h.view->EndDragAfterNativeLoop(source->GetWeakPtr(), DragOperation::kCopy);
  h.drop_delegate->completion().Take().Run(std::nullopt);
  EXPECT_EQ(data, h.view->current_drag_data_.get());
  EXPECT_TRUE(h.view->drag_in_progress_);
  ExpectDeferredSourceDrag(session);
  EXPECT_EQ(0, h.delegate.DragEndedCount());

  h.view->OnDragExited();
  ExpectCompletedSourceDrag();
  EXPECT_EQ(1, h.delegate.DragEndedCount());
}

TEST_F(WebContentsViewAuraPendingDropIsolationTest,
       NewerDropDoesNotEndOlderSource) {
  Harness h(*this);
  TestDragDestDelegate destination;
  h.view->SetDragDestDelegateForTesting(&destination);
  base::ScopedClosureRunner reset_destination(base::BindLambdaForTesting(
      [&] { h.view->SetDragDestDelegateForTesting(nullptr); }));

  // The source is waiting on its own asynchronous drop.
  auto* source_rwh = InitiateSourceDrag();
  EnterDrag();
  h.frame_widget->FlushForTesting();
  ASSERT_TRUE(h.view->current_drag_data_);
  const uint64_t source_session = h.view->drag_session_id_;
  DropData source_data = *h.view->current_drag_data_;
  DragOperation output_op = DragOperation::kNone;
  h.view->GetDropCallback(DragEvent())
      .Run(std::make_unique<ui::OSExchangeData>(drag_data_->provider().Clone()),
           output_op, /*drag_image_layer_owner=*/nullptr);
  ASSERT_TRUE(h.drop_delegate->completion().Wait());
  auto finish_source_drop = h.drop_delegate->completion().Take();
  h.view->EndDragAfterNativeLoop(source_rwh->GetWeakPtr(),
                                 DragOperation::kCopy);

  // A newer external drop completes first. A subsequent unrelated exit must
  // not drain the source runner while its original drop is still pending.
  EnterDrag();
  h.frame_widget->FlushForTesting();
  ASSERT_TRUE(h.view->current_drag_data_);
  DropData external_data = *h.view->current_drag_data_;
  h.view->GetDropCallback(DragEvent())
      .Run(std::make_unique<ui::OSExchangeData>(drag_data_->provider().Clone()),
           output_op, /*drag_image_layer_owner=*/nullptr);
  ASSERT_TRUE(h.drop_delegate->completion().Wait());
  h.drop_delegate->completion().Take().Run(std::move(external_data));
  EXPECT_EQ(1, destination.drop_count());
  EXPECT_FALSE(h.view->dropped_in_this_web_contents_);
  EnterDrag();
  h.view->OnDragExited();
  ExpectDeferredSourceDrag(source_session);
  EXPECT_EQ(0, h.delegate.DragEndedCount());

  h.delegate.SetOnDragEnded(base::BindLambdaForTesting([&] {
    EXPECT_FALSE(h.view->drag_in_progress_);
    EXPECT_TRUE(h.view->pending_drop_session_ids_.empty());
  }));
  std::move(finish_source_drop).Run(std::move(source_data));
  h.frame_widget->FlushForTesting();
  EXPECT_EQ(1, destination.drop_count());
  EXPECT_TRUE(h.view->dropped_in_this_web_contents_);
  ExpectCompletedSourceDrag();
  EXPECT_FALSE(h.view->drag_in_progress_);
  EXPECT_TRUE(h.view->pending_drop_session_ids_.empty());
  EXPECT_EQ(1, h.delegate.DragEndedCount());
}

TEST_F(WebContentsViewAuraPendingDropIsolationTest,
       TargetEntryDuringLeavePreservesNewSession) {
  Harness h(*this);
  auto* source = InitiateSourceDrag();
  EnterDrag();
  h.frame_widget->FlushForTesting();
  h.view->EndDragAfterNativeLoop(source->GetWeakPtr(), DragOperation::kNone);
  ExpectDeferredSourceDrag(h.view->drag_session_id_);

  class EnterOnLeave : public TestDragDestDelegate {
   public:
    explicit EnterOnLeave(base::OnceClosure enter) : enter_(std::move(enter)) {}
    void OnDragLeave() override {
      if (enter_) {
        std::move(enter_).Run();
      }
    }

   private:
    base::OnceClosure enter_;
  } destination(base::BindLambdaForTesting([&] {
    ui::OSExchangeData data;
    data.SetString(u"Replacement target");
    ui::DropTargetEvent event(data, kClientPt, kScreenPt,
                              ui::DragDropTypes::DRAG_COPY);
    h.view->OnDragEntered(event);
    h.frame_widget->FlushForTesting();
    ASSERT_TRUE(h.view->current_drag_data_);
    EXPECT_EQ(u"Replacement target", h.view->current_drag_data_->text);
  }));
  h.view->SetDragDestDelegateForTesting(&destination);
  base::ScopedClosureRunner reset_destination(base::BindLambdaForTesting(
      [&] { h.view->SetDragDestDelegateForTesting(nullptr); }));

  h.view->OnDragExited();
  h.frame_widget->FlushForTesting();
  EXPECT_TRUE(h.view->drag_in_progress_);
  EXPECT_EQ(1, h.delegate.DragEndedCount());
  EXPECT_FALSE(h.view->end_drag_runner_);
  EXPECT_FALSE(h.view->drag_security_info_.did_initiate());
  EXPECT_FALSE(h.view->end_drag_runner_session_id_);
  ASSERT_TRUE(h.view->current_drag_data_);
  EXPECT_EQ(u"Replacement target", h.view->current_drag_data_->text);
}

TEST_F(WebContentsViewAuraPendingDropIsolationTest,
       StaleDropTargetingBeforeNativeLoopReturns) {
  Harness h(*this);
  auto* source = InitiateSourceDrag();
  EnterDrag();
  h.frame_widget->FlushForTesting();
  auto* contents = static_cast<TestWebContents*>(web_contents());
  contents->SetDeferGetRenderWidgetHostAtPoint(true);
  DragOperation op = DragOperation::kNone;
  h.view->GetDropCallback(DragEvent())
      .Run(std::make_unique<ui::OSExchangeData>(drag_data_->provider().Clone()),
           op, /*drag_image_layer_owner=*/nullptr);
  h.view->OnDragExited();
  contents->SetDeferGetRenderWidgetHostAtPoint(false);
  contents->TriggerGetRenderWidgetHostAtPointAsynchronouslyCallback();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return h.view->pending_drop_session_ids_.empty(); }));
  EXPECT_FALSE(h.view->drag_in_progress_);
  EXPECT_FALSE(h.view->current_rwh_for_drag_);
  EXPECT_FALSE(h.drop_delegate->completion().IsReady());
  EXPECT_EQ(0, h.delegate.DragEndedCount());

  // The drop is already gone, so the native loop must complete the source
  // immediately rather than installing a runner that can never be released.
  h.view->EndDragAfterNativeLoop(source->GetWeakPtr(), DragOperation::kNone);
  h.frame_widget->FlushForTesting();
  ExpectCompletedSourceDrag();
  EXPECT_EQ(1, h.delegate.DragEndedCount());
  EXPECT_TRUE(h.frame_widget->system_drag_ended_called());

  // A subsequent source can also drop while input is suppressed. No exit
  // follows this callback, so it must clean up without delivering a drop.
  source = InitiateSourceDrag();
  EnterDrag();
  auto ignore_input = web_contents()->IgnoreInputEvents(std::nullopt);
  auto ignored_drop = h.view->GetDropCallback(DragEvent());
  h.view->EndDragAfterNativeLoop(source->GetWeakPtr(), DragOperation::kNone);
  EXPECT_EQ(1, h.delegate.DragEndedCount());
  std::move(ignored_drop)
      .Run(std::make_unique<ui::OSExchangeData>(drag_data_->provider().Clone()),
           op, /*drag_image_layer_owner=*/nullptr);
  ExpectCompletedSourceDrag();
  EXPECT_FALSE(h.view->drag_in_progress_);
  EXPECT_FALSE(h.drop_delegate->completion().IsReady());
  EXPECT_EQ(2, h.delegate.DragEndedCount());
}

namespace {

// A drag-and-drop client that, while the native drag loop runs, enters and
// drops on `view` with the targeting requests held back, so their replies only
// arrive after the loop has returned. If `ignore_input_on_enter` is true, input
// events are ignored while entering the view.
class DelayedTargetingDragDropClient : public TestDragDropClient {
 public:
  DelayedTargetingDragDropClient(aura::Window* root_window,
                                 WebContentsViewAura* view,
                                 TestWebContents* web_contents,
                                 bool ignore_input_on_enter)
      : TestDragDropClient(root_window),
        view_(view),
        web_contents_(web_contents),
        ignore_input_on_enter_(ignore_input_on_enter) {}

  DragOperation StartDragAndDrop(std::unique_ptr<ui::OSExchangeData> data,
                                 aura::Window* root_window,
                                 aura::Window* source_window,
                                 const gfx::Point& screen_location,
                                 int allowed_operations,
                                 ui::mojom::DragEventSource source) override {
    auto drop_data =
        std::make_unique<ui::OSExchangeData>(data->provider().Clone());
    DragOperation op = TestDragDropClient::StartDragAndDrop(
        std::move(data), root_window, source_window, screen_location,
        allowed_operations, source);

    ui::DropTargetEvent event(*drop_data, kClientPt, kScreenPt,
                              ui::DragDropTypes::DRAG_COPY);
    web_contents_->SetDeferGetRenderWidgetHostAtPoint(true);
    aura::client::DragDropDelegate* delegate = view_;
    {
      std::optional<WebContents::ScopedIgnoreInputEvents> ignore_input;
      if (ignore_input_on_enter_) {
        ignore_input.emplace(web_contents_->IgnoreInputEvents(std::nullopt));
      }
      delegate->OnDragEntered(event);
    }
    // Queue the enter reply; it runs only once the loop has returned.
    web_contents_->TriggerGetRenderWidgetHostAtPointAsynchronouslyCallback();
    DragOperation output_drag_op = DragOperation::kNone;
    delegate->GetDropCallback(event).Run(std::move(drop_data), output_drag_op,
                                         /*drag_image_layer_owner=*/nullptr);
    web_contents_->TriggerGetRenderWidgetHostAtPointAsynchronouslyCallback();
    web_contents_->SetDeferGetRenderWidgetHostAtPoint(false);
    return op;
  }

 private:
  raw_ptr<WebContentsViewAura> view_;
  raw_ptr<TestWebContents> web_contents_;
  const bool ignore_input_on_enter_;
};

}  // namespace

// Ends drags without a source widget, since mapping the cursor into the source
// widget's coordinate space isn't supported by test views.
class EndDragWithoutSourceWebContentsViewAura : public WebContentsViewAura {
 public:
  using WebContentsViewAura::WebContentsViewAura;

  void EndDrag(base::WeakPtr<RenderWidgetHostImpl> source_rwh_weak_ptr,
               ui::mojom::DragOperation op,
               bool drag_started) override {
    WebContentsViewAura::EndDrag(nullptr, op, drag_started);
  }
};

// Parameterized on whether input events are ignored when the drag enters the
// view.
class WebContentsViewAuraDelayedTargetingTest
    : public WebContentsViewAuraTest,
      public testing::WithParamInterface<bool> {};

INSTANTIATE_TEST_SUITE_P(All,
                         WebContentsViewAuraDelayedTargetingTest,
                         testing::Bool());

// Tests that when the native drag loop returns before the targeting replies for
// the drag's enter and drop arrive, the end of the drag is deferred until the
// drop is processed, so the drop is still checked against the drag source.
TEST_P(WebContentsViewAuraDelayedTargetingTest,
       CrossSiteDropRefusedWhenTargetingIsDelayed) {
  if (!AreAllSitesIsolatedForTesting()) {
    GTEST_SKIP() << "Requires site isolation.";
  }

  NavigateAndCommit(GURL("https://a.test/"));
  RenderFrameHost* sub_rfh =
      RenderFrameHostTester::For(main_rfh())->AppendChild("sub");
  sub_rfh = NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://b.test/"), sub_rfh);
  auto* main_rwh =
      static_cast<RenderWidgetHostImpl*>(main_rfh()->GetRenderWidgetHost());
  auto* sub_rwh =
      static_cast<RenderWidgetHostImpl*>(sub_rfh->GetRenderWidgetHost());
  ASSERT_NE(main_rwh->GetSiteInstanceGroup(), sub_rwh->GetSiteInstanceGroup());

  EndDragWithoutSourceWebContentsViewAura test_view(
      static_cast<WebContentsImpl*>(web_contents()), nullptr);
  WebContentsViewAura* view = &test_view;
  static_cast<WebContentsView*>(view)->CreateView(nullptr);
  view->GetNativeView()->SetBounds(kBounds);
  root_window()->AddChild(view->GetNativeView());
  DelayedTargetingDragDropClient drag_drop_client(
      root_window(), view, static_cast<TestWebContents*>(web_contents()),
      /*ignore_input_on_enter=*/GetParam());
  bool drop_delivered = false;
  view->RegisterDropCallbackForTesting(base::BindLambdaForTesting(
      [&](RenderWidgetHostImpl*, const DropData&, const gfx::PointF&,
          const gfx::PointF&, int,
          bool drop_allowed) { drop_delivered = drop_allowed; }));

  const gfx::Point location =
      view->GetContentNativeView()->GetBoundsInScreen().CenterPoint();
  aura::Env::GetInstance()->SetLastMouseLocation(location);
  UpdateLeftMouseState(view->GetContentNativeView(),
                       ui::EventType::kMousePressed);

  // Drag from the b.test subframe; the delayed targeting replies resolve to
  // the a.test main frame.
  DropData drop_data;
  drop_data.text = u"Drag data";
  view->StartDragging(*sub_rfh, drop_data,
                      blink::DragOperationsMask::kDragOperationCopy,
                      gfx::ImageSkia(), gfx::Vector2d(), gfx::Rect(),
                      blink::mojom::DragEventSourceInfo(
                          location, ui::mojom::DragEventSource::kMouse));
  EXPECT_TRUE(view->drag_security_info_.did_initiate());

  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_FALSE(drop_delivered);
  EXPECT_FALSE(view->current_drag_data_);
  EXPECT_FALSE(view->drag_in_progress_);
  EXPECT_FALSE(view->drag_security_info_.did_initiate());
}

// Tests that refusing a drop in PerformDropCallback() clears the drag state so
// a subsequent drag update doesn't report the refused drag's operation.
TEST_F(WebContentsViewAuraTest, RefusedDropClearsDragData) {
  if (!AreAllSitesIsolatedForTesting()) {
    GTEST_SKIP() << "Requires site isolation.";
  }

  NavigateAndCommit(GURL("https://a.test/"));
  RenderFrameHost* sub_rfh =
      RenderFrameHostTester::For(main_rfh())->AppendChild("sub");
  sub_rfh = NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://b.test/"), sub_rfh);
  auto* main_rwh =
      static_cast<RenderWidgetHostImpl*>(main_rfh()->GetRenderWidgetHost());
  auto* sub_rwh =
      static_cast<RenderWidgetHostImpl*>(sub_rfh->GetRenderWidgetHost());
  ASSERT_NE(main_rwh->GetSiteInstanceGroup(), sub_rwh->GetSiteInstanceGroup());

  WebContentsViewAura* view = GetView();
  DropData source_data;
  source_data.text = u"Drag data";
  view->drag_security_info_.OnDragInitiated(main_rwh, source_data);

  // Enter over the same-site main frame and negotiate a copy operation.
  ui::DropTargetEvent event = DragEvent();
  view->OnDragEntered(event);
  ASSERT_TRUE(view->current_drag_data_);
  view->UpdateDragOperation(DragOperation::kCopy,
                            /*document_is_handling_drag=*/true, main_rwh);
  ASSERT_EQ(DragOperation::kCopy, view->current_drag_data_->operation);

  // Drop on the cross-site subframe; PerformDropCallback() refuses the drop
  // and must clear the drag state.
  auto* sub_view = static_cast<RenderWidgetHostViewBase*>(sub_rwh->GetView());
  ASSERT_TRUE(sub_view);
  const uint64_t drag_session_id = view->drag_session_id_;
  view->PerformDropCallback(
      WebContentsViewAura::DropMetadata(event), drag_session_id,
      std::make_unique<ui::OSExchangeData>(drag_data_->provider().Clone()),
      base::ScopedClosureRunner(base::BindOnce(
          &WebContentsViewAura::OnDropExit,
          view->weak_ptr_factory_.GetWeakPtr(), drag_session_id)),
      sub_view->GetWeakPtr(), kClientPt);

  EXPECT_FALSE(view->current_drag_data_);
  EXPECT_FALSE(view->current_rwh_for_drag_);
  EXPECT_FALSE(view->drag_in_progress_);

  // A subsequent update before the next enter callback completes must not
  // observe the previous drag's negotiated operation.
  auto* test_contents = static_cast<TestWebContents*>(web_contents());
  test_contents->SetDeferGetRenderWidgetHostAtPoint(true);
  aura::client::DragUpdateInfo update_info = view->OnDragUpdated(event);
  test_contents->SetDeferGetRenderWidgetHostAtPoint(false);
  EXPECT_EQ(ui::DragDropTypes::DRAG_NONE, update_info.drag_operation);
}

}  // namespace content
