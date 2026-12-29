// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <vector>

#include "ash/app_list/app_list_controller_impl.h"
#include "ash/app_list/model/app_list_item.h"
#include "ash/app_list/model/app_list_test_model.h"
#include "ash/app_list/model/search/search_model.h"
#include "ash/app_list/test/app_list_test_helper.h"
#include "ash/app_list/views/app_list_item_view.h"
#include "ash/app_list/views/apps_grid_view_test_api.h"
#include "ash/app_list/views/paged_apps_grid_view.h"
#include "ash/app_list/views/scrollable_apps_grid_view.h"
#include "ash/drag_drop/drag_drop_controller.h"
#include "ash/drag_drop/drag_drop_controller_test_api.h"
#include "ash/public/cpp/test/shell_test_api.h"
#include "ash/shell.h"
#include "ash/test/ash_test_base.h"
#include "ash/test/pixel/ash_pixel_differ.h"
#include "ash/test/pixel/ash_pixel_test_base.h"
#include "ash/test/pixel/ash_pixel_test_variant_builder.h"
#include "ash/wm/tablet_mode/tablet_mode_controller_test_api.h"
#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/bind.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/image/image_skia.h"

namespace ash {

struct AppListItemViewPixelTestParams {
  bool use_folder_icon_refresh = false;
  bool use_tablet_mode = false;
  bool is_new_install = false;
  bool has_notification = false;
  bool enable_promise_icons = false;
};

class AppListItemViewPixelTestBase : public AshTestBase {
 public:
  explicit AppListItemViewPixelTestBase(AppListItemViewPixelTestParams params)
      : params_(params) {}

  // AshTestBase:
  void SetUp() override {
    AshTestBase::SetUp();

    auto* drag_controller = ShellTestApi().drag_drop_controller();
    drag_drop_controller_test_api_ =
        std::make_unique<DragDropControllerTestApi>(drag_controller);
    drag_controller->SetDisableNestedLoopForTesting(true);
  }

  void TearDown() override {
    drag_drop_controller_test_api_.reset();
    AshTestBase::TearDown();
  }

  // Creates multiple folders that contain from 1 app to `max_items` apps
  // respectively.
  void CreateFoldersContainingDifferentNumOfItems(int max_items) {
    AppListFolderItem* folder_item;
    for (int i = 1; i <= max_items; ++i) {
      if (i == 1) {
        folder_item = GetAppListTestHelper()->model()->CreateSingleItemFolder(
            "folder_id", "item_id");
      } else {
        folder_item =
            GetAppListTestHelper()->model()->CreateAndPopulateFolderWithApps(i);
      }
      // Update the notification state of the first app in the folder to
      // simulate that there exists an app with notifications in the folder.
      folder_item->item_list()->item_at(0)->UpdateNotificationBadge(
          params_.has_notification);
    }
  }

  void CreateAppListItem(const std::string& name) {
    AppListItem* item =
        GetAppListTestHelper()->model()->CreateAndAddItem(name + "_id");
    item->SetName(name);
    item->SetIsNewInstall(params_.is_new_install);
    item->UpdateNotificationBadge(params_.has_notification);
  }

  void ShowAppList() {
    if (params_.use_tablet_mode) {
      ash::TabletModeControllerTestApi().EnterTabletMode();
    } else {
      GetAppListTestHelper()->ShowAppList();
    }
  }

  AppsGridView* GetAppsGridView() {
    if (params_.use_tablet_mode) {
      return GetAppListTestHelper()->GetRootPagedAppsGridView();
    }

    return GetAppListTestHelper()->GetScrollableAppsGridView();
  }

  AppListItemView* GetItemViewAt(size_t index) {
    return GetAppsGridView()->GetItemViewAt(index);
  }

  views::Widget* GetDraggedWidget() {
    return drag_drop_controller_test_api_->drag_image_widget();
  }

 private:
  const AppListItemViewPixelTestParams params_;

