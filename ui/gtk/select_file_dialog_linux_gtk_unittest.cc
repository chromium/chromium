// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gtk/select_file_dialog_linux_gtk.h"

#include <gtk/gtk.h>

#include <memory>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/task_environment.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/glib/scoped_gobject.h"
#include "ui/gtk/gtk_compat.h"
#include "ui/gtk/gtk_ui_platform_stub.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "ui/shell_dialogs/select_file_policy.h"
#include "ui/shell_dialogs/selected_file_info.h"

namespace gtk {

namespace {

class TestListener : public ui::SelectFileDialog::Listener {
 public:
  void FileSelected(const ui::SelectedFileInfo& file, int index) override {
    selected_path_ = file.path();
  }

  void MultiFilesSelected(
      const std::vector<ui::SelectedFileInfo>& files) override {
    for (const auto& file : files) {
      selected_paths_.push_back(file.path());
    }
  }

  void FileSelectionCanceled() override { canceled_ = true; }

  bool canceled_ = false;
  base::FilePath selected_path_;
  std::vector<base::FilePath> selected_paths_;
};

// Records the windows passed to ShowGtkWindow(), holding a reference so they
// outlive the dialog's `GtkWindowDestroy()`. When `defer_show_` is set, leaves
// them unmapped, like GtkUiPlatformWayland does while a transient parent is
// being exported.
class TestGtkUiPlatform : public GtkUiPlatformStub {
 public:
  TestGtkUiPlatform() = default;
  ~TestGtkUiPlatform() override = default;

  void ShowGtkWindow(GtkWindow* window) override {
    shown_windows_.push_back(WrapGObject(window));
    if (!defer_show_) {
      GtkUiPlatformStub::ShowGtkWindow(window);
    }
  }

  void set_defer_show(bool defer_show) { defer_show_ = defer_show; }
  const std::vector<ScopedGObject<GtkWindow>>& shown_windows() const {
    return shown_windows_;
  }

 private:
  bool defer_show_ = false;
  std::vector<ScopedGObject<GtkWindow>> shown_windows_;
};

// Reads the "visible" property through GObject, since GTK functions are only
// reachable from inside the gtk component.
bool IsVisible(GtkWidget* widget) {
  gboolean visible = FALSE;
  g_object_get(widget, "visible", &visible, nullptr);
  return visible;
}

}  // namespace

class SelectFileDialogLinuxGtkTest : public testing::Test {
 public:
  SelectFileDialogLinuxGtkTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
  ~SelectFileDialogLinuxGtkTest() override = default;

 protected:
  void SetUp() override {
    SelectFileDialogLinuxGtk::ResetForTesting();
    platform_ = std::make_unique<TestGtkUiPlatform>();
    listener_ = std::make_unique<TestListener>();
    dialog_ = base::MakeRefCounted<SelectFileDialogLinuxGtk>(
        listener_.get(), nullptr, platform_.get());
  }

  void TearDown() override {
    dialog_.reset();
    listener_.reset();
    platform_.reset();
    SelectFileDialogLinuxGtk::ResetForTesting();
  }

  GtkWidget* GetDialogWidget() {
    if (dialog_->dialogs_.empty()) {
      return nullptr;
    }
    return dialog_->dialogs_.begin()->first;
  }

  bool IsRunning(gfx::NativeWindow parent_window) const {
    return dialog_->IsRunning(parent_window);
  }

