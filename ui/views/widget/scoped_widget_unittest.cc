// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/widget/scoped_widget.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"

namespace views {
namespace {

template <typename T>
concept CanAdopt = requires(ScopedWidget::AdoptPassKey k,
                            std::unique_ptr<Widget> w,
                            std::unique_ptr<T> d) {
  ScopedWidget::Adopt(k, std::move(w), std::move(d));
};
static_assert(CanAdopt<WidgetDelegate> && !CanAdopt<WidgetDelegateView>);

class TrackingWidgetDelegate : public WidgetDelegate {
 public:
  explicit TrackingWidgetDelegate(
      base::OnceClosure on_destroyed = base::NullCallback(),
      std::vector<std::string>* events = nullptr)
      : on_destroyed_(std::move(on_destroyed)), events_(events) {}

  ~TrackingWidgetDelegate() override {
    if (events_) {
      events_->push_back("delegate_destroyed");
    }

    if (on_destroyed_) {
      std::move(on_destroyed_).Run();
    }
  }

  base::WeakPtr<TrackingWidgetDelegate> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  base::OnceClosure on_destroyed_;
  raw_ptr<std::vector<std::string>> events_;
  base::WeakPtrFactory<TrackingWidgetDelegate> weak_ptr_factory_{this};
};

}  // namespace

class ScopedWidgetTest : public ViewsTestBase {
 protected:
  static ScopedWidget::AdoptPassKey AdoptPassKey() { return {}; }

  Widget::InitParams CreateWindowParams() {
    return CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                        Widget::InitParams::TYPE_WINDOW);
  }
};

TEST_F(ScopedWidgetTest, CoreLifecycleAndAutoReap) {
  std::optional<Widget::ClosedReason> reason;
  ScopedWidget widget = ScopedWidget::AdoptWithUnownedDelegate(
      AdoptPassKey(), CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET),
      base::BindLambdaForTesting([&](Widget::ClosedReason r) { reason = r; }));

  widget->CloseWithReason(Widget::ClosedReason::kCancelButtonClicked);
  EXPECT_EQ(reason, Widget::ClosedReason::kCancelButtonClicked);
  EXPECT_EQ(widget, nullptr);
}

TEST_F(ScopedWidgetTest, AdoptOwnedDelegateDefersDestructionOnCloseAndDtor) {
  base::RunLoop run_loop;
  auto delegate =
      std::make_unique<TrackingWidgetDelegate>(run_loop.QuitClosure());
  base::WeakPtr<TrackingWidgetDelegate> weak_delegate = delegate->GetWeakPtr();
  Widget::InitParams params = CreateWindowParams();
  params.delegate = delegate.get();
  ScopedWidget widget = ScopedWidget::Adopt(
      AdoptPassKey(), std::make_unique<Widget>(std::move(params)),
      std::move(delegate));
  base::WeakPtr<Widget> weak_widget = widget->GetWeakPtr();

  widget->CloseWithReason(Widget::ClosedReason::kEscKeyPressed);
  EXPECT_FALSE(widget);
  EXPECT_FALSE(weak_widget);
  EXPECT_TRUE(weak_delegate);

  run_loop.Run();
  EXPECT_FALSE(weak_delegate);
}

}  // namespace views
