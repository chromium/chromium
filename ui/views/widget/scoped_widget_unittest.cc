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
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"

namespace views {
namespace {

using ::testing::ElementsAre;

void FlushCurrentTaskRunner() {
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostNonNestableTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

template <typename T>
concept CanAdopt = requires(ScopedWidget::AdoptPassKey k,
                            std::unique_ptr<Widget> w,
                            std::unique_ptr<T> d) {
  ScopedWidget::Adopt(k, std::move(w), std::move(d));
};
static_assert(CanAdopt<WidgetDelegate> && !CanAdopt<WidgetDelegateView>);

class FakeWidgetDelegateView : public WidgetDelegate, public View {
 public:
  explicit FakeWidgetDelegateView(int* destroyed_count)
      : destroyed_count_(destroyed_count) {}

  ~FakeWidgetDelegateView() override { ++(*destroyed_count_); }

  Widget* GetWidget() override { return View::GetWidget(); }
  const Widget* GetWidget() const override { return View::GetWidget(); }
  View* GetContentsView() override { return this; }
  const View* AsView(AsViewPassKey) const override { return this; }

 private:
  raw_ptr<int> destroyed_count_;
};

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

struct RecordingOwner {
  raw_ptr<std::vector<std::string>> events;
  ScopedWidget widget;

  ~RecordingOwner() { events->push_back("owner_destroyed"); }
};

class SelfOwnedController : public WidgetDelegate {
 public:
  SelfOwnedController(Widget::InitParams params,
                      std::unique_ptr<SelfOwnedController>* slot,
                      bool* destroyed)
      : destroyed_(destroyed) {
    widget_ = ScopedWidget::CreateWithUnownedDelegate(
        std::move(params), this,
        base::BindLambdaForTesting(
            [slot](Widget::ClosedReason) { slot->reset(); }));
  }

  ~SelfOwnedController() override { *destroyed_ = true; }

  Widget* widget() { return widget_.get(); }

 private:
  raw_ptr<bool> destroyed_;
  ScopedWidget widget_;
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

TEST_F(ScopedWidgetTest, CreateForcesClientOwnsWidgetAndReapsWithoutCallback) {
  base::RunLoop run_loop;
  auto delegate =
      std::make_unique<TrackingWidgetDelegate>(run_loop.QuitClosure());
  base::WeakPtr<TrackingWidgetDelegate> weak_delegate = delegate->GetWeakPtr();
  Widget::InitParams params =
      CreateParams(Widget::InitParams::NATIVE_WIDGET_OWNS_WIDGET,
                   Widget::InitParams::TYPE_WINDOW);
  ScopedWidget widget =
      ScopedWidget::Create(std::move(params), std::move(delegate));
  ASSERT_TRUE(widget);
  EXPECT_EQ(widget->ownership(), Widget::InitParams::CLIENT_OWNS_WIDGET);
  base::WeakPtr<Widget> weak_widget = widget->GetWeakPtr();

  widget->CloseWithReason(Widget::ClosedReason::kEscKeyPressed);
  EXPECT_FALSE(widget);
  EXPECT_FALSE(weak_widget);
  EXPECT_TRUE(weak_delegate);

  run_loop.Run();
  EXPECT_FALSE(weak_delegate);
}

TEST_F(ScopedWidgetTest, CreateWithNullDelegateUsesDefaultDelegate) {
  std::optional<Widget::ClosedReason> reason;
  ScopedWidget widget = ScopedWidget::Create(
      CreateWindowParams(), nullptr,
      base::BindLambdaForTesting([&](Widget::ClosedReason r) { reason = r; }));
  ASSERT_TRUE(widget);
  EXPECT_NE(widget->widget_delegate(), nullptr);

  widget->CloseWithReason(Widget::ClosedReason::kCloseButtonClicked);
  EXPECT_EQ(reason, Widget::ClosedReason::kCloseButtonClicked);
  EXPECT_FALSE(widget);
}

TEST_F(ScopedWidgetTest, CreateWithViewDerivedDelegateTransfersToViewTree) {
  int destroyed_count = 0;
  std::optional<Widget::ClosedReason> reason;
  ScopedWidget widget = ScopedWidget::Create(
      CreateWindowParams(),
      std::make_unique<FakeWidgetDelegateView>(&destroyed_count),
      base::BindLambdaForTesting([&](Widget::ClosedReason r) { reason = r; }));
  ASSERT_TRUE(widget);

  widget->CloseWithReason(Widget::ClosedReason::kEscKeyPressed);
  EXPECT_EQ(reason, Widget::ClosedReason::kEscKeyPressed);
  EXPECT_FALSE(widget);
  EXPECT_EQ(destroyed_count, 1);
}

TEST_F(ScopedWidgetTest, OnCloseReentrantlyDestroysOwnerSafely) {
  std::vector<std::string> events;
  base::RunLoop run_loop;
  auto owner = std::make_unique<RecordingOwner>();
  owner->events = &events;
  base::WeakPtr<Widget> weak_widget;
  owner->widget = ScopedWidget::Create(
      CreateWindowParams(),
      std::make_unique<TrackingWidgetDelegate>(run_loop.QuitClosure(), &events),
      base::BindLambdaForTesting([&](Widget::ClosedReason) {
        events.push_back("on_close_start");
        owner.reset();
        EXPECT_FALSE(weak_widget);
        events.push_back("on_close_end");
      }));
  weak_widget = owner->widget->GetWeakPtr();

  owner->widget->CloseWithReason(Widget::ClosedReason::kEscKeyPressed);
  EXPECT_EQ(owner, nullptr);

  run_loop.Run();
  EXPECT_THAT(events, ElementsAre("on_close_start", "owner_destroyed",
                                  "on_close_end", "delegate_destroyed"));
}

TEST_F(ScopedWidgetTest, CreateWithUnownedDelegateSelfDestructingOwner) {
  bool destroyed = false;
  std::unique_ptr<SelfOwnedController> controller;
  controller = std::make_unique<SelfOwnedController>(CreateWindowParams(),
                                                     &controller, &destroyed);
  base::WeakPtr<Widget> weak_widget = controller->widget()->GetWeakPtr();

  controller->widget()->CloseWithReason(Widget::ClosedReason::kEscKeyPressed);
  EXPECT_EQ(controller, nullptr);
  EXPECT_TRUE(destroyed);
  EXPECT_FALSE(weak_widget);
}

TEST_F(ScopedWidgetTest, CloseNowInvokesOnCloseAndReapsWidgetAndDelegate) {
  bool on_close_called = false;
  base::RunLoop run_loop;
  auto delegate =
      std::make_unique<TrackingWidgetDelegate>(run_loop.QuitClosure());
  base::WeakPtr<TrackingWidgetDelegate> weak_delegate = delegate->GetWeakPtr();
  Widget::InitParams params = CreateWindowParams();
  params.delegate = delegate.get();
  ScopedWidget widget = ScopedWidget::Adopt(
      AdoptPassKey(), std::make_unique<Widget>(std::move(params)),
      std::move(delegate),
      base::BindLambdaForTesting(
          [&](Widget::ClosedReason) { on_close_called = true; }));
  base::WeakPtr<Widget> weak_widget = widget->GetWeakPtr();

  widget->CloseNow();
  EXPECT_TRUE(on_close_called);
  EXPECT_FALSE(widget);
  EXPECT_FALSE(weak_widget);
  EXPECT_TRUE(weak_delegate);

  run_loop.Run();
  EXPECT_FALSE(weak_delegate);
}

TEST_F(ScopedWidgetTest, CloseIsAsynchronous) {
  ScopedWidget empty;
  empty.Close();
  empty.Close(Widget::ClosedReason::kEscKeyPressed);

  std::optional<Widget::ClosedReason> received_reason;
  base::RunLoop run_loop;
  auto delegate =
      std::make_unique<TrackingWidgetDelegate>(run_loop.QuitClosure());
  base::WeakPtr<TrackingWidgetDelegate> weak_delegate = delegate->GetWeakPtr();
  base::WeakPtr<Widget> weak_widget;
  ScopedWidget widget = ScopedWidget::Create(
      CreateWindowParams(), std::move(delegate),
      base::BindLambdaForTesting([&](Widget::ClosedReason reason) {
        EXPECT_TRUE(weak_widget);
        received_reason = reason;
      }));
  weak_widget = widget->GetWeakPtr();

  widget.Close(Widget::ClosedReason::kAcceptButtonClicked);
  widget.Close(Widget::ClosedReason::kCancelButtonClicked);
  EXPECT_TRUE(widget);
  EXPECT_TRUE(weak_widget);
  EXPECT_TRUE(weak_delegate);
  EXPECT_FALSE(received_reason.has_value());

  run_loop.Run();
  EXPECT_FALSE(widget);
  EXPECT_FALSE(weak_widget);
  EXPECT_FALSE(weak_delegate);
  EXPECT_EQ(received_reason, Widget::ClosedReason::kAcceptButtonClicked);
}

TEST_F(ScopedWidgetTest, CloseDoesNotRunInNestedRunLoop) {
  base::RunLoop closed_loop;
  ScopedWidget widget = ScopedWidget::Create(
      CreateWindowParams(), nullptr,
      base::BindLambdaForTesting(
          [&](Widget::ClosedReason) { closed_loop.Quit(); }));
  bool nested_ran = false;

  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        widget.Close();

        base::RunLoop nested(base::RunLoop::Type::kNestableTasksAllowed);
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, base::BindLambdaForTesting([&]() {
              nested_ran = true;
              EXPECT_TRUE(widget);
              nested.Quit();
            }));
        nested.Run();
      }));

