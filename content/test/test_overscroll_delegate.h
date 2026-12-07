// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_TEST_TEST_OVERSCROLL_DELEGATE_H_
#define CONTENT_TEST_TEST_OVERSCROLL_DELEGATE_H_

#include <optional>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "content/browser/renderer_host/overscroll_controller.h"
#include "content/browser/renderer_host/overscroll_controller_delegate.h"
#include "ui/gfx/geometry/size.h"

namespace content {

class TestOverscrollDelegate : public OverscrollControllerDelegate {
 public:
  explicit TestOverscrollDelegate(const gfx::Size& display_size);

  TestOverscrollDelegate(const TestOverscrollDelegate&) = delete;
  TestOverscrollDelegate& operator=(const TestOverscrollDelegate&) = delete;

  ~TestOverscrollDelegate() override;

  void set_delta_cap(float delta_cap) { delta_cap_ = delta_cap; }

  void set_delete_controller_on_complete(bool delete_controller) {
    delete_controller_on_complete_ = delete_controller;
  }

  void set_on_complete_callback(base::OnceClosure callback) {
    on_complete_callback_ = std::move(callback);
  }

  void set_on_mode_change_callback(base::OnceClosure callback) {
    on_mode_change_callback_ = std::move(callback);
  }

  OverscrollMode current_mode() const { return current_mode_; }
  OverscrollMode completed_mode() const { return completed_mode_; }
  const std::vector<OverscrollMode>& historical_modes() const {
    return historical_modes_;
  }
  float delta_x() const { return delta_x_; }

  void Reset();

 private:
  // Overridden from OverscrollControllerDelegate:
  gfx::Size GetDisplaySize() const override;
  bool OnOverscrollUpdate(float delta_x) override;
  void OnOverscrollComplete(OverscrollMode overscroll_mode) override;
  void OnOverscrollModeChange(OverscrollMode old_mode,
                              OverscrollMode new_mode,
                              OverscrollSource source,
                              cc::OverscrollBehavior behavior) override;
  std::optional<float> GetMaxOverscrollDelta() const override;

  gfx::Size display_size_;

  std::optional<float> delta_cap_;
  OverscrollMode current_mode_;
  OverscrollMode completed_mode_;
  std::vector<OverscrollMode> historical_modes_;

  float delta_x_;

  bool delete_controller_on_complete_ = false;
  base::OnceClosure on_complete_callback_;
  base::OnceClosure on_mode_change_callback_;
};

}  // namespace content

#endif  // CONTENT_TEST_TEST_OVERSCROLL_DELEGATE_H_
