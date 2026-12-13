// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/ash/shell_delegate/chrome_shell_delegate.h"

#include <optional>
#include <string>
#include <utility>

#include "ash/public/cpp/clipboard_image_model_factory.h"
#include "ash/shell.h"
#include "ash/wm/window_pin_util.h"
#include "ash/wm/window_state.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ref.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/task/sequenced_task_runner.h"
#include "base/unguessable_token.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "content/public/test/browser_test.h"
#include "ui/aura/window.h"
#include "ui/base/base_window.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/clipboard_data.h"
#include "ui/base/clipboard/clipboard_monitor.h"
#include "ui/base/clipboard/clipboard_non_backed.h"
#include "ui/base/clipboard/clipboard_observer.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/models/image_model.h"
#include "ui/gfx/geometry/size.h"

namespace ash {
namespace {

class ClipboardMarkupWaiter : public ui::ClipboardObserver {
 public:
  ClipboardMarkupWaiter(ui::ClipboardNonBacked& clipboard,
                        std::string expected_markup)
      : clipboard_(clipboard), expected_markup_(std::move(expected_markup)) {
    observation_.Observe(ui::ClipboardMonitor::GetInstance());
  }

  void Wait() {
    if (Matches()) {
      return;
    }
    run_loop_.Run();
  }

  // ui::ClipboardObserver:
  void OnClipboardDataChanged() override {
    if (Matches()) {
      run_loop_.Quit();
    }
  }

 private:
  bool Matches() const {
    const ui::ClipboardData* data = clipboard_->GetClipboardData(nullptr);
    return data && data->markup_data() == expected_markup_;
  }

  const raw_ref<ui::ClipboardNonBacked> clipboard_;
  std::string expected_markup_;
  base::RunLoop run_loop_;
  base::ScopedObservation<ui::ClipboardMonitor, ui::ClipboardObserver>
      observation_{this};
};

}  // namespace

using ChromeShellDelegateBrowserTest = InProcessBrowserTest;

IN_PROC_BROWSER_TEST_F(ChromeShellDelegateBrowserTest,
                       LockedFullscreenClearsClipboard) {
  // 1. Write HTML content to the clipboard.
  {
    ui::ScopedClipboardWriter scw(ui::ClipboardBuffer::kCopyPaste);
    scw.WriteHTML(u"<img>test</img>", "source_url");
  }

  // Verify clipboard has content.
  ui::ClipboardNonBacked* clipboard =
      ui::ClipboardNonBacked::GetForCurrentThread();
  ASSERT_TRUE(clipboard);
  EXPECT_NE(nullptr, clipboard->GetClipboardData(nullptr));

  // 2. Start a rendering request in ClipboardImageModelFactory.
  ClipboardImageModelFactory* factory = ClipboardImageModelFactory::Get();
  ASSERT_TRUE(factory);
  factory->Activate();
  base::UnguessableToken token = base::UnguessableToken::Create();
  bool callback_ran = false;
  factory->Render(
      token, "<img>test</img>", gfx::Size(100, 100),
      /*data_src=*/std::nullopt,
      base::BindOnce([](bool* ran, ui::ImageModel model) { *ran = true; },
                     &callback_ran));

  // 3. Transition to Locked Fullscreen (Pin window).
  aura::Window* window = GlobalBrowserCollection::GetInstance()
                             ->GetLastActiveBrowser()
                             ->GetWindow()
                             ->GetNativeWindow();
  WindowState* window_state = WindowState::Get(window);
  ASSERT_TRUE(window_state);
  PinWindow(window, /*trusted=*/true);
  EXPECT_TRUE(window_state->IsPinned());
  // Transitioning to trusted pinned triggers ToggleTrustedPinned on the
  // WindowStateDelegate, which handles environment setup.

  // Pump active tasks just past the 250ms rendering debounce timer.
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, run_loop.QuitClosure(), base::Milliseconds(300));
  run_loop.Run();

  // 4. Verify that the render was cancelled and clipboard wiped.
  EXPECT_FALSE(callback_ran)
      << "In-flight render was not cancelled on lockdown!";
  EXPECT_EQ(nullptr, clipboard->GetClipboardData(nullptr));
}

