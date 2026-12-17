// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_VIEWS_EXAMPLES_NOTIFICATION_EXAMPLE_H_
#define UI_VIEWS_EXAMPLES_NOTIFICATION_EXAMPLE_H_

#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "ui/views/examples/example_base.h"
#include "ui/views/view.h"
#include "ui/views/view_observer.h"

namespace views::examples {

class VIEWS_EXAMPLES_EXPORT NotificationExample : public ExampleBase,
                                                  public ViewObserver {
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

 private:
  base::ScopedObservation<View, ViewObserver> observer_{this};

  // The view that the notification is added to once the container is in a
  // widget (the notification needs the widget's color provider).
  raw_ptr<View> notification_parent_ = nullptr;
};

}  // namespace views::examples

#endif  // UI_VIEWS_EXAMPLES_NOTIFICATION_EXAMPLE_H_
