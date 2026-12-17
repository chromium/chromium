// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_DESKTOP_WINDOWS_WINDOW_CHIPS_H_
#define CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_DESKTOP_WINDOWS_WINDOW_CHIPS_H_

#include <stdint.h>

#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/types/expected.h"
#include "base/unguessable_token.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/desktop_windows/desktop_window_service.h"
#include "content/public/browser/desktop_media_id.h"

namespace omnibox_everywhere {

// Turns the user's open desktop windows into chips for the Loomnibox page, and
// maps a clicked chip back to its window. Native window ids stay here; callers
// only hand out chip ids.
class WindowChips {
 public:
  enum class AddChipError {
    kWindowClosed,
    kWindowNotVisible,
    kCaptureFailed,
  };

  struct Chip {
    uint32_t id;
    std::u16string title;
  };

  using GetChipsCallback = base::OnceCallback<void(std::vector<Chip>)>;
  // Runs with the attached context token, or std::nullopt if nothing was
  // attached.
  using CaptureDoneCallback =
      base::OnceCallback<void(const std::optional<base::UnguessableToken>&)>;
  // Completion callback for `AddChipContext()`: runs with the attached context
  // token, or why attaching failed.
  using ResultCallback = base::OnceCallback<void(
      base::expected<base::UnguessableToken, AddChipError>)>;
  using CaptureCallback =
      base::OnceCallback<void(const content::DesktopMediaID& window,
                              CaptureDoneCallback done)>;

  explicit WindowChips(DesktopWindowService& service);
  WindowChips(const WindowChips&) = delete;
  WindowChips& operator=(const WindowChips&) = delete;
  ~WindowChips();

  // Lists chips for the windows that are open now. Chip ids are never reused,
  // so ids from earlier calls stop working.
  void GetChips(GetChipsCallback callback);

  // Returns the window behind `chip_id` from the latest `GetChips()`, or
  // std::nullopt if `chip_id` is unknown or stale.
  std::optional<WindowId> GetWindowId(uint32_t chip_id) const;

  // Re-checks `window` and runs `capture` on it. Runs `done` with the attached
  // context token, or an `AddChipError` if the window closed, is not visible,
  // or capture failed. `capture` may drop `done` without running it if it
  // chooses not to start a capture.
  void AddChipContext(WindowId window,
                      CaptureCallback capture,
                      ResultCallback done);

 private:
  void OnSnapshot(GetChipsCallback callback, DesktopWindowSnapshot snapshot);
  void OnCurrentWindow(CaptureCallback capture,
                       ResultCallback done,
                       base::expected<CurrentWindow, WindowUnavailable> window);

  const raw_ref<DesktopWindowService> service_;

  // The windows from the latest `GetChips()`. Chip id `first_chip_id_ + i`
  // maps to `chip_window_ids_[i]`. Ids keep counting up across calls so that a
  // stale chip id can't map to a different window.
  uint32_t first_chip_id_ = 0;
  std::vector<WindowId> chip_window_ids_;
  base::WeakPtrFactory<WindowChips> weak_factory_{this};
};

}  // namespace omnibox_everywhere

#endif  // CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_DESKTOP_WINDOWS_WINDOW_CHIPS_H_
