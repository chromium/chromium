// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/omnibox/omnibox_everywhere/desktop_windows/window_chips.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/numerics/safe_conversions.h"
#include "content/public/browser/desktop_media_id.h"

namespace omnibox_everywhere {

WindowChips::WindowChips(DesktopWindowService& service) : service_(service) {}

WindowChips::~WindowChips() = default;

void WindowChips::GetChips(GetChipsCallback callback) {
  service_->GetSnapshot(base::BindOnce(&WindowChips::OnSnapshot,
                                       weak_factory_.GetWeakPtr(),
                                       std::move(callback)));
}

std::optional<WindowId> WindowChips::GetWindowId(uint32_t chip_id) const {
  if (chip_id < first_chip_id_ ||
      chip_id - first_chip_id_ >= chip_window_ids_.size()) {
    return std::nullopt;
  }
  return chip_window_ids_[chip_id - first_chip_id_];
}

void WindowChips::AddChipContext(WindowId window,
                                 CaptureCallback capture,
                                 CaptureDoneCallback done) {
  service_->GetCurrentWindow(
      window,
      base::BindOnce(&WindowChips::OnCurrentWindow, weak_factory_.GetWeakPtr(),
                     std::move(capture), std::move(done)));
}

void WindowChips::OnSnapshot(GetChipsCallback callback,
                             DesktopWindowSnapshot snapshot) {
  first_chip_id_ += base::checked_cast<uint32_t>(chip_window_ids_.size());
  chip_window_ids_.clear();
  std::vector<Chip> chips;
  for (auto& window : snapshot.windows) {
    if (window.is_chrome || !window.title || window.title->empty()) {
      continue;
    }
    chips.push_back({.id = first_chip_id_ + base::checked_cast<uint32_t>(
                                                chip_window_ids_.size()),
                     .title = std::move(*window.title)});
    chip_window_ids_.push_back(window.id);
  }
  std::move(callback).Run(std::move(chips));
}

void WindowChips::OnCurrentWindow(
    CaptureCallback capture,
    CaptureDoneCallback done,
    base::expected<CurrentWindow, WindowUnavailable> window) {
  if (!window.has_value()) {
    std::move(done).Run(std::nullopt);
    return;
  }
  std::move(capture).Run(window->media_id, std::move(done));
}

}  // namespace omnibox_everywhere
