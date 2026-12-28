// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_VIEWS_EXAMPLES_NOTIFICATION_EXAMPLE_H_
#define UI_VIEWS_EXAMPLES_NOTIFICATION_EXAMPLE_H_

#include <string>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "ui/message_center/message_center_observer.h"
#include "ui/views/examples/example_base.h"
#include "ui/views/view.h"
#include "ui/views/view_observer.h"

namespace message_center {
class MessageCenter;
class NotificationView;
}  // namespace message_center

namespace views::examples {

class VIEWS_EXAMPLES_EXPORT NotificationExample
    : public ExampleBase,
      public ViewObserver,
      public message_center::MessageCenterObserver {
 public:
  NotificationExample();
  NotificationExample(const NotificationExample&) = delete;
  NotificationExample& operator=(const NotificationExample&) = delete;
  ~NotificationExample() override;

  // ExampleBase:
  void CreateExampleView(View* container) override;

  // ViewObserver:
  void OnViewAddedToWidget(View* observed_view) override;
  void OnViewIsDeleting(View* observed_view) override;

  // message_center::MessageCenterObserver:
  void OnNotificationRemoved(const std::string& notification_id,
                             bool by_user) override;

 private:
  friend class NotificationExampleTest;

  // Adds the notification to the message center and shows a view for it.
  void ShowNotification();

  // Replaces the view of the removed notification with `removed_row_`.
  void RemoveNotificationView();

  base::ScopedObservation<View, ViewObserver> observer_{this};
  base::ScopedObservation<message_center::MessageCenter,
                          message_center::MessageCenterObserver>
      message_center_observer_{this};

  // The view that the notification is added to once the container is in a
  // widget (the notification needs the widget's color provider).
  raw_ptr<View> notification_parent_ = nullptr;

  raw_ptr<message_center::NotificationView> notification_view_ = nullptr;

  // Shown instead of the notification after the notification is closed or
  // blocked, with a button that shows it again.
  raw_ptr<View> removed_row_ = nullptr;

  base::WeakPtrFactory<NotificationExample> weak_ptr_factory_{this};
};

}  // namespace views::examples

#endif  // UI_VIEWS_EXAMPLES_NOTIFICATION_EXAMPLE_H_
