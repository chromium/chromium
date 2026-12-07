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
#include "base/scoped_observation.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/models/dialog_model.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/widget/widget_observer.h"

namespace views {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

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

class DestructionRecordingObserver : public WidgetObserver {
 public:
  DestructionRecordingObserver(Widget* widget, std::vector<std::string>* events)
      : events_(events) {
    observation_.Observe(widget);
  }

  void OnWidgetDestroying(Widget*) override {
    events_->push_back("widget_destroying");
  }

  void OnWidgetDestroyed(Widget*) override {
    observation_.Reset();
    events_->push_back("widget_destroyed");
  }

 private:
  raw_ptr<std::vector<std::string>> events_;
  base::ScopedObservation<Widget, WidgetObserver> observation_{this};
};

class ReentrantObserver : public WidgetObserver {
 public:
  ReentrantObserver(Widget* widget, base::OnceClosure on_destroying)
      : on_destroying_(std::move(on_destroying)) {
    observation_.Observe(widget);
  }

  void OnWidgetDestroying(Widget*) override {
    if (on_destroying_) {
      std::move(on_destroying_).Run();
    }
  }

  void OnWidgetDestroyed(Widget*) override { observation_.Reset(); }

 private:
  base::OnceClosure on_destroying_;
  base::ScopedObservation<Widget, WidgetObserver> observation_{this};
};

class TrackingBubbleDelegate : public BubbleDialogDelegate {
 public:
  TrackingBubbleDelegate(View* anchor_view, base::OnceClosure on_destroyed)
      : BubbleDialogDelegate(anchor_view, BubbleBorder::TOP_LEFT),
        on_destroyed_(std::move(on_destroyed)) {}

  ~TrackingBubbleDelegate() override { std::move(on_destroyed_).Run(); }