  std::unique_ptr<DragDropControllerTestApi> drag_drop_controller_test_api_;
};

class AppListItemViewPixelTest
    : public AshPixelTestBaseT<AppListItemViewPixelTestBase,
                               AppListItemViewPixelTestParams> {
 public:
  AppListItemViewPixelTest() : AshPixelTestBaseT(GetExtraParam()) {}
};

// As per `app_list_config_provider.cc`, dense values are used for screens with
// width OR height <= 675 ("800x600"), and regular values for "1200x800".
INSTANTIATE_ASH_PIXEL_TEST_SUITE_WITH_PARAMS_P(
    AppListItemViewPixelTest,
    pixel_test::CombineVariants(
        pixel_test::VariantBuilder()
            .WithSystemBlur()
            .WithRtl()
            .WithDisplaySpecs({"800x600", "1200x800"})
            .Build(),
        pixel_test::ParamBuilder<AppListItemViewPixelTestParams>()
            .WithBool(&AppListItemViewPixelTestParams::use_folder_icon_refresh)
            .WithBool(&AppListItemViewPixelTestParams::use_tablet_mode)
            .WithBool(&AppListItemViewPixelTestParams::is_new_install)
            .WithBool(&AppListItemViewPixelTestParams::has_notification)
            .Build()),
    [](const AppListItemViewPixelTestParams& params) {
      return base::StrCat({
          params.use_folder_icon_refresh ? "FolderRefresh" : "NoFolderRefresh",
          params.use_tablet_mode ? "_Tablet" : "_Clamshell",
          params.is_new_install ? "_NewInstall" : "_ExistingInstall",
          params.has_notification ? "_Notification" : "_NoNotification",
      });
    });

TEST_P(AppListItemViewPixelTest, AppListItemView) {
  CreateAppListItem("App");
  CreateAppListItem("App with a loooooooong name");

  ShowAppList();
  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      "app_list_item_view", /*revision_number=*/0, GetItemViewAt(0),
      GetItemViewAt(1)));
}

// Verifies the layout of the item icons inside a folder.
TEST_P(AppListItemViewPixelTest, AppListFolderItemsLayoutInIcon) {
  // Skip the case where the apps are newly installed as it doesn't change the
  // folder icons.
  if (!GetExtraParam().use_folder_icon_refresh ||
      GetExtraParam().is_new_install) {
    return;
  }

  // Reset any configs set by previous tests so that
  // ItemIconInFolderIconMargin() in app_list_config.cc is correctly
  // initialized. Can be removed if folder icon refresh is set as default.
  AppListConfigProvider::Get().ResetForTesting();

  // To test the item counter on folder icons, set the maximum number of the
  // items in a folder to 5.
  const int max_items_in_folder = 5;
  CreateFoldersContainingDifferentNumOfItems(max_items_in_folder);
  ShowAppList();

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      "app_list_item_view", /*revision_number=*/0, GetItemViewAt(0),
      GetItemViewAt(1), GetItemViewAt(2), GetItemViewAt(3), GetItemViewAt(4)));
}

// Verifies the folder icon is extended when an app is dragged upon it.
TEST_P(AppListItemViewPixelTest, AppListFolderIconExtendedState) {
  // Skip the case where the apps are newly installed as it doesn't change the
  // folder icons.
  if (!GetExtraParam().use_folder_icon_refresh ||
      GetExtraParam().is_new_install) {
    return;
  }

  // Reset any configs set by previous tests so that
  // ItemIconInFolderIconMargin() in app_list_config.cc is correctly
  // initialized. Can be removed if folder icon refresh is set as default.
  AppListConfigProvider::Get().ResetForTesting();

  // To test the item counter on folder icons, set the maximum number of the
  // items in a folder to 5.
  const int max_items_in_folder = 5;
  CreateFoldersContainingDifferentNumOfItems(max_items_in_folder);
  CreateAppListItem("App");
  ShowAppList();

  // For tablet mode, simulate that a drag starts and enter the cardified state.
  if (GetExtraParam().use_tablet_mode) {
    GetAppListTestHelper()
        ->GetRootPagedAppsGridView()
        ->MaybeStartCardifiedView();
  }

  // Simulate that there is an app dragged onto it for each folder.
  for (int i = 0; i < max_items_in_folder; ++i) {
    GetItemViewAt(i)->OnDraggedViewEnter();
  }

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      "app_list_item_view", /*revision_number=*/0, GetItemViewAt(0),
      GetItemViewAt(1), GetItemViewAt(2), GetItemViewAt(3), GetItemViewAt(4)));

  // Reset the states.
  for (int i = 0; i < max_items_in_folder; ++i) {
    GetItemViewAt(i)->OnDraggedViewExit();
  }
  if (GetExtraParam().use_tablet_mode) {
    GetAppListTestHelper()->GetRootPagedAppsGridView()->MaybeEndCardifiedView();
  }
}

