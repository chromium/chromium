// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/notification_example.h"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/sequenced_task_runner.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkPaint.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/image/image.h"
#include "ui/message_center/message_center.h"
#include "ui/message_center/public/cpp/notification.h"
#include "ui/message_center/public/cpp/notification_delegate.h"
#include "ui/message_center/public/cpp/notification_types.h"
#include "ui/message_center/public/cpp/notifier_id.h"
#include "ui/message_center/views/notification_view.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/examples/example_layout.h"
#include "ui/views/examples/examples_color_id.h"
#include "ui/views/examples/grit/views_examples_resources.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/metadata/view_factory.h"
#include "url/gurl.h"

namespace {

constexpr char kNotificationId[] = "id";

gfx::Image CreateTestImage(const gfx::Size& size,
                           const ui::ColorProvider* provider) {
  // Equivalent to gfx::test::CreateBitmap(), inlined to avoid depending on
  // //ui/gfx:test_support. That target pulls the //base/test:test_support
  // static library into this component, and because Chromium links with
  // -ObjC its Objective-C classes (e.g. MockCrApp) then end up duplicated in
  // every binary that also links //base/test:test_support directly.
  SkBitmap bitmap;
  bitmap.allocN32Pixels(size.width(), size.height());
  bitmap.eraseColor(SK_ColorTRANSPARENT);
  SkCanvas canvas(bitmap);
  SkScalar radius = std::min(size.width(), size.height()) * SK_ScalarHalf;
  SkPaint paint;
  paint.setColor(provider->GetColor(
      views::examples::ExamplesColorIds::kColorNotificationExampleImage));
  paint.setStyle(SkPaint::kFill_Style);
  paint.setAntiAlias(true);
  canvas.drawCircle(radius, radius, radius, paint);
  return gfx::Image::CreateFrom1xBitmap(bitmap);
}

}  // namespace

namespace views::examples {

NotificationExample::NotificationExample() {
  message_center::MessageCenter::Initialize();
  message_center_observer_.Observe(message_center::MessageCenter::Get());
}

NotificationExample::~NotificationExample() {
  message_center_observer_.Reset();
  message_center::MessageCenter::Shutdown();
  observer_.Reset();
}

void NotificationExample::CreateExampleView(View* container) {
  Builder<View>(container)
      .AddChild(
          CreateExampleLayout()
              .CopyAddressTo(&notification_parent_)
              .AddChild(Builder<BoxLayoutView>()
                            .CopyAddressTo(&removed_row_)
                            .SetVisible(false)
                            .SetBetweenChildSpacing(
                                LayoutProvider::Get()->GetDistanceMetric(
                                    DISTANCE_RELATED_CONTROL_HORIZONTAL))
                            .SetCrossAxisAlignment(
                                BoxLayout::CrossAxisAlignment::kCenter)
                            .AddChildren(
                                Builder<Label>().SetText(
                                    u"The notification was closed or blocked."),
                                Builder<MdTextButton>()
                                    .SetText(u"Show notification")
                                    .SetCallback(base::BindRepeating(
                                        &NotificationExample::ShowNotification,
                                        base::Unretained(this))))))
      .BuildChildren();
  observer_.Observe(container);
}

void NotificationExample::OnViewAddedToWidget(View* observed_view) {
  ShowNotification();
}

void NotificationExample::OnViewIsDeleting(View* observed_view) {
  observer_.Reset();
  // These views are descendants of the container being deleted.
  notification_parent_ = nullptr;
  notification_view_ = nullptr;
  removed_row_ = nullptr;
}

void NotificationExample::OnNotificationRemoved(
    const std::string& notification_id,
    bool by_user) {
  if (notification_id != kNotificationId) {
    return;
  }
  // The notification view may be handling the event that removed the
  // notification, so delete it later.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&NotificationExample::RemoveNotificationView,
                                weak_ptr_factory_.GetWeakPtr()));
}

void NotificationExample::ShowNotification() {
  if (notification_view_) {
    return;
  }
  removed_row_->SetVisible(false);
  auto* const cp = notification_parent_->GetColorProvider();
  message_center::RichNotificationData data;
  data.settings_button_handler = message_center::SettingsButtonHandler::INLINE;
  message_center::Notification notification(
      message_center::NOTIFICATION_TYPE_SIMPLE, kNotificationId, u"Title",
      u"Message",
      ui::ImageModel::FromImage(CreateTestImage(gfx::Size(80, 80), cp)),
      std::u16string(), GURL(),
      message_center::NotifierId(
          GURL(), l10n_util::GetStringUTF16(IDS_NOTIFICATION_TITLE_LABEL),
          /*web_app_id=*/std::nullopt),
      data, base::MakeRefCounted<message_center::NotificationDelegate>());
  notification.SetSmallImage(CreateTestImage(gfx::Size(16, 16), cp));
  notification.SetImage(CreateTestImage(gfx::Size(320, 240), cp));
  std::vector<message_center::ButtonInfo> buttons = {
      message_center::ButtonInfo(u"No-op"),
      message_center::ButtonInfo(u"Text input")};
  buttons[1].placeholder = u"Placeholder";
  notification.set_buttons(buttons);
  message_center::MessageCenter::Get()->AddNotification(
      std::make_unique<message_center::Notification>(notification));
  notification_view_ = notification_parent_->AddChildView(
      std::make_unique<message_center::NotificationView>(notification));
}

void NotificationExample::RemoveNotificationView() {
  if (!notification_view_) {
    return;
  }
  notification_parent_->RemoveChildViewT(
      notification_view_.ExtractAsDangling());
  removed_row_->SetVisible(true);
}

}  // namespace views::examples