  closed_loop.Run();
  EXPECT_TRUE(nested_ran);
  EXPECT_FALSE(widget);
}

TEST_F(ScopedWidgetTest, OwnerDestructionCancelsPendingAsyncClose) {
  bool on_close_called = false;
  {
    ScopedWidget widget = ScopedWidget::Create(
        CreateWindowParams(), nullptr,
        base::BindLambdaForTesting(
            [&](Widget::ClosedReason) { on_close_called = true; }));
    widget.Close();
    EXPECT_TRUE(widget);
  }

  FlushCurrentTaskRunner();
  EXPECT_FALSE(on_close_called);
}

TEST_F(ScopedWidgetTest, WidgetSideCloseCancelsPendingAsyncClose) {
  int close_count = 0;
  std::optional<Widget::ClosedReason> received_reason;
  ScopedWidget widget = ScopedWidget::Create(
      CreateWindowParams(), nullptr,
      base::BindLambdaForTesting([&](Widget::ClosedReason reason) {
        ++close_count;
        received_reason = reason;
      }));

  widget.Close(Widget::ClosedReason::kUnspecified);
  widget->CloseWithReason(Widget::ClosedReason::kEscKeyPressed);
  EXPECT_FALSE(widget);

  FlushCurrentTaskRunner();
  EXPECT_EQ(close_count, 1);
  EXPECT_EQ(received_reason, Widget::ClosedReason::kEscKeyPressed);
}

}  // namespace views
