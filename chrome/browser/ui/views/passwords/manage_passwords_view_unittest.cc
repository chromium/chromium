// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/passwords/manage_passwords_view.h"

#include <cstddef>
#include <memory>

#include "base/memory/weak_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/ui/views/passwords/manage_passwords_details_view.h"
#include "chrome/browser/ui/views/passwords/manage_passwords_list_view.h"
#include "chrome/browser/ui/views/passwords/manage_passwords_view_ids.h"
#include "chrome/browser/ui/views/passwords/password_bubble_view_test_base.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/common/password_manager_constants.h"
#include "components/password_manager/core/common/password_manager_ui.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

using ::testing::Mock;
using ::testing::Return;
using ::testing::ReturnRef;

namespace {

password_manager::PasswordForm CreateTestPasswordForm(int index = 0) {
  password_manager::PasswordForm form;
  form.url = GURL("https://test" + base::NumberToString(index) + ".com");
  form.signon_realm = form.url.spec();
  form.username_value = u"username" + base::NumberToString16(index);
  form.password_value = password_manager::PasswordString(
      u"password" + base::NumberToString16(index));
  return form;
}

}  // namespace

class ManagePasswordsViewTest : public PasswordBubbleViewTestBase {
 public:
  ManagePasswordsViewTest();
  ~ManagePasswordsViewTest() override = default;

  void CreateViewAndShow();

  void TearDown() override {
    ClearView();
    if (view_widget_) {
      view_widget_->CloseWithReason(
          views::Widget::ClosedReason::kCloseButtonClicked);
    }
    PasswordBubbleViewTestBase::TearDown();
  }

  ManagePasswordsView* view() { return view_; }

  void ClearView() { view_ = nullptr; }

  void SetCurrentForms(size_t count) {
    current_forms_.clear();
    for (size_t i = 0; i < count; ++i) {
      current_forms_.push_back(std::make_unique<password_manager::PasswordForm>(
          CreateTestPasswordForm(static_cast<int>(i))));
    }
  }

  views::View* GetListView() {
    const ui::ElementContext context =
        views::ElementTrackerViews::GetContextForWidget(view_widget_.get());
    return views::ElementTrackerViews::GetInstance()->GetUniqueView(
        ManagePasswordsListView::kTopView, context);
  }

  views::ScrollView* FindScrollViewInList() {
    views::View* list_view = GetListView();
    if (!list_view) {
      return nullptr;
    }
    for (views::View* child : list_view->children()) {
      if (auto* scroll_view = views::AsViewClass<views::ScrollView>(child)) {
        return scroll_view;
      }
    }
    return nullptr;
  }

  bool PasswordDetailsHasBackButton() {
    const ui::ElementContext context =
        views::ElementTrackerViews::GetContextForWidget(view_widget_.get());
    return views::ElementTrackerViews::GetInstance()->GetUniqueView(
               ManagePasswordsDetailsView::kBackButton, context) != nullptr;
  }

  bool PasswordDetailsHasEditUsernameButton() {
    return view()->GetViewByID(
               static_cast<int>(password_manager::ManagePasswordsViewIDs::
                                    kEditUsernameButton)) != nullptr;
  }

 private:
  raw_ptr<ManagePasswordsView> view_ = nullptr;
  base::WeakPtr<views::Widget> view_widget_ = nullptr;
  std::vector<std::unique_ptr<password_manager::PasswordForm>> current_forms_;
  std::optional<password_manager::PasswordForm>
      single_credential_details_mode_credential_;
};

ManagePasswordsViewTest::ManagePasswordsViewTest() {
  ON_CALL(*model_delegate_mock(), GetOrigin)
      .WillByDefault(Return(url::Origin::Create(CreateTestPasswordForm().url)));
  ON_CALL(*model_delegate_mock(), GetState)
      .WillByDefault(Return(password_manager::ui::MANAGE_STATE));
  ON_CALL(*model_delegate_mock(), GetCurrentForms)
      .WillByDefault(ReturnRef(current_forms_));
  ON_CALL(*model_delegate_mock(),
          GetManagePasswordsSingleCredentialDetailsModeCredential)
      .WillByDefault(ReturnRef(single_credential_details_mode_credential_));
}

void ManagePasswordsViewTest::CreateViewAndShow() {
  CreateAnchorViewAndShow();

  view_ = new ManagePasswordsView(web_contents(),
                                  views::BubbleAnchor(anchor_view()));
  views::BubbleDialogDelegateView::CreateBubble(view_)->Show();
  view_widget_ = view_->GetWidget()->GetWeakPtr();
}

TEST_F(ManagePasswordsViewTest, HasTitle) {
  CreateViewAndShow();
  EXPECT_TRUE(view()->ShouldShowWindowTitle());
}

TEST_F(ManagePasswordsViewTest,
       BubbleHasDetailsLayoutInSingleCredentialDetailsMode) {
  std::optional details_bubble_credentail{password_manager::PasswordForm()};
  ON_CALL(*model_delegate_mock(),
          GetManagePasswordsSingleCredentialDetailsModeCredential)
      .WillByDefault(ReturnRef(details_bubble_credentail));
  CreateViewAndShow();

  EXPECT_TRUE(view()->HasPasswordDetailsViewForTesting());
}

TEST_F(ManagePasswordsViewTest, DetailsBubbleIsClosedAfterAuthExpiration) {
  std::optional details_bubble_credentail{password_manager::PasswordForm()};
  ON_CALL(*model_delegate_mock(),
          GetManagePasswordsSingleCredentialDetailsModeCredential)
      .WillByDefault(ReturnRef(details_bubble_credentail));
  EXPECT_CALL(*model_delegate_mock(), OnBubbleHidden);
  CreateViewAndShow();

  // To avoid dangling pointer as the view can be destroyed on widget closing.
  ClearView();
  task_environment()->FastForwardBy(
      password_manager::constants::kPasswordManagerAuthValidity);
  Mock::VerifyAndClearExpectations(model_delegate_mock());
}

