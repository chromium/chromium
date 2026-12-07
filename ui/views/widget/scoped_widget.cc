// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/widget/scoped_widget.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/task/single_thread_task_runner.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"

namespace views {

namespace {

void ScheduleDelegateDeletion(std::unique_ptr<WidgetDelegate> delegate) {
  if (!delegate) {
    return;
  }

  base::SingleThreadTaskRunner::GetCurrentDefault()->DeleteSoon(
      FROM_HERE, std::move(delegate));
}

struct DeferredTeardown {
  std::unique_ptr<WidgetDelegate> owned_delegate;
  std::unique_ptr<Widget> widget;
};

}  // namespace

ScopedWidget::ScopedWidget() = default;

ScopedWidget::ScopedWidget(std::unique_ptr<Widget> widget,
                           std::unique_ptr<WidgetDelegate> owned_delegate,
                           OnCloseCallback on_close)
    : owned_delegate_(std::move(owned_delegate)),
      widget_(std::move(widget)),
      on_close_(std::move(on_close)) {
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

  DestroyWidgetAndScheduleDelegate();
  other.weak_ptr_factory_.InvalidateWeakPtrs();
  other.in_close_callback_ = false;

  owned_delegate_ = std::move(other.owned_delegate_);
  widget_ = std::move(other.widget_);
  on_close_ = std::move(other.on_close_);
  pending_close_reason_ =
      std::exchange(other.pending_close_reason_, std::nullopt);

  BindCloseCallback();

  if (pending_close_reason_.has_value()) {
    PostCloseTask(*pending_close_reason_);
  }

  return *this;
}

ScopedWidget::~ScopedWidget() {
  DestroyWidgetAndScheduleDelegate();
}

// static
ScopedWidget ScopedWidget::Create(Widget::InitParams params,
                                  std::unique_ptr<WidgetDelegate> delegate,
                                  OnCloseCallback on_close) {
  CHECK(!params.delegate) << "Pass the delegate via the `delegate` parameter.";

  if (delegate) {
    CHECK(!delegate->owned_by_widget())
        << "WidgetDelegate is already owned by the Widget.";

    if (delegate->AsView(WidgetDelegate::AsViewPassKey())) {
      // The widget's View tree takes ownership of View-derived delegates.
      return CreateWithUnownedDelegate(std::move(params), delegate.release(),
                                       std::move(on_close));
    }

    params.delegate = delegate.get();
  }

  params.ownership = Widget::InitParams::CLIENT_OWNS_WIDGET;
  auto widget = std::make_unique<Widget>(std::move(params));

  return Adopt(AdoptPassKey(), std::move(widget), std::move(delegate),
               std::move(on_close));
}

// static
ScopedWidget ScopedWidget::CreateWithUnownedDelegate(Widget::InitParams params,
                                                     WidgetDelegate* delegate,
                                                     OnCloseCallback on_close) {
  CHECK(!params.delegate) << "Pass the delegate via the `delegate` parameter.";

  params.delegate = delegate;
  params.ownership = Widget::InitParams::CLIENT_OWNS_WIDGET;
  auto widget = std::make_unique<Widget>(std::move(params));

  return AdoptWithUnownedDelegate(AdoptPassKey(), std::move(widget),
                                  std::move(on_close));
}

// static
ScopedWidget ScopedWidget::Adopt(AdoptPassKey,
                                 std::unique_ptr<Widget> widget,
                                 std::unique_ptr<WidgetDelegate> owned_delegate,
                                 OnCloseCallback on_close) {
  if (!widget) {
    CHECK(!owned_delegate)
        << "Cannot transfer delegate ownership for a null Widget.";
    return ScopedWidget();
  }

  if (owned_delegate) {
    CHECK(!owned_delegate->owned_by_widget())
        << "WidgetDelegate is already owned by the Widget.";
    CHECK(!owned_delegate->AsView(WidgetDelegate::AsViewPassKey()))
        << "View-derived WidgetDelegate must use AdoptWithUnownedDelegate().";
    CHECK_EQ(widget->widget_delegate(), owned_delegate.get())
        << "Owned delegate must be attached to this Widget.";
  }

  return ScopedWidget(std::move(widget), std::move(owned_delegate),
                      std::move(on_close));
}

// static
ScopedWidget ScopedWidget::AdoptWithUnownedDelegate(
    AdoptPassKey,
    std::unique_ptr<Widget> widget,
    OnCloseCallback on_close) {
  return Adopt(AdoptPassKey(), std::move(widget), /*owned_delegate=*/nullptr,
               std::move(on_close));
}

// static
void ScopedWidget::ShowSelfOwned(Widget::InitParams params,
                                 std::unique_ptr<WidgetDelegate> delegate,
                                 OnCloseCallback on_close) {
  ScopedWidget widget =
      Create(std::move(params), std::move(delegate), std::move(on_close));
  base::WeakPtr<Widget> weak_widget = widget->GetWeakPtr();
  OwnSelfUntilClosed(std::move(widget));

  if (weak_widget && !weak_widget->IsClosed()) {
    weak_widget->Show();
  }
}

// static
void ScopedWidget::OwnSelfUntilClosed(ScopedWidget widget) {
  if (!widget) {
    return;
  }

  auto owned = std::make_unique<ScopedWidget>(std::move(widget));
  OnCloseCallback existing_on_close = std::move(owned->on_close_);
  ScopedWidget* raw = owned.get();
  OnCloseCallback close_self = base::BindOnce(
      [](std::unique_ptr<ScopedWidget> self, OnCloseCallback callback,
         Widget::ClosedReason reason) {
        if (callback) {
          std::move(callback).Run(reason);
        }

        self->Close(reason, /*call_callback=*/false);
      },
      std::move(owned), std::move(existing_on_close));

  // If the widget is already closed, `OnNativeWidgetDestroyed` will not fire
  // again, so tear it down now instead of retaining a self-owning callback.
  if ((*raw)->IsClosed()) {
    std::move(close_self).Run((*raw)->closed_reason());
    return;
  }

  raw->on_close_ = std::move(close_self);
}

void ScopedWidget::Close(Widget::ClosedReason reason, bool call_callback) {
  if (!widget_) {
    return;
  }

  if (!call_callback) {
    on_close_.Reset();
    in_close_callback_ = false;
    pending_close_reason_.reset();
    weak_ptr_factory_.InvalidateWeakPtrs();

    DeferredTeardown teardown{std::move(owned_delegate_), std::move(widget_)};

    const Widget::ClosedReason effective_reason =
        reason != Widget::ClosedReason::kUnspecified
            ? reason
            : teardown.widget->closed_reason();
    teardown.widget->CloseWithReason(effective_reason);

    base::SingleThreadTaskRunner::GetCurrentDefault()->PostNonNestableTask(
        FROM_HERE,
        base::BindOnce(
            [](DeferredTeardown pending) {
              pending.widget.reset();
              ScheduleDelegateDeletion(std::move(pending.owned_delegate));
            },
            std::move(teardown)));
    return;
  }

  if (in_close_callback_ || pending_close_reason_.has_value()) {
    return;
  }

  pending_close_reason_ = reason;
  PostCloseTask(reason);
}

void ScopedWidget::BindCloseCallback() {
  if (widget_) {
    widget_->MakeCloseSynchronous(base::BindOnce(
        &ScopedWidget::OnCloseRequested, weak_ptr_factory_.GetWeakPtr()));
  }
}

void ScopedWidget::PostCloseTask(Widget::ClosedReason reason) {
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostNonNestableTask(
      FROM_HERE, base::BindOnce(&ScopedWidget::ExecuteDeferredClose,
                                weak_ptr_factory_.GetWeakPtr(), reason));
}

void ScopedWidget::ExecuteDeferredClose(Widget::ClosedReason reason) {
  pending_close_reason_.reset();

  if (!widget_) {
    return;
  }

  widget_->CloseWithReason(reason);
}

void ScopedWidget::OnCloseRequested(Widget::ClosedReason reason) {
  pending_close_reason_.reset();
  auto weak_self = weak_ptr_factory_.GetWeakPtr();

  if (on_close_) {
    in_close_callback_ = true;
    auto on_close = std::move(on_close_);
    std::move(on_close).Run(reason);

    if (!weak_self) {
      return;
    }

    in_close_callback_ = false;
  }

  DestroyWidgetAndScheduleDelegate();
}

void ScopedWidget::DestroyWidgetAndScheduleDelegate() {
  on_close_.Reset();
  in_close_callback_ = false;
  pending_close_reason_.reset();
  weak_ptr_factory_.InvalidateWeakPtrs();

  // Move out first so observer teardown cannot re-enter `~Widget`.
  auto widget = std::move(widget_);
  auto owned_delegate = std::move(owned_delegate_);
  widget.reset();

  ScheduleDelegateDeletion(std::move(owned_delegate));
}

}  // namespace views
