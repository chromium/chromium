// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/media_router/cast_dialog_coordinator.h"

#include <memory>
#include <optional>

#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/ui/media_router/cast_dialog_controller.h"
#include "chrome/browser/ui/media_router/media_cast_mode.h"
#include "chrome/browser/ui/media_router/media_route_starter.h"
#include "chrome/browser/ui/views/media_router/cast_dialog_view.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "content/public/test/browser_test.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/any_widget_observer.h"

using testing::_;
using testing::Mock;
using testing::NiceMock;

namespace media_router {

class MockCastDialogController : public CastDialogController {
 public:
  MOCK_METHOD(void, AddObserver, (CastDialogController::Observer * observer));
  MOCK_METHOD(void,
              RemoveObserver,
              (CastDialogController::Observer * observer));
  MOCK_METHOD(void,
              StartCasting,
              (const std::string& sink_id, MediaCastMode cast_mode));
  MOCK_METHOD(void, StopCasting, (const std::string& route_id));
  MOCK_METHOD(void, ClearIssue, (const Issue::Id& issue_id));
  MOCK_METHOD(void, FreezeRoute, (const std::string& route_id));
  MOCK_METHOD(void, UnfreezeRoute, (const std::string& route_id));
  MOCK_METHOD(std::unique_ptr<MediaRouteStarter>, TakeMediaRouteStarter, ());
  MOCK_METHOD(void, RegisterDestructor, (base::OnceClosure));
};

class CastDialogCoordinatorTest : public InProcessBrowserTest {
 public:
  void SetUp() override { InProcessBrowserTest::SetUp(); }

  NiceMock<MockCastDialogController> controller_;
  CastDialogCoordinator cast_dialog_coordinator_;
};

// Tests show and hide for ShowDialogCenteredForBrowserWindow. Defers
// ShowDialogWithToolbarAction to Media Router tests (already covered) since
// additional Media Router services setup is required.
IN_PROC_BROWSER_TEST_F(CastDialogCoordinatorTest, ShowAndHideDialog) {
  EXPECT_CALL(controller_, AddObserver(_));
  cast_dialog_coordinator_.ShowDialogCenteredForBrowserWindow(
      &controller_, browser(), base::Time::Now(),
      MediaRouterDialogActivationLocation::PAGE, base::DoNothing());
  EXPECT_TRUE(cast_dialog_coordinator_.IsShowing());
  EXPECT_NE(nullptr, cast_dialog_coordinator_.GetCastDialogWidget());
  views::test::WidgetDestroyedWaiter waiter(
      cast_dialog_coordinator_.GetCastDialogWidget());
  EXPECT_CALL(controller_, RemoveObserver(_));
  cast_dialog_coordinator_.Hide();
  waiter.Wait();
  EXPECT_FALSE(cast_dialog_coordinator_.IsShowing());
  EXPECT_EQ(nullptr, cast_dialog_coordinator_.GetCastDialogWidget());
}

IN_PROC_BROWSER_TEST_F(CastDialogCoordinatorTest,
                       ShowDialogDestroysCoordinatorDuringShow) {
  auto coordinator = std::make_unique<CastDialogCoordinator>();
  bool callback_called = false;
  base::WeakPtr<views::Widget> shown_widget;
  std::optional<views::test::WidgetDestroyedWaiter> destroyed_waiter;

  {
    views::AnyWidgetObserver observer(views::test::AnyWidgetTestPasskey{});
    observer.set_shown_callback(base::BindRepeating(
        [](std::unique_ptr<CastDialogCoordinator>* coordinator_ptr,
           base::WeakPtr<views::Widget>* widget_out,
           std::optional<views::test::WidgetDestroyedWaiter>* waiter_out,
           views::Widget* widget) {
          if (*coordinator_ptr &&
              (*coordinator_ptr)->GetCastDialogWidget() == widget) {
            *widget_out = widget->GetWeakPtr();
            waiter_out->emplace(widget);
            coordinator_ptr->reset();
          }
        },
        &coordinator, &shown_widget, &destroyed_waiter));

    coordinator->ShowDialogCenteredForBrowserWindow(
        &controller_, browser(), base::Time::Now(),
        MediaRouterDialogActivationLocation::PAGE,
        base::BindOnce(
            [](bool* called, ShowCastDialogStatus) { *called = true; },
            &callback_called));
  }

  EXPECT_EQ(nullptr, coordinator);
  EXPECT_FALSE(callback_called);
  ASSERT_TRUE(destroyed_waiter.has_value());
  destroyed_waiter->Wait();
  EXPECT_FALSE(shown_widget);
}

}  // namespace media_router
