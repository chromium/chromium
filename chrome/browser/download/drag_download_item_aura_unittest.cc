// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>

#include "base/files/file_path.h"
#include "chrome/browser/download/drag_download_item.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/download/public/common/mock_download_item.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/aura/client/drag_drop_client.h"
#include "ui/aura/window.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom.h"
#include "ui/base/dragdrop/os_exchange_data.h"
#include "ui/gfx/geometry/point.h"
#include "ui/views/widget/widget.h"

namespace {

class RecordingDragDropClient : public aura::client::DragDropClient {
 public:
  ui::mojom::DragOperation StartDragAndDrop(
      std::unique_ptr<ui::OSExchangeData> data,
      aura::Window* root_window,
      aura::Window* source_window,
      const gfx::Point& screen_location,
      int allowed_operations,
      ui::mojom::DragEventSource source) override {
    source_ = source;
    location_ = screen_location;
    return ui::mojom::DragOperation::kNone;
  }
  void UpdateDragImage(const gfx::ImageSkia& image,
                       const gfx::Vector2d& offset) override {}
  void DragCancel() override {}
  bool IsDragDropInProgress() override { return false; }
  void AddObserver(aura::client::DragDropClientObserver* observer) override {}
  void RemoveObserver(aura::client::DragDropClientObserver* observer) override {
  }

  std::optional<ui::mojom::DragEventSource> source_;
  gfx::Point location_;
};

class DragDownloadItemAuraTest : public ChromeViewsTestBase {
 public:
  DragDownloadItemAuraTest() {
    set_native_widget_type(NativeWidgetType::kDesktop);
  }
};

// A download drag with a touch location is a touch drag at that location;
// otherwise it is a mouse drag.
TEST_F(DragDownloadItemAuraTest, DragEventSource) {
  std::unique_ptr<views::Widget> widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->Show();
  aura::Window* view = widget->GetNativeView();
  aura::Window* root_window = view->GetRootWindow();
  aura::client::DragDropClient* old_client =
      aura::client::GetDragDropClient(root_window);
  RecordingDragDropClient client;
  aura::client::SetDragDropClient(root_window, &client);

  const base::FilePath path(FILE_PATH_LITERAL("/tmp/file.txt"));
  testing::NiceMock<download::MockDownloadItem> item;
  ON_CALL(item, GetState())
      .WillByDefault(testing::Return(download::DownloadItem::COMPLETE));
  ON_CALL(item, GetTargetFilePath()).WillByDefault(testing::ReturnRef(path));
  ON_CALL(item, GetFileNameToReportUser())
      .WillByDefault(testing::Return(path.BaseName()));

  DragDownloadItem(&item, nullptr, view, /*touch_location=*/std::nullopt);
  EXPECT_EQ(ui::mojom::DragEventSource::kMouse, client.source_);

  const gfx::Point touch_location(5, 6);
  DragDownloadItem(&item, nullptr, view, touch_location);
  EXPECT_EQ(ui::mojom::DragEventSource::kTouch, client.source_);
  EXPECT_EQ(touch_location, client.location_);

  aura::client::SetDragDropClient(root_window, old_client);
}

}  // namespace