// Vefifies the dragged folder icon proxy is correctly created.
TEST_P(AppListItemViewPixelTest, DraggedAppListFolderIcon) {
  // Skip the case where the apps are newly installed or have notifications as
  // they don't change the folder icons.
  if (!GetExtraParam().use_folder_icon_refresh ||
      GetExtraParam().is_new_install || GetExtraParam().has_notification) {
    return;
  }

  // Reset any configs set by previous tests so that
  // ItemIconInFolderIconMargin() in app_list_config.cc is correctly
  // initialized. Can be removed if folder icon refresh is set as default.
  AppListConfigProvider::Get().ResetForTesting();

  // Set the maximum number of the items in a folder that we want to test to 4.
  const int max_items_in_folder = 4;
  CreateFoldersContainingDifferentNumOfItems(max_items_in_folder);
  ShowAppList();

  auto* event_generator = GetEventGenerator();
  AppsGridView* apps_grid_view = GetAppsGridView();
  gfx::Point grid_center = apps_grid_view->GetBoundsInScreen().CenterPoint();

  // Create a folder item view list for folders with different number of items.
  // This is used instead of GetItemViewAt() to prevent reordering while
  // dragging each folder.
  std::vector<AppListItemView*> folder_list;
  for (int i = 0; i < max_items_in_folder; ++i) {
    folder_list.push_back(GetItemViewAt(i));
  }

  auto verify_folder_widget = [&](int number_of_items) {
    EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
        base::StrCat({"app_list_item_view.",
                      base::NumberToString(number_of_items), "_items_folder"}),
        /*revision_number=*/0, GetDraggedWidget()));
  };

  const bool use_tablet_mode = GetExtraParam().use_tablet_mode;
  for (size_t i = 0; i < max_items_in_folder; ++i) {
    gfx::Point folder_icon_center =
        folder_list[i]->GetIconBoundsInScreen().CenterPoint();

    std::list<base::OnceClosure> tasks;
    tasks.push_back(base::BindLambdaForTesting([&]() {
      if (use_tablet_mode) {
        event_generator->PressTouch(folder_icon_center);
        folder_list[i]->FireTouchDragTimerForTest();
      } else {
        event_generator->MoveMouseTo(folder_icon_center);
        event_generator->PressLeftButton();
        folder_list[i]->FireMouseDragTimerForTest();
      }
    }));
    tasks.push_back(base::BindLambdaForTesting([&]() {
      if (use_tablet_mode) {
        event_generator->MoveTouch(grid_center);
      } else {
        event_generator->MoveMouseTo(grid_center);
      }
      test::AppsGridViewTestApi(apps_grid_view).WaitForItemMoveAnimationDone();
    }));
    tasks.push_back(base::BindLambdaForTesting(
        [&]() { verify_folder_widget(/*number_of_items=*/i + 1); }));
    tasks.push_back(base::BindLambdaForTesting([&]() {
      if (use_tablet_mode) {
        event_generator->ReleaseTouch();
      } else {
        event_generator->ReleaseLeftButton();
      }
    }));

    MaybeRunDragAndDropSequenceForAppList(&tasks,
                                          /*is_touch=*/use_tablet_mode);
  }
}

