// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
#include "ui/message_center/views/message_view.h"

#include <memory>
#include <optional>
#include <string>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/scoped_observation.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/events/test/event_generator.h"
#include "ui/events/test/test_event.h"
#include "ui/message_center/message_center.h"
#include "ui/message_center/public/cpp/notification.h"
#include "ui/strings/grit/ui_strings.h"
#include "ui/views/accessibility/ax_update_notifier.h"
#include "ui/views/accessibility/ax_update_observer.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/label.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/widget/widget_utils.h"

namespace message_center {

class NotificationControlButtonsView;

class TestMessageView : public MessageView {
 public:
  explicit TestMessageView(const Notification& notification)
      : MessageView(notification) {
    SetLayoutManager(std::make_unique<views::BoxLayout>());
    AddChildView(std::make_unique<views::Label>())
        ->SetText(notification.title());
    AddChildView((std::make_unique<views::Label>()))
        ->SetText(notification.message());
  }
  TestMessageView(const TestMessageView&) = delete;
  TestMessageView& operator=(const TestMessageView&) = delete;
  ~TestMessageView() override = default;

  // MessageView:
  MOCK_METHOD(void, UpdateControlButtonsVisibility, ());
  NotificationControlButtonsView* GetControlButtonsView() const override {
    return nullptr;
  }
};

class MessageViewTest : public views::ViewsTestBase {
 public:
  MessageViewTest() = default;
  MessageViewTest(const MessageViewTest&) = delete;
  MessageViewTest& operator=(const MessageViewTest&) = delete;
  ~MessageViewTest() override = default;

  // Overridden from ViewsTestBase:
  void SetUp() override {
    views::ViewsTestBase::SetUp();
    MessageCenter::Initialize();
    notification_ = std::make_unique<Notification>(
        NOTIFICATION_TYPE_SIMPLE, "id", u"title", u"test message",
        ui::ImageModel(), /*display_source=*/std::u16string(), GURL(),
        NotifierId(), RichNotificationData(), /*delegate=*/nullptr);

    // `widget_` owns `message_view_`.
    widget_ =
        CreateTestWidget(views::Widget::InitParams::WIDGET_OWNS_NATIVE_WIDGET);
    message_view_ = widget_->SetContentsView(
        std::make_unique<TestMessageView>(*notification_.get()));
    widget_->Show();
  }

  void TearDown() override {
    message_view_ = nullptr;
    widget_.reset();
    MessageCenter::Shutdown();
    views::ViewsTestBase::TearDown();
  }

  void DestroyWidget() {
    message_view_ = nullptr;
    widget_.reset();
  }

 protected:
  TestMessageView* message_view() { return message_view_.get(); }

 private:
  raw_ptr<TestMessageView> message_view_;
  std::unique_ptr<Notification> notification_;
  std::unique_ptr<views::Widget> widget_;
};

// Updating control buttons visibility is a ChromeOS only feature.
#if BUILDFLAG(IS_CHROMEOS)
// Make sure UpdateControlButtonsVisibility is called when their is a mouse
// enter or exit on a MessageView.
TEST_F(MessageViewTest, UpdateControlButtonsVisibilityCalled) {
  ui::test::EventGenerator event_generator(
      GetRootWindow(message_view()->GetWidget()));

  // Expect a call on the mouse entering the message view.
  EXPECT_CALL(*message_view(), UpdateControlButtonsVisibility);
  event_generator.MoveMouseTo(message_view()->GetBoundsInScreen().CenterPoint(),
                              10);

  // Expect a call on the mouse exiting the message view.
  EXPECT_CALL(*message_view(), UpdateControlButtonsVisibility);
  event_generator.MoveMouseTo(
      message_view()->GetBoundsInScreen().origin() - gfx::Vector2d(10, 10), 10);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

TEST_F(MessageViewTest, AccessibleAttributes) {
  ui::AXNodeData data;
  message_view()->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.role, ax::mojom::Role::kGenericContainer);

  auto notification = std::make_unique<Notification>(
      NOTIFICATION_TYPE_SIMPLE, "notification", u"", u"", ui::ImageModel(),
      /*display_source=*/std::u16string(), GURL(), NotifierId(),
      RichNotificationData(), /*delegate=*/nullptr);
  message_view()->UpdateWithNotification(*notification.get());
  data = ui::AXNodeData();
  message_view()->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.GetString16Attribute(ax::mojom::StringAttribute::kName), u"");
  EXPECT_EQ(data.GetNameFrom(), ax::mojom::NameFrom::kAttributeExplicitlyEmpty);
  EXPECT_EQ(
      data.GetString16Attribute(ax::mojom::StringAttribute::kRoleDescription),
      l10n_util::GetStringUTF16(IDS_MESSAGE_NOTIFICATION_ACCESSIBLE_NAME));
}

