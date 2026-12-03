// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/message_center/views/message_popup_view.h"

#include <memory>
#include <string>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/message_center/message_center.h"
#include "ui/message_center/public/cpp/message_center_constants.h"
#include "ui/message_center/public/cpp/notification_types.h"
#include "ui/message_center/views/desktop_message_popup_collection.h"
#include "ui/message_center/views/message_popup_collection.h"
#include "ui/message_center/views/message_view.h"
#include "ui/message_center/views/notification_view.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/test/views_test_base.h"

using message_center::MessageCenter;
using message_center::Notification;

namespace message_center {

namespace {

class MockMessagePopupView;

class TestMessageView : public MessageView {
  METADATA_HEADER(TestMessageView, MessageView)

 public:
  explicit TestMessageView(const Notification& notification)
      : MessageView(notification) {}
  TestMessageView(const TestMessageView&) = delete;
  TestMessageView& operator=(const TestMessageView&) = delete;
  ~TestMessageView() override = default;

  NotificationControlButtonsView* GetControlButtonsView() const override {
    return nullptr;
  }

  void UpdateWithNotification(const Notification& notification) override {
    if (on_update_callback_) {
      std::move(on_update_callback_).Run();
      return;
    }
    MessageView::UpdateWithNotification(notification);
  }

  views::View* FindGroupNotificationView(
      const std::string& notification_id) override {
    return group_child_view_;
  }

  void set_on_update_callback(base::OnceClosure callback) {
    on_update_callback_ = std::move(callback);
  }

  void set_group_child_view(MessageView* view) { group_child_view_ = view; }

 private:
  base::OnceClosure on_update_callback_;
  raw_ptr<MessageView> group_child_view_ = nullptr;
};

BEGIN_METADATA(TestMessageView)
END_METADATA

class MockMessagePopupCollection : public DesktopMessagePopupCollection {
 public:
  explicit MockMessagePopupCollection(
      gfx::NativeWindow context = gfx::NativeWindow())
      : context_(context) {}

  MockMessagePopupCollection(const MockMessagePopupCollection&) = delete;
  MockMessagePopupCollection& operator=(const MockMessagePopupCollection&) =
      delete;

  ~MockMessagePopupCollection() override = default;

  MessagePopupView* CreatePopup(const Notification& notification) override;

 protected:
  void ConfigureWidgetInitParamsForContainer(
      views::Widget* widget,
      views::Widget::InitParams* init_params) override {
    init_params->context = context_;
  }

 private:
  gfx::NativeWindow context_;
};

class MockMessagePopupView : public MessagePopupView {
 public:
  MockMessagePopupView(MockMessagePopupCollection* popup_collection,
                       MessageView* message_view)
      : MessagePopupView(message_view, popup_collection, false) {}

  ~MockMessagePopupView() override = default;

  void Close() override { delete this; }
};

MessagePopupView* MockMessagePopupCollection::CreatePopup(
    const Notification& notification) {
  TestMessageView* message_view = new TestMessageView(notification);
  auto* popup = new MockMessagePopupView(this, message_view);
  return popup;
}

}  // namespace

class MessagePopupViewTest : public views::ViewsTestBase {
 public:
  MessagePopupViewTest() = default;

  MessagePopupViewTest(const MessagePopupViewTest&) = delete;
  MessagePopupViewTest& operator=(const MessagePopupViewTest&) = delete;

  ~MessagePopupViewTest() override = default;

  // Overridden from ViewsTestBase:
  void SetUp() override {
    views::ViewsTestBase::SetUp();
    MessageCenter::Initialize();
    MessageCenter::Get()->DisableTimersForTest();
  }

  void TearDown() override {
    notification_.reset();

    MessageCenter::Get()->RemoveAllNotifications(
        false /* by_user */, MessageCenter::RemoveType::ALL);
    MessageCenter::Shutdown();
    views::ViewsTestBase::TearDown();
  }

