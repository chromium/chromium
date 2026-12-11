// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/omnibox/omnibox_everywhere/desktop_windows/desktop_window_service.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/desktop_windows/desktop_window_provider.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"

namespace omnibox_everywhere {

namespace {

int64_t GetDisplayId(const gfx::Rect& bounds) {
  display::Screen* screen = display::Screen::Get();
  return screen ? screen->GetDisplayMatching(bounds).id()
                : display::kInvalidDisplayId;
}

void OnListedWindows(DesktopWindowService::SnapshotCallback callback,
                     DesktopWindowSnapshot snapshot) {
  for (WindowInfo& window : snapshot.windows) {
    window.bounds = desktop_window_provider::ToScreenDips(window.bounds);
    window.display_id = GetDisplayId(window.bounds);
  }
  std::move(callback).Run(std::move(snapshot));
}

void OnCurrentWindow(DesktopWindowService::CurrentWindowCallback callback,
                     base::expected<CurrentWindow, WindowUnavailable> result) {
  if (result.has_value()) {
    result->bounds = desktop_window_provider::ToScreenDips(result->bounds);
    result->display_id = GetDisplayId(result->bounds);
  }
  std::move(callback).Run(std::move(result));
}

}  // namespace

DesktopWindowSnapshot::DesktopWindowSnapshot() = default;
DesktopWindowSnapshot::DesktopWindowSnapshot(DesktopWindowSnapshot&&) = default;
DesktopWindowSnapshot& DesktopWindowSnapshot::operator=(
    DesktopWindowSnapshot&&) = default;
DesktopWindowSnapshot::~DesktopWindowSnapshot() = default;

DesktopWindowService::DesktopWindowService()
    : task_runner_(base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::USER_VISIBLE})) {}

DesktopWindowService::~DesktopWindowService() = default;

void DesktopWindowService::GetSnapshot(SnapshotCallback callback) {
  task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&desktop_window_provider::ListWindows),
      base::BindOnce(&OnListedWindows, std::move(callback)));
}

void DesktopWindowService::GetCurrentWindow(WindowId id,
                                            CurrentWindowCallback callback) {
  task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&desktop_window_provider::GetCurrentWindow, id),
      base::BindOnce(&OnCurrentWindow, std::move(callback)));
}

}  // namespace omnibox_everywhere