TEST_F(ManagePasswordsViewTest,
       DetailsBubbleHasBackButtonIfInCredentialListMode) {
  password_manager::PasswordForm details_bubble_credentail;
  CreateViewAndShow();
  view()->DisplayDetailsOfPasswordForTesting(password_manager::PasswordForm());

  // Imitate selection from the list.
  view()->DisplayDetailsOfPasswordForTesting(details_bubble_credentail);

  EXPECT_TRUE(PasswordDetailsHasBackButton());
}

TEST_F(ManagePasswordsViewTest,
       DetailsBubbleHasNoBackButtonIfInSingleCredentialMode) {
  std::optional details_bubble_credentail((password_manager::PasswordForm()));
  ON_CALL(*model_delegate_mock(),
          GetManagePasswordsSingleCredentialDetailsModeCredential)
      .WillByDefault(ReturnRef(details_bubble_credentail));
  CreateViewAndShow();

  EXPECT_FALSE(PasswordDetailsHasBackButton());
}

TEST_F(ManagePasswordsViewTest, DetailsBubbleTitleDependsOnFormDisplayName) {
  password_manager::PasswordForm form;
  form.signon_realm = "android://hash@com.netflix.mediaclient/";
  form.app_display_name = "Netflix";
  std::optional details_bubble_credentail(form);
  ON_CALL(*model_delegate_mock(),
          GetManagePasswordsSingleCredentialDetailsModeCredential)
      .WillByDefault(ReturnRef(details_bubble_credentail));
  CreateViewAndShow();

  EXPECT_EQ(view()->GetWindowTitle(), u"Netflix");
}

TEST_F(ManagePasswordsViewTest,
       PasswordDetailsFromListAllowsEmptyUsernameEdit) {
  password_manager::PasswordForm form;
  form.username_value = u"";
  form.password_value = password_manager::PasswordString(u"pa$$w0rd");
  CreateViewAndShow();
  view()->DisplayDetailsOfPasswordForTesting(form);

  EXPECT_TRUE(PasswordDetailsHasEditUsernameButton());
}

TEST_F(ManagePasswordsViewTest, DetailsOnlyBubbleDoesntAllowEmptyUsernameEdit) {
  password_manager::PasswordForm form;
  form.username_value = u"";
  form.password_value = password_manager::PasswordString(u"pa$$w0rd");
  std::optional details_bubble_credentail(form);
  ON_CALL(*model_delegate_mock(),
          GetManagePasswordsSingleCredentialDetailsModeCredential)
      .WillByDefault(ReturnRef(details_bubble_credentail));
  CreateViewAndShow();

  EXPECT_FALSE(PasswordDetailsHasEditUsernameButton());
}

TEST_F(ManagePasswordsViewTest, LongCredentialListIsScrollable) {
  SetCurrentForms(20);
  CreateViewAndShow();
  views::test::RunScheduledLayout(view()->GetWidget());

  views::ScrollView* scroll_view = FindScrollViewInList();
  ASSERT_NE(scroll_view, nullptr);
  EXPECT_TRUE(scroll_view->IsVerticalContentOverflowing());
  EXPECT_LT(scroll_view->height(), scroll_view->contents()->height());

  // The "Manage passwords" button stays outside the scroll view and visible.
  views::View* manage_button = view()->GetViewByID(static_cast<int>(
      password_manager::ManagePasswordsViewIDs::kManagePasswordsButton));
  ASSERT_NE(manage_button, nullptr);
  EXPECT_FALSE(scroll_view->Contains(manage_button));
  EXPECT_GE(manage_button->y(), scroll_view->bounds().bottom());

  // Scrolling down with the mouse wheel advances the scroll offset.
  EXPECT_EQ(scroll_view->CurrentOffset().y(), 0.0f);
  ui::MouseWheelEvent wheel_down(
      gfx::Vector2d(0, -ui::MouseWheelEvent::kWheelDelta), gfx::PointF(),
      gfx::PointF(), base::TimeTicks::Now(), ui::EF_NONE, ui::EF_NONE);
  EXPECT_TRUE(scroll_view->OnMouseWheel(wheel_down));
  EXPECT_GT(scroll_view->CurrentOffset().y(), 0.0f);
}

TEST_F(ManagePasswordsViewTest, ShortCredentialListDoesNotOverflow) {
  SetCurrentForms(2);
  CreateViewAndShow();
  views::test::RunScheduledLayout(view()->GetWidget());

  views::ScrollView* scroll_view = FindScrollViewInList();
  ASSERT_NE(scroll_view, nullptr);
  EXPECT_FALSE(scroll_view->IsVerticalContentOverflowing());
  EXPECT_EQ(scroll_view->height(), scroll_view->contents()->height());
}

TEST_F(ManagePasswordsViewTest, KillSwitchDisablesScrollableList) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      password_manager::features::kManagePasswordsBubbleScrollableList);

  SetCurrentForms(20);
  CreateViewAndShow();
  views::test::RunScheduledLayout(view()->GetWidget());

  EXPECT_EQ(FindScrollViewInList(), nullptr);
  views::View* list_view = GetListView();
  ASSERT_NE(list_view, nullptr);
  // 20 credential rows + separator + "Manage passwords" button.
  EXPECT_EQ(list_view->children().size(), 22u);
}