 private:
  std::unique_ptr<Notification> notification_ = nullptr;
};

TEST_F(MessagePopupViewTest, AccessibleAttributes) {
  Notification notification(
      NOTIFICATION_TYPE_SIMPLE, "id", u"title", u"message", ui::ImageModel(),
      /*display_source=*/std::u16string(), GURL(), NotifierId(),
      RichNotificationData(), /*delegate=*/nullptr);

  MockMessagePopupCollection popup_collection;
  MessagePopupView* popup = popup_collection.CreatePopup(notification);
  MessageView* message_view = popup->message_view();

  ui::AXNodeData popup_data;
  popup->GetViewAccessibility().GetAccessibleNodeData(&popup_data);
  EXPECT_EQ(popup_data.role, ax::mojom::Role::kAlertDialog);

  ui::AXNodeData message_data;
  message_view->GetViewAccessibility().GetAccessibleNodeData(&message_data);

  EXPECT_FALSE(
      popup_data.GetString16Attribute(ax::mojom::StringAttribute::kName)
          .empty());
  EXPECT_FALSE(
      message_data.GetString16Attribute(ax::mojom::StringAttribute::kName)
          .empty());
  EXPECT_EQ(
      popup_data.GetString16Attribute(ax::mojom::StringAttribute::kName),
      message_data.GetString16Attribute(ax::mojom::StringAttribute::kName));
  EXPECT_EQ(popup_data.GetString16Attribute(
                ax::mojom::StringAttribute::kRoleDescription),
            message_data.GetString16Attribute(
                ax::mojom::StringAttribute::kRoleDescription));

  Notification new_notification(
      NOTIFICATION_TYPE_SIMPLE, "id", u"new title", u"new message",
      ui::ImageModel(), /*display_source=*/std::u16string(), GURL(),
      NotifierId(), RichNotificationData(), /*delegate=*/nullptr);

  popup_data = ui::AXNodeData();
  message_data = ui::AXNodeData();
  message_view->UpdateWithNotification(new_notification);
  popup->GetViewAccessibility().GetAccessibleNodeData(&popup_data);
  message_view->GetViewAccessibility().GetAccessibleNodeData(&message_data);

  EXPECT_EQ(
      popup_data.GetString16Attribute(ax::mojom::StringAttribute::kName),
      message_data.GetString16Attribute(ax::mojom::StringAttribute::kName));

  popup->Close();
}

TEST_F(MessagePopupViewTest, UpdateContentsWhenPopupDestroyedDuringUpdate) {
  Notification notification(
      NOTIFICATION_TYPE_SIMPLE, "id", u"title", u"message", ui::ImageModel(),
      /*display_source=*/std::u16string(), GURL(), NotifierId(),
      RichNotificationData(), /*delegate=*/nullptr);

  MockMessagePopupCollection popup_collection(GetContext());
  auto* message_view = new TestMessageView(notification);
  auto* popup = new MessagePopupView(message_view, &popup_collection, false);
  std::unique_ptr<views::Widget> widget = popup->Show();

  message_view->set_on_update_callback(base::BindOnce(
      [](std::unique_ptr<views::Widget>* owning_widget) {
        owning_widget->reset();
      },
      &widget));

  popup->UpdateContents(notification);
  EXPECT_EQ(nullptr, widget.get());
}

TEST_F(MessagePopupViewTest,
       UpdateContentsForChildNotificationWhenPopupDestroyedDuringUpdate) {
  Notification parent_notification(
      NOTIFICATION_TYPE_SIMPLE, "parent", u"title", u"message",
      ui::ImageModel(), /*display_source=*/std::u16string(), GURL(),
      NotifierId(), RichNotificationData(), /*delegate=*/nullptr);
  Notification child_notification(
      NOTIFICATION_TYPE_SIMPLE, "child", u"child title", u"child message",
      ui::ImageModel(), /*display_source=*/std::u16string(), GURL(),
      NotifierId(), RichNotificationData(), /*delegate=*/nullptr);

  MockMessagePopupCollection popup_collection(GetContext());
  auto* parent_view = new TestMessageView(parent_notification);
  auto* child_view = parent_view->AddChildView(
      std::make_unique<TestMessageView>(child_notification));
  parent_view->set_group_child_view(child_view);
  auto* popup = new MessagePopupView(parent_view, &popup_collection, false);
  std::unique_ptr<views::Widget> widget = popup->Show();

  child_view->set_on_update_callback(base::BindOnce(
      [](std::unique_ptr<views::Widget>* owning_widget) {
        owning_widget->reset();
      },
      &widget));

  popup->UpdateContentsForChildNotification("child", child_notification);
  EXPECT_EQ(nullptr, widget.get());
}

TEST_F(MessagePopupViewTest,
       UpdateContentsWhenUpdatedNameCallbackDestroysPopup) {
  RichNotificationData rich_data;
  rich_data.should_make_spoken_feedback_for_popup_updates = true;
  Notification notification(
      NOTIFICATION_TYPE_SIMPLE, "id", u"title", u"message", ui::ImageModel(),
      /*display_source=*/std::u16string(), GURL(), NotifierId(), rich_data,
      /*delegate=*/nullptr);

  MockMessagePopupCollection popup_collection(GetContext());
  auto* notification_view = new NotificationView(notification);
  auto* popup = new MessagePopupView(notification_view, &popup_collection,
                                     /*a11y_feedback_on_init=*/false);
  std::unique_ptr<views::Widget> widget = popup->Show();

  notification_view->SetUpdatedNameCallback(
      base::BindRepeating([](std::unique_ptr<views::Widget>* owning_widget,
                             bool) { owning_widget->reset(); },
                          &widget));

  Notification updated_notification(
      NOTIFICATION_TYPE_SIMPLE, "id", u"updated title", u"updated message",
      ui::ImageModel(), /*display_source=*/std::u16string(), GURL(),
      NotifierId(), rich_data, /*delegate=*/nullptr);
  popup->UpdateContents(updated_notification);
  EXPECT_EQ(nullptr, widget.get());
}

}  // namespace message_center
