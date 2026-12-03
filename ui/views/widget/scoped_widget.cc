// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/widget/scoped_widget.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "ui/views/widget/widget.h"

namespace views {

ScopedWidget::ScopedWidget() = default;

ScopedWidget::ScopedWidget(std::unique_ptr<Widget> widget,
                           OnCloseCallback on_close)
    : widget_(std::move(widget)), on_close_(std::move(on_close)) {
  CHECK(widget_);
  CHECK_EQ(widget_->ownership(), Widget::InitParams::CLIENT_OWNS_WIDGET)
      << "ScopedWidget requires CLIENT_OWNS_WIDGET ownership.";

  BindCloseCallback();
}

ScopedWidget::ScopedWidget(ScopedWidget&& other) noexcept {
  *this = std::move(other);
}

ScopedWidget& ScopedWidget::operator=(ScopedWidget&& other) noexcept {
  if (this == &other) {
    return *this;
  }

  DestroyWidget();
  other.weak_ptr_factory_.InvalidateWeakPtrs();

  widget_ = std::move(other.widget_);
  on_close_ = std::move(other.on_close_);

  BindCloseCallback();
  return *this;
}

ScopedWidget::~ScopedWidget() {
  DestroyWidget();
}

// static
ScopedWidget ScopedWidget::AdoptWithUnownedDelegate(
    AdoptPassKey,
    std::unique_ptr<Widget> widget,
    OnCloseCallback on_close) {
  return widget ? ScopedWidget(std::move(widget), std::move(on_close))
                : ScopedWidget();
}

void ScopedWidget::BindCloseCallback() {
  if (widget_) {
    widget_->MakeCloseSynchronous(base::BindOnce(
        &ScopedWidget::OnCloseRequested, weak_ptr_factory_.GetWeakPtr()));
  }
}

void ScopedWidget::OnCloseRequested(Widget::ClosedReason reason) {
  auto weak_self = weak_ptr_factory_.GetWeakPtr();

  if (on_close_) {
    auto on_close = std::move(on_close_);
    std::move(on_close).Run(reason);

    if (!weak_self) {
      return;
    }
  }

  DestroyWidget();
}

void ScopedWidget::DestroyWidget() {
  on_close_.Reset();
  weak_ptr_factory_.InvalidateWeakPtrs();

  // Move out first so observer teardown cannot re-enter `~Widget`.
  auto widget = std::move(widget_);
  widget.reset();
}

}  // namespace views