namespace {

class OnTextChangedObserver : public views::AXUpdateObserver {
 public:
  OnTextChangedObserver(views::View* target, base::OnceClosure on_text_changed)
      : target_(target), on_text_changed_(std::move(on_text_changed)) {
    observation_.Observe(views::AXUpdateNotifier::Get());
  }
  ~OnTextChangedObserver() override = default;

  void OnViewEvent(views::View* view, ax::mojom::Event event_type) override {
    if (view == target_ && event_type == ax::mojom::Event::kTextChanged &&
        on_text_changed_) {
      std::move(on_text_changed_).Run();
    }
  }

 private:
  raw_ptr<views::View> target_;
  base::OnceClosure on_text_changed_;
  base::ScopedObservation<views::AXUpdateNotifier, views::AXUpdateObserver>
      observation_{this};
};

class DestroyOnButtonPressObserver : public MessageView::Observer {
 public:
  explicit DestroyOnButtonPressObserver(base::OnceClosure destroy_callback)
      : destroy_callback_(std::move(destroy_callback)) {}
  ~DestroyOnButtonPressObserver() override = default;

  void OnPreSlideOut(const std::string& notification_id) override {
    observed_id_ = notification_id;
    std::move(destroy_callback_).Run();
  }

  void OnSlideOut(const std::string& notification_id) override {
    slide_out_called_ = true;
  }

  void OnCloseButtonPressed(const std::string& notification_id) override {
    observed_id_ = notification_id;
    std::move(destroy_callback_).Run();
  }

  void OnSettingsButtonPressed(const std::string& notification_id) override {
    observed_id_ = notification_id;
    std::move(destroy_callback_).Run();
  }

  void OnSnoozeButtonPressed(const std::string& notification_id) override {
    observed_id_ = notification_id;
    std::move(destroy_callback_).Run();
  }

  const std::string& observed_id() const { return observed_id_; }
  bool slide_out_called() const { return slide_out_called_; }

 private:
  base::OnceClosure destroy_callback_;
  std::string observed_id_;
  bool slide_out_called_ = false;
};

}  // namespace

TEST_F(MessageViewTest,
       UpdateWithNotificationCachesSpokenFeedbackBeforeSetName) {
  std::optional<bool> observed_spoken_feedback;
  message_view()->SetUpdatedNameCallback(base::BindRepeating(
      [](std::optional<bool>* out, bool should_make_spoken_feedback) {
        *out = should_make_spoken_feedback;
      },
      &observed_spoken_feedback));

  RichNotificationData rich_data;
  rich_data.should_make_spoken_feedback_for_popup_updates = false;
  auto notification = std::make_unique<Notification>(
      NOTIFICATION_TYPE_SIMPLE, "id", u"updated title", u"updated message",
      ui::ImageModel(), /*display_source=*/std::u16string(), GURL(),
      NotifierId(), rich_data, /*delegate=*/nullptr);

  // Free `notification` synchronously during `SetName()` (`kTextChanged`),
  // before `MessageView::UpdateWithNotification` calls
  // `updated_name_callback_`.
  OnTextChangedObserver observer(
      message_view(),
      base::BindOnce(
          [](std::unique_ptr<Notification>* target) { target->reset(); },
          &notification));

  message_view()->UpdateWithNotification(*notification);

  EXPECT_EQ(nullptr, notification.get());
  ASSERT_TRUE(observed_spoken_feedback.has_value());
  EXPECT_FALSE(*observed_spoken_feedback);
}