  void OnSelectSingleFileDialogResponse(GtkWidget* dialog, int response_id) {
    dialog_->OnSelectSingleFileDialogResponse(dialog, response_id);
  }

  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<TestGtkUiPlatform> platform_;
  std::unique_ptr<TestListener> listener_;
  scoped_refptr<SelectFileDialogLinuxGtk> dialog_;
};

// Tests that dialog creation is deferred when an activation key (e.g. Enter) is
// held down, and only opens after the key is released.
TEST_F(SelectFileDialogLinuxGtkTest, DeferDialogUntilActivationKeyReleased) {
  SelectFileDialogLinuxGtk::SetActivationKeyDownForTesting(true);

  dialog_->SelectFile(ui::SelectFileDialog::SELECT_OPEN_FILE, u"Open File",
                      base::FilePath(), nullptr, 0,
                      base::FilePath::StringType(), nullptr);

  // Dialog must not be created yet while the activation key is held down.
  EXPECT_FALSE(GetDialogWidget());
  EXPECT_TRUE(IsRunning(nullptr));

  // Release the key.
  SelectFileDialogLinuxGtk::SetActivationKeyDownForTesting(false);

  // Now the dialog should be created and visible.
  EXPECT_TRUE(GetDialogWidget());
  EXPECT_TRUE(IsRunning(nullptr));
}

// Tests that an accept response is ignored during the 500ms cooldown period
// and accepted after the cooldown period elapses.
TEST_F(SelectFileDialogLinuxGtkTest, AcceptResponseCooldown) {
  dialog_->SelectFile(ui::SelectFileDialog::SELECT_OPEN_FILE, u"Open File",
                      base::FilePath(), nullptr, 0,
                      base::FilePath::StringType(), nullptr);

  GtkWidget* widget = GetDialogWidget();
  ASSERT_TRUE(widget);

  // Attempt to accept at t=100ms (< 500ms).
  task_environment_.FastForwardBy(base::Milliseconds(100));
  OnSelectSingleFileDialogResponse(widget, GTK_RESPONSE_ACCEPT);

  // File must NOT have been selected, dialog must still be open.
  EXPECT_TRUE(listener_->selected_path_.empty());
  EXPECT_FALSE(listener_->canceled_);
  EXPECT_EQ(GetDialogWidget(), widget);

  // Advance time past the 500ms cooldown (e.g. another 450ms -> 550ms total).
  task_environment_.FastForwardBy(base::Milliseconds(450));

  // Simulate user response after cooldown.
  OnSelectSingleFileDialogResponse(widget, GTK_RESPONSE_ACCEPT);

  // The accept response is now processed (even if no file path was selected in
  // stub dialog, FileNotSelected is called and dialog is closed).
  EXPECT_FALSE(GetDialogWidget());
}

// Tests that cancel responses are not delayed by the cooldown.
TEST_F(SelectFileDialogLinuxGtkTest, CancelResponseImmediatelyAllowed) {
  dialog_->SelectFile(ui::SelectFileDialog::SELECT_OPEN_FILE, u"Open File",
                      base::FilePath(), nullptr, 0,
                      base::FilePath::StringType(), nullptr);

  GtkWidget* widget = GetDialogWidget();
  ASSERT_TRUE(widget);

  // Cancel immediately at t=0ms.
  OnSelectSingleFileDialogResponse(widget, GTK_RESPONSE_CANCEL);

  // Cancel must be processed immediately without waiting for cooldown.
  EXPECT_TRUE(listener_->canceled_);
  EXPECT_FALSE(GetDialogWidget());
}

// Tests that pressing and releasing the Enter key via ui::KeyEvent properly
// defers and then opens the dialog.
TEST_F(SelectFileDialogLinuxGtkTest,
       DeferDialogUntilEnterKeyReleasedViaKeyEvent) {
  ui::KeyEvent enter_press(ui::EventType::kKeyPressed, ui::VKEY_RETURN,
                           ui::EF_NONE);
  SelectFileDialogLinuxGtk::DispatchKeyEventForTesting(&enter_press);

  dialog_->SelectFile(ui::SelectFileDialog::SELECT_OPEN_FILE, u"Open File",
                      base::FilePath(), nullptr, 0,
                      base::FilePath::StringType(), nullptr);

  EXPECT_FALSE(GetDialogWidget());
  EXPECT_TRUE(IsRunning(nullptr));

  // Auto-repeat press events should keep the dialog deferred.
  SelectFileDialogLinuxGtk::DispatchKeyEventForTesting(&enter_press);
  EXPECT_FALSE(GetDialogWidget());

  // Key release should trigger dialog mapping.
  ui::KeyEvent enter_release(ui::EventType::kKeyReleased, ui::VKEY_RETURN,
                             ui::EF_NONE);
  SelectFileDialogLinuxGtk::DispatchKeyEventForTesting(&enter_release);

  EXPECT_TRUE(GetDialogWidget());
  EXPECT_TRUE(IsRunning(nullptr));
}

// Tests that CancelMode (e.g. window blur or focus loss) clears activation keys
// and resumes any deferred dialog.
TEST_F(SelectFileDialogLinuxGtkTest, CancelModeClearsActivationKeys) {
  ui::KeyEvent space_press(ui::EventType::kKeyPressed, ui::VKEY_SPACE,
                           ui::EF_NONE);
  SelectFileDialogLinuxGtk::DispatchKeyEventForTesting(&space_press);

  dialog_->SelectFile(ui::SelectFileDialog::SELECT_OPEN_FILE, u"Open File",
                      base::FilePath(), nullptr, 0,
                      base::FilePath::StringType(), nullptr);

  EXPECT_FALSE(GetDialogWidget());

  SelectFileDialogLinuxGtk::DispatchCancelModeForTesting();

  EXPECT_TRUE(GetDialogWidget());
  EXPECT_TRUE(IsRunning(nullptr));
}

// Tests that the dialog leaves mapping to GtkUiPlatform::ShowGtkWindow(), so
// that the platform can wait for the transient parent before the dialog
// appears.
TEST_F(SelectFileDialogLinuxGtkTest, PlatformMapsDialog) {
  platform_->set_defer_show(true);

  dialog_->SelectFile(ui::SelectFileDialog::SELECT_OPEN_FILE, u"Open File",
                      base::FilePath(), nullptr, 0,
                      base::FilePath::StringType(), nullptr);

  GtkWidget* widget = GetDialogWidget();
  ASSERT_TRUE(widget);
  ASSERT_EQ(platform_->shown_windows().size(), 1u);
  GtkWindow* window = platform_->shown_windows()[0].get();
  EXPECT_EQ(reinterpret_cast<GtkWidget*>(window), widget);
  EXPECT_FALSE(IsVisible(widget));

  // The platform maps the dialog once the transient parent is in effect.
  platform_->GtkUiPlatformStub::ShowGtkWindow(window);
  EXPECT_TRUE(IsVisible(widget));
}

// Tests that folder selection dialogs restrict the view to folders without
// showing a filter drop-down that has a single "Select Folder" entry.
TEST_F(SelectFileDialogLinuxGtkTest, SelectFolderHasNoUserSelectableFilters) {
  dialog_->SelectFile(ui::SelectFileDialog::SELECT_FOLDER, u"Select Folder",
                      base::FilePath(), nullptr, 0,
                      base::FilePath::StringType(), nullptr);

  GtkWidget* widget = GetDialogWidget();
  ASSERT_TRUE(widget);

  EXPECT_EQ(SelectFileDialogLinuxGtk::GetFilterCountForTesting(widget), 0);

  // The view must still be restricted to folders.
  GObject* filter = nullptr;
  g_object_get(widget, "filter", &filter, nullptr);
  ASSERT_TRUE(filter);
  g_object_unref(filter);
}

// Tests that a filter with an empty description falls back to a name built
// from its extensions instead of being left unnamed.
TEST_F(SelectFileDialogLinuxGtkTest, EmptyFilterDescriptionUsesExtensions) {
  ui::SelectFileDialog::FileTypeInfo file_types({{"txt"}, {"png"}},
                                                {u"", u"Image"});
  dialog_->SelectFile(ui::SelectFileDialog::SELECT_OPEN_FILE, u"Open File",
                      base::FilePath(), &file_types, 1,
                      base::FilePath::StringType(), nullptr);

  GtkWidget* widget = GetDialogWidget();
  ASSERT_TRUE(widget);
  // The 1st filter (selected by index 1) is named from its extension instead
  // of its empty description.
  EXPECT_EQ(SelectFileDialogLinuxGtk::GetSelectedFilterNameForTesting(widget),
            "*.txt");
}

// Tests that a filter's description is followed by its extensions.
TEST_F(SelectFileDialogLinuxGtkTest, FilterDescriptionShowsExtensions) {
  ui::SelectFileDialog::FileTypeInfo file_types({{"txt", "text", "xml"}},
                                                {u"Custom Files"});
  dialog_->SelectFile(ui::SelectFileDialog::SELECT_OPEN_FILE, u"Open File",
                      base::FilePath(), &file_types, 1,
                      base::FilePath::StringType(), nullptr);

  GtkWidget* widget = GetDialogWidget();
  ASSERT_TRUE(widget);
  EXPECT_EQ(SelectFileDialogLinuxGtk::GetSelectedFilterNameForTesting(widget),
            "Custom Files (*.text, *.txt, *.xml)");
}

// Tests that destroying a file dialog while its initial folder is still loading
// does not crash when pending GLib callbacks complete.
TEST_F(SelectFileDialogLinuxGtkTest, DestroyWhileLoadingCurrentFolder) {
  if (!GtkCheckVersion(4)) {
    GTEST_SKIP() << "Requires GTK4";
  }
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath deep_dir = temp_dir.GetPath();
  for (int i = 0; i < 15; ++i) {
    deep_dir = deep_dir.AppendASCII("d");
  }
  ASSERT_TRUE(base::CreateDirectory(deep_dir));

  // Use a plain stub platform that does not hold an extra reference to the
  // dialog window, so destroying the dialog disposes it synchronously.
  GtkUiPlatformStub platform;
  TestListener listener;
  for (int i = 0; i < 20; ++i) {
    auto dialog = base::MakeRefCounted<SelectFileDialogLinuxGtk>(
        &listener, nullptr, &platform);
    dialog->SelectFile(ui::SelectFileDialog::SELECT_OPEN_FILE, u"Open File",
                       deep_dir, nullptr, 0, base::FilePath::StringType(),
                       nullptr);
    const int spins = (i % 10) + 1;
    for (int j = 0; j < spins; ++j) {
      g_main_context_iteration(nullptr, FALSE);
      base::PlatformThread::Sleep(base::Microseconds(300));
    }
    dialog->ListenerDestroyed();
    dialog.reset();
    for (int j = 0; j < 20; ++j) {
      while (g_main_context_iteration(nullptr, FALSE)) {
      }
      base::PlatformThread::Sleep(base::Milliseconds(1));
    }
  }
  task_environment_.FastForwardBy(base::Seconds(3));
  for (int j = 0; j < 20; ++j) {
    while (g_main_context_iteration(nullptr, FALSE)) {
    }
    base::PlatformThread::Sleep(base::Milliseconds(1));
  }
}

// Tests that destroying a file dialog while recent files are still loading
// does not crash when pending GLib callbacks complete.
TEST_F(SelectFileDialogLinuxGtkTest, DestroyWhileLoadingRecentFiles) {
  if (!GtkCheckVersion(4)) {
    GTEST_SKIP() << "Requires GTK4";
  }
  GtkUiPlatformStub platform;
  TestListener listener;
  for (int i = 0; i < 10; ++i) {
    auto dialog = base::MakeRefCounted<SelectFileDialogLinuxGtk>(
        &listener, nullptr, &platform);
    dialog->SelectFile(ui::SelectFileDialog::SELECT_OPEN_FILE, u"Open File",
                       base::FilePath(), nullptr, 0,
                       base::FilePath::StringType(), nullptr);
    dialog->ListenerDestroyed();
    dialog.reset();
  }
  for (int j = 0; j < 30; ++j) {
    while (g_main_context_iteration(nullptr, FALSE)) {
    }
    base::PlatformThread::Sleep(base::Milliseconds(1));
  }
}

}  // namespace gtk