IN_PROC_BROWSER_TEST_F(ChromeShellDelegateBrowserTest,
                       LockedFullscreenExitClearsClipboard) {
  aura::Window* window = GlobalBrowserCollection::GetInstance()
                             ->GetLastActiveBrowser()
                             ->GetWindow()
                             ->GetNativeWindow();
  WindowState* window_state = WindowState::Get(window);
  ASSERT_TRUE(window_state);
  PinWindow(window, /*trusted=*/true);
  ASSERT_TRUE(window_state->IsPinned());

  {
    ui::ScopedClipboardWriter scw(ui::ClipboardBuffer::kCopyPaste);
    scw.WriteHTML(u"<img>test</img>", "source_url");
  }

  ui::ClipboardNonBacked* clipboard =
      ui::ClipboardNonBacked::GetForCurrentThread();
  ASSERT_TRUE(clipboard);
  ASSERT_NE(nullptr, clipboard->GetClipboardData(nullptr));

  ClipboardImageModelFactory* factory = ClipboardImageModelFactory::Get();
  ASSERT_TRUE(factory);
  bool callback_ran = false;
  bool callback_destroyed = false;
  // Cancel any remaining requests before the local flags leave scope.
  base::ScopedClosureRunner cancel_on_exit(
      base::BindOnce(&ClipboardImageModelFactory::CancelAllRequests,
                     base::Unretained(factory)));
  factory->Activate();
  factory->Render(
      base::UnguessableToken::Create(), "<img>test</img>", gfx::Size(100, 100),
      /*data_src=*/std::nullopt,
      base::BindOnce([](bool* ran, base::ScopedClosureRunner on_destroy,
                        ui::ImageModel model) { *ran = true; },
                     &callback_ran,
                     base::ScopedClosureRunner(base::BindOnce(
                         [](bool* destroyed) { *destroyed = true; },
                         &callback_destroyed))));

  UnpinWindow(window);
  EXPECT_FALSE(window_state->IsPinned());

  // Cancellation happens synchronously before `Clear()` on exit.
  EXPECT_TRUE(callback_destroyed);
  EXPECT_FALSE(callback_ran);
  EXPECT_EQ(nullptr, clipboard->GetClipboardData(nullptr));
}

IN_PROC_BROWSER_TEST_F(ChromeShellDelegateBrowserTest,
                       LockedFullscreenExitCancelsBeforeClearingClipboard) {
  aura::Window* window = GlobalBrowserCollection::GetInstance()
                             ->GetLastActiveBrowser()
                             ->GetWindow()
                             ->GetNativeWindow();
  WindowState* window_state = WindowState::Get(window);
  ASSERT_TRUE(window_state);
  PinWindow(window, /*trusted=*/true);
  ASSERT_TRUE(window_state->IsPinned());

  // Seed clipboard with content distinct from the render markup so
  // `ScopedClipboardModifier` saves and would later restore it on teardown.
  {
    ui::ScopedClipboardWriter scw(ui::ClipboardBuffer::kCopyPaste);
    scw.WriteText(u"locked-session-text");
  }

  ui::ClipboardNonBacked* clipboard =
      ui::ClipboardNonBacked::GetForCurrentThread();
  ASSERT_TRUE(clipboard);
  ASSERT_NE(nullptr, clipboard->GetClipboardData(nullptr));

  ClipboardImageModelFactory* factory = ClipboardImageModelFactory::Get();
  ASSERT_TRUE(factory);
  bool callback_ran = false;
  bool callback_destroyed = false;
  base::ScopedClosureRunner cancel_on_exit(
      base::BindOnce(&ClipboardImageModelFactory::CancelAllRequests,
                     base::Unretained(factory)));

  constexpr char kRenderMarkup[] = "<b>preview</b>";
  ClipboardMarkupWaiter waiter(*clipboard, kRenderMarkup);
  factory->Activate();
  factory->Render(
      base::UnguessableToken::Create(), kRenderMarkup, gfx::Size(100, 100),
      /*data_src=*/std::nullopt,
      base::BindOnce([](bool* ran, base::ScopedClosureRunner on_destroy,
                        ui::ImageModel model) { *ran = true; },
                     &callback_ran,
                     base::ScopedClosureRunner(base::BindOnce(
                         [](bool* destroyed) { *destroyed = true; },
                         &callback_destroyed))));

  // Wait until `ScopedClipboardModifier` temporarily replaces the clipboard
  // with `kRenderMarkup`.
  waiter.Wait();

  UnpinWindow(window);
  EXPECT_FALSE(window_state->IsPinned());

  // Because `CancelAllRequests()` runs before `Clear()`, destroying the
  // modifier restores the previous data before it is wiped.
  EXPECT_TRUE(callback_destroyed);
  EXPECT_FALSE(callback_ran);
  EXPECT_EQ(nullptr, clipboard->GetClipboardData(nullptr));
}

}  // namespace ash