TEST_F(MessageViewTest, OnCloseButtonPressedWhenObserverDestroysView) {
  const std::string id(32, 'x');
  MessageCenter::Get()->AddNotification(std::make_unique<Notification>(
      NOTIFICATION_TYPE_SIMPLE, id, u"title", u"message", ui::ImageModel(),
      /*display_source=*/std::u16string(), GURL(), NotifierId(),
      RichNotificationData(), /*delegate=*/nullptr));
  message_view()->set_notification_id(id);

  DestroyOnButtonPressObserver observer(
      base::BindOnce(&MessageViewTest::DestroyWidget, base::Unretained(this)));
  message_view()->AddObserver(&observer);

  message_view()->OnCloseButtonPressed();

  EXPECT_EQ(id, observer.observed_id());
  EXPECT_FALSE(MessageCenter::Get()->FindNotificationById(id));
}

TEST_F(MessageViewTest, OnSettingsButtonPressedWhenObserverDestroysView) {
  const std::string id(32, 's');
  message_view()->set_notification_id(id);
  message_view()->set_inline_settings_enabled(true);

  DestroyOnButtonPressObserver observer(
      base::BindOnce(&MessageViewTest::DestroyWidget, base::Unretained(this)));
  message_view()->AddObserver(&observer);

  message_view()->OnSettingsButtonPressed(ui::test::TestEvent());

  EXPECT_EQ(id, observer.observed_id());
}

TEST_F(MessageViewTest, OnSnoozeButtonPressedWhenObserverDestroysView) {
  const std::string id(32, 'z');
  message_view()->set_notification_id(id);
  message_view()->set_snooze_settings_enabled(true);

  DestroyOnButtonPressObserver observer(
      base::BindOnce(&MessageViewTest::DestroyWidget, base::Unretained(this)));
  message_view()->AddObserver(&observer);

  message_view()->OnSnoozeButtonPressed(ui::test::TestEvent());

  EXPECT_EQ(id, observer.observed_id());
}

TEST_F(MessageViewTest, OnSlideOutWhenPreSlideOutObserverDestroysView) {
  const std::string id(32, 'p');
  MessageCenter::Get()->AddNotification(std::make_unique<Notification>(
      NOTIFICATION_TYPE_SIMPLE, id, u"title", u"message", ui::ImageModel(),
      /*display_source=*/std::u16string(), GURL(), NotifierId(),
      RichNotificationData(), /*delegate=*/nullptr));
  message_view()->set_notification_id(id);

  DestroyOnButtonPressObserver observer(
      base::BindOnce(&MessageViewTest::DestroyWidget, base::Unretained(this)));
  message_view()->AddObserver(&observer);

  message_view()->OnSlideOut();

  EXPECT_EQ(nullptr, message_view());
  EXPECT_EQ(id, observer.observed_id());
  EXPECT_FALSE(observer.slide_out_called());
  EXPECT_FALSE(MessageCenter::Get()->FindPopupNotificationById(id));
}

TEST_F(MessageViewTest,
       UpdateWithNotificationWhenUpdatedNameCallbackDestroysView) {
  message_view()->SetUpdatedNameCallback(base::BindRepeating(
      [](MessageViewTest* test, bool) { test->DestroyWidget(); },
      base::Unretained(this)));

  Notification updated_notification(
      NOTIFICATION_TYPE_SIMPLE, "id", u"updated title", u"updated message",
      ui::ImageModel(), /*display_source=*/std::u16string(), GURL(),
      NotifierId(), RichNotificationData(), /*delegate=*/nullptr);
  message_view()->UpdateWithNotification(updated_notification);

  EXPECT_EQ(nullptr, message_view());
}

}  // namespace message_center