 private:
  base::OnceClosure on_destroyed_;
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

TEST_F(ScopedWidgetTest, OwnerDestructionSuppressesOnClose) {
  bool called = false;
  {
    ScopedWidget destroyed =
        ScopedWidget::Create(CreateWindowParams(), nullptr,
                             base::BindLambdaForTesting(
                                 [&](Widget::ClosedReason) { called = true; }));
  }

  EXPECT_FALSE(called);
}

TEST_F(ScopedWidgetTest, MoveRebindsCloseCallbackAndPendingClose) {
  std::optional<Widget::ClosedReason> reason;
  ScopedWidget first = ScopedWidget::Create(
      CreateWindowParams(), nullptr,
      base::BindLambdaForTesting([&](Widget::ClosedReason r) { reason = r; }));
  first.Close(Widget::ClosedReason::kAcceptButtonClicked);

  ScopedWidget second(std::move(first));
  ScopedWidget third;
  third = std::move(second);
  EXPECT_FALSE(first);
  EXPECT_FALSE(second);
  ASSERT_TRUE(third);

  FlushCurrentTaskRunner();
  EXPECT_EQ(reason, Widget::ClosedReason::kAcceptButtonClicked);
  EXPECT_FALSE(third);
}

TEST_F(ScopedWidgetTest,
       CloseWithoutCallbackDefersWidgetThenDelegateDestruction) {
  ScopedWidget empty;
  empty.Close(Widget::ClosedReason::kUnspecified, /*call_callback=*/false);

  std::vector<std::string> events;
  bool on_close_called = false;
  base::RunLoop run_loop;
  ScopedWidget widget = ScopedWidget::Create(
      CreateWindowParams(),
      std::make_unique<TrackingWidgetDelegate>(run_loop.QuitClosure(), &events),
      base::BindLambdaForTesting(
          [&](Widget::ClosedReason) { on_close_called = true; }));
  DestructionRecordingObserver observer(widget.get(), &events);

  widget.Close(Widget::ClosedReason::kCancelButtonClicked,
               /*call_callback=*/false);
  EXPECT_FALSE(widget);
  EXPECT_FALSE(on_close_called);
  EXPECT_THAT(events, IsEmpty());

  run_loop.Run();
  EXPECT_FALSE(on_close_called);
  EXPECT_THAT(events, ElementsAre("widget_destroying", "widget_destroyed",
                                  "delegate_destroyed"));
}

TEST_F(ScopedWidgetTest, OnCloseCanCallCloseWithoutCallbackToDeferTeardown) {
  std::vector<std::string> events;
  base::RunLoop run_loop;
  ScopedWidget widget;
  widget = ScopedWidget::Create(
      CreateWindowParams(),
      std::make_unique<TrackingWidgetDelegate>(run_loop.QuitClosure(), &events),
      base::BindLambdaForTesting([&](Widget::ClosedReason) {
        events.push_back("on_close");
        widget.Close(Widget::ClosedReason::kUnspecified,
                     /*call_callback=*/false);
      }));
  DestructionRecordingObserver observer(widget.get(), &events);

  widget->CloseWithReason(Widget::ClosedReason::kEscKeyPressed);
  EXPECT_FALSE(widget);
  EXPECT_THAT(events, ElementsAre("on_close"));

  run_loop.Run();
  EXPECT_THAT(events, ElementsAre("on_close", "widget_destroying",
                                  "widget_destroyed", "delegate_destroyed"));
}

TEST_F(ScopedWidgetTest, ReentrantDestroyFromWidgetObserverIsSafe) {
  std::vector<std::string> events;
  base::RunLoop run_loop;
  auto widget = std::make_unique<ScopedWidget>(ScopedWidget::Create(
      CreateWindowParams(), std::make_unique<TrackingWidgetDelegate>(
                                run_loop.QuitClosure(), &events)));
  ReentrantObserver observer(
      widget->get(), base::BindLambdaForTesting([&]() {
        events.push_back("observer_destroys_scoped_widget");
        widget.reset();
      }));

  (*widget)->CloseWithReason(Widget::ClosedReason::kEscKeyPressed);
  EXPECT_EQ(widget, nullptr);

  run_loop.Run();
  EXPECT_THAT(events, ElementsAre("observer_destroys_scoped_widget",
                                  "delegate_destroyed"));
}

TEST_F(ScopedWidgetTest, ShowSelfOwnedShowsAndDefersTeardownOnClose) {
  std::vector<std::string> events;
  std::optional<Widget::ClosedReason> received_reason;
  base::RunLoop run_loop;
  auto delegate =
      std::make_unique<TrackingWidgetDelegate>(run_loop.QuitClosure(), &events);
  TrackingWidgetDelegate* raw_delegate = delegate.get();

  ScopedWidget::ShowSelfOwned(
      CreateWindowParams(), std::move(delegate),
      base::BindLambdaForTesting([&](Widget::ClosedReason reason) {
        received_reason = reason;
        events.push_back("on_close");
      }));

  ASSERT_NE(raw_delegate->GetWidget(), nullptr);
  base::WeakPtr<Widget> weak_widget = raw_delegate->GetWidget()->GetWeakPtr();
  EXPECT_TRUE(weak_widget->IsVisible());
  DestructionRecordingObserver observer(weak_widget.get(), &events);

  weak_widget->CloseWithReason(Widget::ClosedReason::kCloseButtonClicked);
  EXPECT_EQ(received_reason, Widget::ClosedReason::kCloseButtonClicked);
  EXPECT_TRUE(weak_widget);
  EXPECT_THAT(events, ElementsAre("on_close"));

  run_loop.Run();
  EXPECT_FALSE(weak_widget);
  EXPECT_THAT(events, ElementsAre("on_close", "widget_destroying",
                                  "widget_destroyed", "delegate_destroyed"));
}

TEST_F(ScopedWidgetTest, ShowSelfOwnedDoesNotShowIfClosedDuringInit) {
  auto delegate = std::make_unique<WidgetDelegate>();
  base::WeakPtr<Widget> weak_widget;
  delegate->RegisterWidgetInitializedCallback(
      base::BindLambdaForTesting([&, raw = delegate.get()]() {
        weak_widget = raw->GetWidget()->GetWeakPtr();
        weak_widget->Close();
      }));

  ScopedWidget::ShowSelfOwned(CreateWindowParams(), std::move(delegate));
  EXPECT_TRUE(weak_widget && !weak_widget->IsVisible());
  FlushCurrentTaskRunner();
  EXPECT_FALSE(weak_widget);
}

TEST_F(ScopedWidgetTest, OwnSelfUntilClosedDoesNotForceShow) {
  std::vector<std::string> events;
  std::optional<Widget::ClosedReason> received_reason;
  base::RunLoop run_loop;
  ScopedWidget widget = ScopedWidget::Create(
      CreateWindowParams(),
      std::make_unique<TrackingWidgetDelegate>(run_loop.QuitClosure(), &events),
      base::BindLambdaForTesting([&](Widget::ClosedReason reason) {
        received_reason = reason;
        events.push_back("on_close");
      }));
  base::WeakPtr<Widget> weak_widget = widget->GetWeakPtr();
  DestructionRecordingObserver observer(weak_widget.get(), &events);

  ScopedWidget::OwnSelfUntilClosed(std::move(widget));

  EXPECT_TRUE(weak_widget);
  EXPECT_FALSE(weak_widget->IsVisible());

  weak_widget->CloseWithReason(Widget::ClosedReason::kEscKeyPressed);
  EXPECT_EQ(received_reason, Widget::ClosedReason::kEscKeyPressed);
  EXPECT_TRUE(weak_widget);

  run_loop.Run();
  EXPECT_FALSE(weak_widget);
  EXPECT_THAT(events, ElementsAre("on_close", "widget_destroying",
                                  "widget_destroyed", "delegate_destroyed"));
}

TEST_F(ScopedWidgetTest, OwnSelfUntilClosedReapsWhenParentDestroyed) {
  ScopedWidget parent = ScopedWidget::Create(CreateWindowParams(), nullptr);
  parent->Show();

  base::RunLoop loop;
  auto delegate = std::make_unique<TrackingWidgetDelegate>(loop.QuitClosure());
  base::WeakPtr<TrackingWidgetDelegate> weak_delegate = delegate->GetWeakPtr();
  Widget::InitParams params = CreateWindowParams();
  params.parent = parent->GetNativeView();
  bool closed = false;
  ScopedWidget::ShowSelfOwned(
      std::move(params), std::move(delegate),
      base::BindLambdaForTesting([&](Widget::ClosedReason) { closed = true; }));
  base::WeakPtr<Widget> weak_child = weak_delegate->GetWidget()->GetWeakPtr();

  parent->CloseNow();
  EXPECT_TRUE(closed);

  loop.Run();
  EXPECT_FALSE(weak_child);
  EXPECT_FALSE(weak_delegate);
}

TEST_F(ScopedWidgetTest, OwnSelfUntilClosedReapsAlreadyClosedWidget) {
  std::unique_ptr<Widget> raw =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  base::WeakPtr<Widget> weak_widget = raw->GetWeakPtr();
  raw->CloseNow();

  bool closed = false;
  ScopedWidget::OwnSelfUntilClosed(ScopedWidget::AdoptWithUnownedDelegate(
      AdoptPassKey(), std::move(raw),
      base::BindLambdaForTesting(
          [&](Widget::ClosedReason) { closed = true; })));
  EXPECT_TRUE(closed);

  FlushCurrentTaskRunner();
  EXPECT_FALSE(weak_widget);
}

TEST_F(ScopedWidgetTest, BubbleDialogDelegateCreateScopedBubble) {
  ScopedWidget anchor_widget =
      ScopedWidget::Create(CreateWindowParams(), nullptr);
  std::vector<std::string> events;
  std::optional<Widget::ClosedReason> received_reason;
  base::RunLoop run_loop;
  ScopedWidget bubble = BubbleDialogDelegate::CreateScopedBubble(
      std::make_unique<TrackingBubbleDelegate>(
          anchor_widget->GetContentsView(), base::BindLambdaForTesting([&]() {
            events.push_back("bubble_delegate_destroyed");
            run_loop.Quit();
          })),
      base::BindLambdaForTesting([&](Widget::ClosedReason reason) {
        received_reason = reason;
        events.push_back("bubble_closed");
      }));
  ASSERT_TRUE(bubble);
  DestructionRecordingObserver observer(bubble.get(), &events);

  bubble->CloseWithReason(Widget::ClosedReason::kEscKeyPressed);
  EXPECT_EQ(received_reason, Widget::ClosedReason::kEscKeyPressed);
  EXPECT_FALSE(bubble);

  run_loop.Run();
  EXPECT_THAT(events,
              ElementsAre("bubble_closed", "widget_destroying",
                          "widget_destroyed", "bubble_delegate_destroyed"));
}

TEST_F(ScopedWidgetTest, BubbleDialogModelHostCreateScopedBubbleAndSelfClose) {
  ScopedWidget anchor_widget =
      ScopedWidget::Create(CreateWindowParams(), nullptr);
  bool dialog_destroying_called = false;
  auto model = ui::DialogModel::Builder()
                   .SetTitle(u"Test Bubble")
                   .SetDialogDestroyingCallback(base::BindLambdaForTesting(
                       [&]() { dialog_destroying_called = true; }))
                   .Build();
  ui::DialogModel* raw_model = model.get();

  bool on_close_called = false;
  ScopedWidget bubble = BubbleDialogModelHost::CreateScopedBubble(
      std::move(model), BubbleAnchor(anchor_widget->GetContentsView()),
      BubbleBorder::TOP_RIGHT,
      base::BindLambdaForTesting(
          [&](Widget::ClosedReason) { on_close_called = true; }));
  ASSERT_TRUE(bubble);
  EXPECT_FALSE(bubble->widget_delegate()->owned_by_widget());

  raw_model->host()->Close();
  EXPECT_TRUE(on_close_called);
  EXPECT_TRUE(dialog_destroying_called);
  EXPECT_FALSE(bubble);
  FlushCurrentTaskRunner();
}

}  // namespace views