class AppListViewPromiseAppPixelTest
    : public AshPixelTestBaseT<AppListItemViewPixelTestBase,
                               /*use_tablet_mode=*/bool> {
 public:
  AppListViewPromiseAppPixelTest()
      : AshPixelTestBaseT(
            AppListItemViewPixelTestParams{.use_tablet_mode = GetExtraParam(),
                                           .enable_promise_icons = true}) {}

  AppListItem* CreateAppListPromiseItem(const std::string& name) {
    return GetAppListTestHelper()->model()->CreateAndAddPromiseItem(name +
                                                                    "_id");
  }
};

INSTANTIATE_ASH_PIXEL_TEST_SUITE_WITH_PARAMS_P(
    AppListViewPromiseAppPixelTest,
    pixel_test::CombineVariants(pixel_test::VariantBuilder()
                                    .WithSystemBlur()
                                    .WithRtl()
                                    .WithDisplaySpecs({"800x600", "1200x800"})
                                    .Build(),
                                /*use_tablet_mode=*/testing::Bool()),
    [](bool use_tablet_mode) {
      return use_tablet_mode ? "Tablet" : "Clamshell";
    });

TEST_P(AppListViewPromiseAppPixelTest, PromiseAppWaiting) {
  // Reset any configs set by previous tests so that
  // ItemIconInFolderIconMargin() in app_list_config.cc is correctly
  // initialized. Can be removed if folder icon refresh is set as default.
  AppListConfigProvider::Get().ResetForTesting();
  CreateAppListPromiseItem("PromiseApp");
  AppListItem* placeholder = CreateAppListPromiseItem("PromiseApp_placeholder");
  placeholder->SetDefaultIconAndColor(placeholder->GetDefaultIcon(),
                                      placeholder->GetDefaultIconColor(),
                                      /*is_placeholder_icon=*/true);
  ShowAppList();
  EXPECT_EQ(GetItemViewAt(0)->item()->progress(), -1.0f);
  EXPECT_EQ(GetItemViewAt(0)->item()->app_status(), AppStatus::kPending);
  EXPECT_EQ(GetItemViewAt(1)->item()->progress(), -1.0f);
  EXPECT_EQ(GetItemViewAt(1)->item()->app_status(), AppStatus::kPending);

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      "promise_app_waiting", /*revision_number=*/0, GetItemViewAt(0),
      GetItemViewAt(1)));
}

TEST_P(AppListViewPromiseAppPixelTest, PromiseAppInstalling) {
  // Reset any configs set by previous tests so that
  // ItemIconInFolderIconMargin() in app_list_config.cc is correctly
  // initialized. Can be removed if folder icon refresh is set as default.
  AppListConfigProvider::Get().ResetForTesting();
  AppListItem* item = CreateAppListPromiseItem("PromiseApp");
  AppListItem* placeholder = CreateAppListPromiseItem("PromiseApp_placeholder");
  placeholder->SetDefaultIconAndColor(placeholder->GetDefaultIcon(),
                                      placeholder->GetDefaultIconColor(),
                                      /*is_placeholder_icon=*/true);

  // Start install progress bar.
  item->SetAppStatus(AppStatus::kInstalling);
  item->SetProgress(0.8f);
  placeholder->SetAppStatus(AppStatus::kInstalling);
  placeholder->SetProgress(0.8f);
  ShowAppList();

  EXPECT_EQ(GetItemViewAt(0)->item()->progress(), 0.8f);
  EXPECT_EQ(GetItemViewAt(0)->item()->app_status(), AppStatus::kInstalling);
  EXPECT_EQ(GetItemViewAt(1)->item()->progress(), 0.8f);
  EXPECT_EQ(GetItemViewAt(1)->item()->app_status(), AppStatus::kInstalling);
  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      "promise_app_installing", /*revision_number=*/0, GetItemViewAt(0),
      GetItemViewAt(1)));
}

}  // namespace ash
