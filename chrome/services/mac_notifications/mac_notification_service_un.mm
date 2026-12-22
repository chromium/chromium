// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/services/mac_notifications/mac_notification_service_un.h"

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <UserNotifications/UserNotifications.h>

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

#include "base/apple/bundle_locations.h"
#include "base/apple/foundation_util.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_file.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/mac/mac_util.h"
#include "base/memory/ref_counted_memory.h"
#include "base/memory/scoped_refptr.h"
#include "base/no_destructor.h"
#include "base/strings/sys_string_conversions.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/types/optional_util.h"
#include "chrome/common/notifications/notification_constants.h"
#include "chrome/common/notifications/notification_operation.h"
#import "chrome/services/mac_notifications/mac_notification_service_utils.h"
#include "chrome/services/mac_notifications/public/cpp/mac_notification_metrics.h"
#include "chrome/services/mac_notifications/un_user_notifications_spi.h"
#include "chrome/services/mac_notifications/unnotification_metrics.h"
#include "ui/gfx/image/image.h"
#include "url/origin.h"

@interface AlertUNNotificationCenterDelegate
    : NSObject <UNUserNotificationCenterDelegate>
- (instancetype)initWithActionHandler:
    (base::RepeatingCallback<
        void(mac_notifications::mojom::NotificationActionInfoPtr)>)handler
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;
- (bool)recentlyHandledClickAction;
@end

namespace {

base::RepeatingClosure& GetOpenSystemSettingsCallbackOverride() {
  static base::NoDestructor<base::RepeatingClosure> callback;
  return *callback;
}

NotificationOperation GetNotificationOperationFromAction(
    NSString* actionIdentifier) {
  if ([actionIdentifier isEqual:UNNotificationDismissActionIdentifier] ||
      [actionIdentifier
          isEqualToString:mac_notifications::kNotificationCloseButtonTag]) {
    return NotificationOperation::kClose;
  }
  if ([actionIdentifier isEqual:UNNotificationDefaultActionIdentifier] ||
      [actionIdentifier
          isEqualToString:mac_notifications::kNotificationButtonOne] ||
      [actionIdentifier
          isEqualToString:mac_notifications::kNotificationButtonTwo]) {
    return NotificationOperation::kClick;
  }
  if ([actionIdentifier
          isEqualToString:mac_notifications::kNotificationSettingsButtonTag]) {
    return NotificationOperation::kSettings;
  }
  NOTREACHED();
}

int GetActionButtonIndexFromAction(NSString* actionIdentifier) {
  if ([actionIdentifier
          isEqualToString:mac_notifications::kNotificationButtonOne]) {
    return 0;
  }
  if ([actionIdentifier
          isEqualToString:mac_notifications::kNotificationButtonTwo]) {
    return 1;
  }
  return kNotificationInvalidButtonIndex;
}

std::optional<std::u16string> GetReplyFromResponse(
    UNNotificationResponse* response) {
  if (![response isKindOfClass:[UNTextInputNotificationResponse class]])
    return std::nullopt;
  auto* textResponse = static_cast<UNTextInputNotificationResponse*>(response);
  return base::SysNSStringToUTF16(textResponse.userText);
}

// Writes `icon` as a PNG to a temporary file and returns it, or an empty
// `ScopedTempFile` on failure.
base::ScopedTempFile WriteNotificationIconToTempFile(const gfx::Image& icon) {
  scoped_refptr<base::RefCountedMemory> data = icon.As1xPNGBytes();
  if (!data || data->size() == 0) {
    return base::ScopedTempFile();
  }

  base::ScopedTempFile temp_file;
  if (!temp_file.Create()) {
    return base::ScopedTempFile();
  }

  if (!base::WriteFile(temp_file.path(), *data)) {
    return base::ScopedTempFile();
  }

  return temp_file;
}

bool IsAttachmentError(NSError* _Nullable error) {
  if (!error || ![error.domain isEqualToString:UNErrorDomain]) {
    return false;
  }
  switch (error.code) {
    case UNErrorCodeAttachmentInvalidURL:
    case UNErrorCodeAttachmentUnrecognizedType:
    case UNErrorCodeAttachmentInvalidFileSize:
    case UNErrorCodeAttachmentNotInDataStore:
    case UNErrorCodeAttachmentMoveIntoDataStoreFailed:
    case UNErrorCodeAttachmentCorrupt:
      return true;
    default:
      return false;
  }
}

}  // namespace

namespace mac_notifications {

struct MacNotificationServiceUN::PendingDelivery {
  std::string notification_id;
  bool replace_content = false;
  UNMutableNotificationContent* __strong content;
  base::ScopedTempFile icon_file;
  bool is_retry_without_attachment = false;
  DisplayNotificationCallback callback;
};

// static
constexpr base::TimeDelta MacNotificationServiceUN::kSynchronizationInterval;

MacNotificationServiceUN::MacNotificationServiceUN(
    mojo::PendingRemote<mojom::MacNotificationActionHandler> handler,
    base::RepeatingCallback<void(mojom::PermissionStatus)>
        permission_status_changed_callback,
    UNUserNotificationCenter* notification_center)
    : action_handler_(std::move(handler)),
      notification_center_(notification_center),
      category_manager_(notification_center),
      permission_status_changed_callback_(
          std::move(permission_status_changed_callback)),
      binding_(this) {
  delegate_ = [[AlertUNNotificationCenterDelegate alloc]
      initWithActionHandler:base::BindRepeating(
                                &MacNotificationServiceUN::OnNotificationAction,
                                weak_factory_.GetWeakPtr())];
  notification_center_.delegate = delegate_;

  // Query current notification settings and authorization status.
  SynchronizePermissionStatus(/*log_result=*/true);

  // Re-query the authorization status whenever the app becomes active, as the
  // user might have changed it in System Settings while the app was inactive.
  base::RepeatingCallback<void(NSNotification*)> on_did_become_active =
      base::IgnoreArgs<NSNotification*>(
          base::BindPostTaskToCurrentDefault(base::BindRepeating(
              &MacNotificationServiceUN::OnApplicationDidBecomeActive,
              weak_factory_.GetWeakPtr())));
  did_become_active_observer_ = [NSNotificationCenter.defaultCenter
      addObserverForName:NSApplicationDidBecomeActiveNotification
                  object:nil
                   queue:nil
              usingBlock:base::CallbackToBlock(on_did_become_active)];

  // Schedule a timer to regularly check for any closed notifications and
  // updates to the current notification settings.
  ScheduleSynchronizeNotifications();

  // Initialize currently displayed notifications as we might have been
  // restarted after a crash and want to continue managing shown notifications.
  // Note that this works even if this app doesn't have (or no longer has)
  // notifications permission with the OS, so it is safe to kick this off
  // regardless of the current permission state.
  InitializeDeliveredNotifications();
}

MacNotificationServiceUN::~MacNotificationServiceUN() {
  [NSNotificationCenter.defaultCenter
      removeObserver:did_become_active_observer_];
  [notification_center_ setDelegate:nil];
}

void MacNotificationServiceUN::Bind(
    mojo::PendingReceiver<mojom::MacNotificationService> service) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Only bind the mojo receiver after initialization is done to ensure we have
  // all required state available before handling mojo messages.
  if (!finished_initialization_) {
    // If two Bind calls happen before initialization finishes, this will
    // replace the existing `after_initialization_callback_`, which is
    // consistent with `Bind()`s contract that only the last binding is
    // ever active. The browser process will only re-connect after a previous
    // connection was confirmed to be idle, so this should never miss any
    // important mojo calls.
    after_initialization_callback_ = base::BindOnce(
        [](mojo::Receiver<mojom::MacNotificationService>* receiver,
           mojo::PendingReceiver<mojom::MacNotificationService>
               pending_receiver) {
          receiver->Bind(std::move(pending_receiver));
        },
        base::Unretained(&binding_), std::move(service));
    return;
  }
  binding_.reset();
  binding_.Bind(std::move(service));
}

void MacNotificationServiceUN::DisplayNotification(
    mojom::NotificationPtr notification,
    DisplayNotificationCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::string notification_id = DeriveMacNotificationId(notification->meta->id);
  // Fail fast when OS notification permission is undecided (`kPromptPending`
  // or `kNotDetermined`). On macOS, `addNotificationRequest:` completes with
  // `error == nil` while `usernoted` silently drops the notification whenever
  // `authorizationStatus == UNAuthorizationStatusNotDetermined`, and an app in
  // `UNAuthorizationStatusNotDetermined` does not appear in System Settings
  // until `RequestPermission()` is called on this service. (By contrast, when
  // `last_permission_status_ == kDenied`, we still attempt delivery in case the
  // user re-enabled notifications in System Settings while the app was in the
  // background.)
  if (MaybeFailDisplayForUndecidedPermission(notification_id, callback)) {
    return;
  }

  ++in_flight_display_notifications_;
  callback = std::move(callback).Then(base::BindOnce(
      [](base::WeakPtr<MacNotificationServiceUN> service) {
        if (service) {
          DCHECK_CALLED_ON_VALID_SEQUENCE(service->sequence_checker_);
          CHECK_GT(service->in_flight_display_notifications_, 0u);
          --service->in_flight_display_notifications_;
        }
      },
      weak_factory_.GetWeakPtr()));

  // If this notification is not set to renotify, and we think it is currently
  // displayed already, we need to synchronize displayed notifications to make
  // sure if it is still visible or not. Otherwise attempting to just replace
  // the contents of the notifications might incorrectly not cause the
  // notification to be delivered.
  auto existing = delivered_notifications_.find(notification_id);
  if (!notification->renotify && existing != delivered_notifications_.end()) {
    // Cleared when `DoDisplayNotification` overwrites this entry.
    existing->second.is_being_replaced = true;
    SynchronizeNotifications(base::BindOnce(
        &MacNotificationServiceUN::DoDisplayNotification,
        base::Unretained(this), std::move(notification), std::move(callback)));
    return;
  }

  DoDisplayNotification(std::move(notification), std::move(callback));
}

void MacNotificationServiceUN::DoDisplayNotification(
    mojom::NotificationPtr notification,
    DisplayNotificationCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::string notification_id = DeriveMacNotificationId(notification->meta->id);
  // Re-check after the asynchronous `SynchronizeNotifications()` hop for
  // `renotify = false` replacements, in case a permission prompt started or
  // permissions were reset while synchronization was in flight.
  if (MaybeFailDisplayForUndecidedPermission(notification_id, callback)) {
    return;
  }

  UNMutableNotificationContent* content =
      [[UNMutableNotificationContent alloc] init];

  content.title = base::SysUTF16ToNSString(notification->title);
  content.subtitle = base::SysUTF16ToNSString(notification->subtitle);
  content.body = base::SysUTF16ToNSString(notification->body);
  content.userInfo = GetMacNotificationUserInfo(notification);

  NSString* notification_id_ns = base::SysUTF8ToNSString(notification_id);

  // Keep track of delivered notifications to detect when they get closed.
  bool is_new_notification = false;
  std::tie(std::ignore, is_new_notification) =
      delivered_notifications_.insert_or_assign(
          notification_id,
          DeliveredNotification{.meta = notification->meta.Clone(),
                                .pending_content = content});

  NotificationCategoryManager::Buttons buttons;
  for (const auto& button : notification->buttons)
    buttons.emplace_back(button->title, button->placeholder);

  NSString* category_id = category_manager_.GetOrCreateCategory(
      notification_id, buttons, notification->show_settings_button);
  content.categoryIdentifier = category_id;

  base::ScopedTempFile icon_file;
  if (!notification->icon.isNull()) {
    icon_file = WriteNotificationIconToTempFile(gfx::Image(notification->icon));
    if (icon_file) {
      // Canonicalize the path (for example resolving `/var` -> `/private/var`)
      // as `UNUserNotificationCenter` issues a sandbox extension for the
      // attachment URL via `sandbox_extension_issue_file`, which requires a
      // canonical realpath.
      NSURL* url = base::apple::FilePathToNSURL(
          base::MakeAbsoluteFilePath(icon_file.path()));
      // Since the temporary file is saved without a .png extension, |options|
      // is used to tell the system that the file is of type PNG.
      NSDictionary* options =
          @{UNNotificationAttachmentOptionsTypeHintKey : UTTypePNG.identifier};

      UNNotificationAttachment* attachment =
          url ? [UNNotificationAttachment
                    attachmentWithIdentifier:notification_id_ns
                                         URL:url
                                     options:options
                                       error:nil]
              : nil;

      if (attachment != nil) {
        [content setAttachments:@[ attachment ]];
      } else {
        icon_file.Reset();
      }
    }
  }

  // This uses a private API to prevent notifications from dismissing after
  // clicking on them. This only affects the default action though, other action
  // buttons will still dismiss the notification on click.
  if ([content respondsToSelector:@selector
               (shouldPreventNotificationDismissalAfterDefaultAction)]) {
    [content setValue:@YES
               forKey:@"shouldPreventNotificationDismissalAfterDefaultAction"];
  }
  // This uses another private API to prevent the default action from forcing
  // the app shim into the foreground. We only want the app shim to get focus
  // when we explicitly ask it to, rather than on any notification click.
  if ([content respondsToSelector:@selector(shouldBackgroundDefaultAction)]) {
    [content setValue:@YES forKey:@"shouldBackgroundDefaultAction"];
  }

  // If the renotify is not set try to replace the notification silently.
  bool should_replace = !notification->renotify;
  bool can_replace = [notification_center_
      respondsToSelector:@selector
      (replaceContentForRequestWithIdentifier:
                           replacementContent:completionHandler:)];
  bool replace_content = should_replace && can_replace && !is_new_notification;
  DeliverNotificationContent({.notification_id = std::move(notification_id),
                              .replace_content = replace_content,
                              .content = content,
                              .icon_file = std::move(icon_file),
                              .callback = std::move(callback)});
}

bool MacNotificationServiceUN::MaybeFailDisplayForUndecidedPermission(
    const std::string& notification_id,
    DisplayNotificationCallback& callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::optional<mojom::DisplayNotificationResult> result;
  if (is_permission_prompt_pending_ ||
      last_permission_status_ == mojom::PermissionStatus::kPromptPending) {
    result = mojom::DisplayNotificationResult::kPermissionPromptPending;
  } else if (last_permission_status_ ==
             mojom::PermissionStatus::kNotDetermined) {
    result = mojom::DisplayNotificationResult::kPermissionNotDetermined;
  }
  if (!result.has_value()) {
    return false;
  }

  auto it = delivered_notifications_.find(notification_id);
  if (it != delivered_notifications_.end() && !it->second.pending_content) {
    [notification_center_ removeDeliveredNotificationsWithIdentifiers:@[
      base::SysUTF8ToNSString(notification_id)
    ]];
  }
  OnNotificationsClosed({notification_id});
  std::move(callback).Run(*result);
  return true;
}

void MacNotificationServiceUN::DeliverNotificationContent(
    PendingDelivery delivery) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  NSString* notification_id_ns =
      base::SysUTF8ToNSString(delivery.notification_id);
  UNMutableNotificationContent* content = delivery.content;
  bool replace_content = delivery.replace_content;
  auto completion_block =
      base::CallbackToBlock(base::BindPostTaskToCurrentDefault(
          base::BindOnce(&MacNotificationServiceUN::OnNotificationDelivered,
                         weak_factory_.GetWeakPtr(), std::move(delivery))));
  if (replace_content) {
    // If the notification has been delivered before, it will get updated in the
    // notification center. We should only call this if the notification is
    // currently displayed, as this method will not deliver a notification that
    // isn't already delivered.
    [notification_center_
        replaceContentForRequestWithIdentifier:notification_id_ns
                            replacementContent:content
                             completionHandler:completion_block];
  } else {
    UNNotificationRequest* request =
        [UNNotificationRequest requestWithIdentifier:notification_id_ns
                                             content:content
                                             trigger:nil];
    [notification_center_ addNotificationRequest:request
                           withCompletionHandler:completion_block];
  }
}

void MacNotificationServiceUN::OnNotificationDelivered(PendingDelivery delivery,
                                                       NSError* error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  mac_notifications::LogUNNotificationAddRequestResult(
      error, delivery.is_retry_without_attachment);
  // Delete the temporary icon file now that UNUserNotificationCenter has
  // finished reading (or failing to attach) it.
  delivery.icon_file.Reset();

  // If the notification was closed or overwritten by a newer
  // `DisplayNotification` call with the same ID while this delivery request was
  // in flight, do not retry attachments, but still query settings and report
  // the actual delivery result.
  auto it = delivered_notifications_.find(delivery.notification_id);
  if (it != delivered_notifications_.end() &&
      it->second.pending_content == delivery.content) {
    // If `UNUserNotificationCenter` rejected the icon attachment, retry once
    // without attachments so the notification text is still delivered.
    if (!delivery.is_retry_without_attachment && IsAttachmentError(error) &&
        delivery.content.attachments.count > 0) {
      delivery.content = [delivery.content mutableCopy];
      [delivery.content setAttachments:@[]];
      delivery.is_retry_without_attachment = true;
      it->second.pending_content = delivery.content;
      DeliverNotificationContent(std::move(delivery));
      return;
    }
  }

  // Always query `getNotificationSettingsWithCompletionHandler:` rather than
  // assuming `!error` means `UNAuthorizationStatusAuthorized`: macOS
  // `addNotificationRequest:` only returns `UNErrorCodeNotificationsNotAllowed`
  // when `authorizationStatus == UNAuthorizationStatusDenied`, and completes
  // with `error == nil` while silently dropping the notification when
  // `authorizationStatus == UNAuthorizationStatusNotDetermined` (e.g. if OS
  // permissions were reset externally while `last_permission_status_` was
  // `kGranted`).
  __block auto on_got_settings =
      base::BindPostTaskToCurrentDefault(base::BindOnce(
          &MacNotificationServiceUN::OnNotificationDeliveredWithStatus,
          weak_factory_.GetWeakPtr(), std::move(delivery), error != nil));
  [notification_center_ getNotificationSettingsWithCompletionHandler:^(
                            UNNotificationSettings* _Nonnull settings) {
    std::move(on_got_settings).Run(settings.authorizationStatus);
  }];
}

void MacNotificationServiceUN::OnNotificationDeliveredWithStatus(
    PendingDelivery delivery,
    bool has_error,
    UNAuthorizationStatus status) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  OnGotAuthorizationStatus(status);
  CHECK(last_permission_status_.has_value());

  auto it = delivered_notifications_.find(delivery.notification_id);
  if (it != delivered_notifications_.end() &&
      it->second.pending_content == delivery.content) {
    it->second.pending_content = nil;
    if ((has_error && !delivery.replace_content) ||
        *last_permission_status_ != mojom::PermissionStatus::kGranted) {
      // A failed `addNotificationRequest:` (including a `renotify = true`
      // replacement, where `SynchronizeNotifications()` was skipped and the
      // browser has already overwritten the NotificationDatabase row), or any
      // delivery where OS permission is no longer granted (where `usernoted`
      // either silently drops the notification when `NotDetermined` or has
      // cleared delivered notifications when `Denied`), means the notification
      // is not on screen. Stop tracking it so `SynchronizeNotifications()`
      // does not report a phantom user close. A failed in-place
      // `replace_content` when permission is still granted leaves the
      // existing notification on screen.
      OnNotificationsClosed({delivery.notification_id});
    }
  }

  switch (*last_permission_status_) {
    case mojom::PermissionStatus::kNotDetermined:
      std::move(delivery.callback)
          .Run(mojom::DisplayNotificationResult::kPermissionNotDetermined);
      return;
    case mojom::PermissionStatus::kPromptPending:
      std::move(delivery.callback)
          .Run(mojom::DisplayNotificationResult::kPermissionPromptPending);
      return;
    case mojom::PermissionStatus::kDenied:
      std::move(delivery.callback)
          .Run(mojom::DisplayNotificationResult::kPermissionDenied);
      return;
    case mojom::PermissionStatus::kGranted:
      std::move(delivery.callback)
          .Run(has_error ? mojom::DisplayNotificationResult::kDeliveryFailed
                         : mojom::DisplayNotificationResult::kSuccess);
      return;
  }
}

void MacNotificationServiceUN::GetDisplayedNotifications(
    mojom::ProfileIdentifierPtr profile,
    const std::optional<GURL>& origin,
    GetDisplayedNotificationsCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  mojom::ProfileIdentifierPtr profile_filter = profile.Clone();
  GetDeliveredNotifications(
      std::move(profile), base::OptionalToPtr(origin),
      base::BindOnce(
          [](base::WeakPtr<MacNotificationServiceUN> service,
             mojom::ProfileIdentifierPtr profile,
             const std::optional<GURL>& origin,
             std::vector<mojom::NotificationIdentifierPtr> notifications) {
            if (service) {
              service->AddInFlightNotifications(
                  profile.get(), base::OptionalToPtr(origin), notifications);
            }
            return notifications;
          },
          weak_factory_.GetWeakPtr(), std::move(profile_filter), origin)
          .Then(std::move(callback)));
}

void MacNotificationServiceUN::GetDeliveredNotifications(
    mojom::ProfileIdentifierPtr profile,
    const GURL* origin,
    GetDisplayedNotificationsCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // To avoid the cached permission status from going too stale, poll the
  // current status when getting displayed notifications.
  SynchronizePermissionStatus(/*log_result=*/false);

  // Move |callback| into block storage so we can use it from the block below.
  __block GetDisplayedNotificationsCallback block_callback =
      std::move(callback);

  // Note: |profile| might be null if we want all notifications.
  NSString* profile_id = profile ? base::SysUTF8ToNSString(profile->id) : nil;
  bool incognito = profile && profile->incognito;
  __block std::optional<GURL> block_origin = base::OptionalFromPtr(origin);

  // We need to call |callback| on the same sequence as this method is called.
  scoped_refptr<base::SequencedTaskRunner> task_runner =
      base::SequencedTaskRunner::GetCurrentDefault();

  [notification_center_ getDeliveredNotificationsWithCompletionHandler:^(
                            NSArray<UNNotification*>* _Nonnull toasts) {
    std::vector<mojom::NotificationIdentifierPtr> notifications;

    for (UNNotification* toast in toasts) {
      NSDictionary* user_info = toast.request.content.userInfo;
      NSString* toast_id = [user_info objectForKey:kNotificationId];
      NSString* toast_profile_id =
          [user_info objectForKey:kNotificationProfileId];
      bool toast_incognito =
          [[user_info objectForKey:kNotificationIncognito] boolValue];

      if (!profile_id || ([profile_id isEqualToString:toast_profile_id] &&
                          incognito == toast_incognito)) {
        NSString* toast_origin_url =
            [user_info objectForKey:kNotificationOrigin];
        GURL toast_origin = GURL(base::SysNSStringToUTF8(toast_origin_url));
        if (!block_origin.has_value() ||
            url::IsSameOriginWith(toast_origin, *block_origin)) {
          auto profile_identifier = mojom::ProfileIdentifier::New(
              base::SysNSStringToUTF8(toast_profile_id), toast_incognito);
          notifications.push_back(mojom::NotificationIdentifier::New(
              base::SysNSStringToUTF8(toast_id),
              std::move(profile_identifier)));
        }
      }
    }

    task_runner->PostTask(FROM_HERE, base::BindOnce(std::move(block_callback),
                                                    std::move(notifications)));
  }];
}

void MacNotificationServiceUN::AddInFlightNotifications(
    const mojom::ProfileIdentifier* profile,
    const GURL* origin,
    std::vector<mojom::NotificationIdentifierPtr>& notifications) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  for (const auto& [notification_id, notification] : delivered_notifications_) {
    if (!notification.pending_content && !notification.is_being_replaced) {
      continue;
    }
    if (profile && *notification.meta->id->profile != *profile) {
      continue;
    }
    if (origin &&
        !url::IsSameOriginWith(notification.meta->origin_url, *origin)) {
      continue;
    }
    if (std::ranges::contains(notifications, notification.meta->id)) {
      continue;
    }
    notifications.push_back(notification.meta->id.Clone());
  }
}

void MacNotificationServiceUN::CloseNotification(
    mojom::NotificationIdentifierPtr identifier) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::string notification_id = DeriveMacNotificationId(identifier);
  NSString* notification_id_ns = base::SysUTF8ToNSString(notification_id);
  [notification_center_
      removeDeliveredNotificationsWithIdentifiers:@[ notification_id_ns ]];
  OnNotificationsClosed({notification_id});
}

void MacNotificationServiceUN::CloseNotificationsForProfile(
    mojom::ProfileIdentifierPtr profile) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  NSString* profile_id = base::SysUTF8ToNSString(profile->id);
  bool incognito = profile->incognito;

  __block auto closed_callback = base::BindPostTaskToCurrentDefault(
      base::BindOnce(&MacNotificationServiceUN::OnNotificationsClosed,
                     weak_factory_.GetWeakPtr()));
  // Make a local copy of `notification_center_` to avoid implicitly capturing
  // `this` in the objective-c block below.
  auto* notification_center = notification_center_;

  [notification_center_ getDeliveredNotificationsWithCompletionHandler:^(
                            NSArray<UNNotification*>* _Nonnull toasts) {
    NSMutableArray* identifiers = [[NSMutableArray alloc] init];
    std::vector<std::string> closed_notification_ids;

    for (UNNotification* toast in toasts) {
      NSDictionary* user_info = toast.request.content.userInfo;
      NSString* toast_id = toast.request.identifier;
      NSString* toast_profile_id =
          [user_info objectForKey:kNotificationProfileId];
      bool toast_incognito =
          [[user_info objectForKey:kNotificationIncognito] boolValue];

      if ([profile_id isEqualToString:toast_profile_id] &&
          incognito == toast_incognito) {
        [identifiers addObject:toast_id];
        closed_notification_ids.push_back(base::SysNSStringToUTF8(toast_id));
      }
    }

    [notification_center
        removeDeliveredNotificationsWithIdentifiers:identifiers];
    std::move(closed_callback).Run(closed_notification_ids);
  }];
}

void MacNotificationServiceUN::CloseAllNotifications() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  [notification_center_ removeAllDeliveredNotifications];
  category_manager_.ReleaseAllCategories();
  delivered_notifications_.clear();
}

void MacNotificationServiceUN::OkayToTerminateService(
    OkayToTerminateServiceCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!pending_permission_requests_.empty()) {
    std::move(callback).Run(false);
    return;
  }

  GetDisplayedNotifications(
      /*profile=*/nullptr, /*origin=*/std::nullopt,
      base::BindOnce(
          [](base::WeakPtr<MacNotificationServiceUN> service,
             std::vector<mojom::NotificationIdentifierPtr> notifications) {
            if (service) {
              DCHECK_CALLED_ON_VALID_SEQUENCE(service->sequence_checker_);
              if (!service->pending_permission_requests_.empty() ||
                  service->in_flight_display_notifications_ > 0) {
                return false;
              }
            }
            return notifications.empty();
          },
          weak_factory_.GetWeakPtr())
          .Then(std::move(callback)));
}

bool MacNotificationServiceUN::DidRecentlyHandleClickAction() const {
  return [delegate_ recentlyHandledClickAction];
}

void MacNotificationServiceUN::RequestPermission(
    RequestPermissionCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // If there already is a pending permission request, just add the callback to
  // the list of callbacks to run when the request completes. If the macOS
  // permission prompt is currently showing, also (re-)open System Settings to
  // bring the app's notification settings to the front.
  pending_permission_requests_.push_back(std::move(callback));
  if (pending_permission_requests_.size() > 1) {
    if (is_permission_prompt_pending_) {
      OpenSystemSettings();
    }
    return;
  }

  // First query current permission state, to distinguish previously
  // granted/denied states from newly grante/denied states.
  auto lambda = [](base::WeakPtr<MacNotificationServiceUN> service,
                   UNAuthorizationStatus status) {
    if (!service) {
      return;
    }
    DCHECK_CALLED_ON_VALID_SEQUENCE(service->sequence_checker_);
    switch (status) {
      case UNAuthorizationStatusDenied:
        service->OpenSystemSettings();
        service->ReportRequestPermissionResult(
            mojom::RequestPermissionResult::kPermissionPreviouslyDenied);
        break;
      case UNAuthorizationStatusAuthorized:
        service->ReportRequestPermissionResult(
            mojom::RequestPermissionResult::kPermissionPreviouslyGranted);
        break;
      default:
        service->DoRequestPermission();
    }
  };
  __block auto block_callback = base::BindPostTaskToCurrentDefault(
      base::BindOnce(lambda, weak_factory_.GetWeakPtr()));
  [notification_center_ getNotificationSettingsWithCompletionHandler:^(
                            UNNotificationSettings* settings) {
    std::move(block_callback).Run(settings.authorizationStatus);
  }];
}

// static
void MacNotificationServiceUN::SetOpenSystemSettingsCallbackForTesting(
    base::RepeatingClosure callback) {
  GetOpenSystemSettingsCallbackOverride() = std::move(callback);
}

void MacNotificationServiceUN::ReportRequestPermissionResult(
    mojom::RequestPermissionResult result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  is_permission_prompt_pending_ = false;
  LogUNNotificationRequestPermissionResult(result);
  std::vector<RequestPermissionCallback> callbacks = std::exchange(
      pending_permission_requests_, std::vector<RequestPermissionCallback>());
  switch (result) {
    using Result = mojom::RequestPermissionResult;
    case Result::kRequestFailed:
      OnGotAuthorizationStatus(UNAuthorizationStatusNotDetermined);
      break;
    case Result::kPermissionGranted:
    case Result::kPermissionPreviouslyGranted:
      OnGotAuthorizationStatus(UNAuthorizationStatusAuthorized);
      break;
    case Result::kPermissionDenied:
    case Result::kPermissionPreviouslyDenied:
      OnGotAuthorizationStatus(UNAuthorizationStatusDenied);
      break;
  }
  for (auto& callback : callbacks) {
    std::move(callback).Run(result);
  }
}

void MacNotificationServiceUN::DoRequestPermission() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  is_permission_prompt_pending_ = true;
  OnGotAuthorizationStatus(UNAuthorizationStatusNotDetermined);

  __block auto block_callback = base::BindPostTaskToCurrentDefault(
      base::BindOnce(&MacNotificationServiceUN::ReportRequestPermissionResult,
                     weak_factory_.GetWeakPtr()));

  UNAuthorizationOptions authOptions = UNAuthorizationOptionAlert |
                                       UNAuthorizationOptionSound |
                                       UNAuthorizationOptionBadge;

  auto resultHandler = ^(BOOL granted, NSError* _Nullable error) {
    // The presence or absence of `error` doesn't say anything about whether the
    // request itself failed. So assume the request always succeeds and only
    // look at `granted` to determine the result.
    auto result = granted ? mojom::RequestPermissionResult::kPermissionGranted
                          : mojom::RequestPermissionResult::kPermissionDenied;
    std::move(block_callback).Run(result);
  };

  [notification_center_ requestAuthorizationWithOptions:authOptions
                                      completionHandler:resultHandler];

  // Besides showing the macOS permission prompt, also open the app's
  // notification settings in macOS System Settings. The macOS prompt is easy
  // to miss, and System Settings gives users a more discoverable place to
  // grant permission.
  //
  // System Settings only lists the app once `usernoted` has processed the
  // authorization request above, so the settings are opened from the
  // completion handler of a `getNotificationSettingsWithCompletionHandler:`
  // call. This is a best-effort heuristic: it relies on
  // `UNUserNotificationCenter` sending both requests to `usernoted` in order
  // over the same serial XPC connection, which is an implementation detail
  // rather than a documented guarantee.
  __block auto open_settings_callback = base::BindPostTaskToCurrentDefault(
      base::BindOnce(&MacNotificationServiceUN::OpenSystemSettings,
                     weak_factory_.GetWeakPtr()));
  [notification_center_ getNotificationSettingsWithCompletionHandler:^(
                            UNNotificationSettings* settings) {
    if (settings.authorizationStatus != UNAuthorizationStatusAuthorized) {
      std::move(open_settings_callback).Run();
    }
  }];
}

void MacNotificationServiceUN::OpenSystemSettings() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (auto& callback = GetOpenSystemSettingsCallbackOverride()) {
    callback.Run();  // IN-TEST
    return;
  }
  base::mac::OpenSystemSettingsPane(
      base::mac::SystemSettingsPane::kNotifications,
      base::apple::MainBundleIdentifier());
}

void MacNotificationServiceUN::InitializeDeliveredNotifications() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  __block auto do_initialize =
      base::BindPostTaskToCurrentDefault(base::BindOnce(
          &MacNotificationServiceUN::DoInitializeDeliveredNotifications,
          weak_factory_.GetWeakPtr()));
  // Make a local copy of `notification_center_` to avoid implicitly capturing
  // `this` in the objective-c block below.
  auto* notification_center = notification_center_;

  [notification_center_ getDeliveredNotificationsWithCompletionHandler:^(
                            NSArray<UNNotification*>* _Nonnull notifications) {
    [notification_center
        getNotificationCategoriesWithCompletionHandler:^(
            NSSet<UNNotificationCategory*>* _Nonnull categories) {
          std::move(do_initialize).Run(notifications, categories);
        }];
  }];
}

void MacNotificationServiceUN::DoInitializeDeliveredNotifications(
    NSArray<UNNotification*>* notifications,
    NSSet<UNNotificationCategory*>* categories) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  for (UNNotification* notification in notifications) {
    auto meta = mac_notifications::GetMacNotificationMetadata(
        notification.request.content.userInfo);
    std::string notification_id = DeriveMacNotificationId(meta->id);
    delivered_notifications_[notification_id] =
        DeliveredNotification{std::move(meta)};
  }

  category_manager_.InitializeExistingCategories(std::move(notifications),
                                                 std::move(categories));

  CHECK(!delivered_notifications_initialized_);
  delivered_notifications_initialized_ = true;
  MaybeFinishInitialization();
}

void MacNotificationServiceUN::MaybeFinishInitialization() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (finished_initialization_ || !delivered_notifications_initialized_ ||
      !last_permission_status_.has_value()) {
    return;
  }
  finished_initialization_ = true;
  if (after_initialization_callback_) {
    std::move(after_initialization_callback_).Run();
  }
}

void MacNotificationServiceUN::ScheduleSynchronizeNotifications() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // base::Unretained is safe in the initial timer callback as the timer is
  // owned by |this|. We use a weak ptr in the final result callback as that
  // might be called by the system after |this| got deleted.
  synchronize_displayed_notifications_timer_.Start(
      FROM_HERE, kSynchronizationInterval,
      base::BindRepeating(&MacNotificationServiceUN::SynchronizeNotifications,
                          base::Unretained(this), base::DoNothing()));
}

void MacNotificationServiceUN::SynchronizeNotifications(
    base::OnceClosure done) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  synchronize_notifications_done_callbacks_.push_back(std::move(done));
  if (is_synchronizing_notifications_) {
    return;
  }
  is_synchronizing_notifications_ = true;
  // Query raw OS-delivered notifications rather than
  // `GetDisplayedNotifications()` so `DoSynchronizeNotifications()` can detect
  // when a previously delivered notification (including one with
  // `is_being_replaced` set) was dismissed from macOS Notification Center.
  GetDeliveredNotifications(
      /*profile=*/nullptr, /*origin=*/nullptr,
      base::BindOnce(&MacNotificationServiceUN::DoSynchronizeNotifications,
                     weak_factory_.GetWeakPtr()));
}

void MacNotificationServiceUN::DoSynchronizeNotifications(
    std::vector<mojom::NotificationIdentifierPtr> notifications) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(is_synchronizing_notifications_);
  base::flat_map<std::string, DeliveredNotification> remaining_notifications;

  for (const auto& identifier : notifications) {
    std::string notification_id = DeriveMacNotificationId(identifier);
    auto existing = delivered_notifications_.find(notification_id);
    if (existing == delivered_notifications_.end())
      continue;

    remaining_notifications[notification_id] = std::move(existing->second);
    delivered_notifications_.erase(existing);
  }

  auto closed_notifications = std::move(delivered_notifications_);
  delivered_notifications_ = std::move(remaining_notifications);
  std::vector<std::string> closed_notification_ids;

  for (auto& [notification_id, notification] : closed_notifications) {
    if (notification.pending_content) {
      delivered_notifications_[notification_id] = std::move(notification);
      continue;
    }
    closed_notification_ids.push_back(notification_id);
    if (notification.is_being_replaced) {
      continue;
    }
    auto action_info = mojom::NotificationActionInfo::New(
        std::move(notification.meta), NotificationOperation::kClose,
        kNotificationInvalidButtonIndex,
        /*reply=*/std::nullopt);
    action_handler_->OnNotificationAction(std::move(action_info));
  }

  if (!closed_notification_ids.empty())
    OnNotificationsClosed(closed_notification_ids);

  is_synchronizing_notifications_ = false;
  auto done_callbacks =
      std::exchange(synchronize_notifications_done_callbacks_, {});
  for (auto& done_closure : done_callbacks) {
    std::move(done_closure).Run();
  }
}

void MacNotificationServiceUN::SynchronizePermissionStatus(
    SynchronizePermissionStatusCallback callback) {
  SynchronizePermissionStatus(/*log_result=*/false, std::move(callback));
}

void MacNotificationServiceUN::SynchronizePermissionStatus(
    bool log_result,
    SynchronizePermissionStatusCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (callback) {
    pending_synchronize_permission_callbacks_.push_back(std::move(callback));
  }
  if (is_synchronizing_permission_status_) {
    return;
  }

  is_synchronizing_permission_status_ = true;
  __block auto permission_status_callback =
      base::BindPostTaskToCurrentDefault(base::BindOnce(
          &MacNotificationServiceUN::OnSynchronizePermissionStatusComplete,
          weak_factory_.GetWeakPtr()));
  [notification_center_ getNotificationSettingsWithCompletionHandler:^(
                            UNNotificationSettings* _Nonnull settings) {
    if (log_result) {
      LogUNNotificationSettings(settings);
    }
    std::move(permission_status_callback)
        .Run(settings.authorizationStatus, settings.badgeSetting);
  }];
}

void MacNotificationServiceUN::OnApplicationDidBecomeActive() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  SynchronizePermissionStatus(/*log_result=*/false);
}

void MacNotificationServiceUN::OnNotificationAction(
    mojom::NotificationActionInfoPtr action) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (action->operation == NotificationOperation::kClose)
    OnNotificationsClosed({DeriveMacNotificationId(action->meta->id)});

  action_handler_->OnNotificationAction(std::move(action));
}

void MacNotificationServiceUN::OnNotificationsClosed(
    const std::vector<std::string>& notification_ids) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  category_manager_.ReleaseCategories(notification_ids);
  for (const auto& notification_id : notification_ids)
    delivered_notifications_.erase(notification_id);
}

void MacNotificationServiceUN::OnSynchronizePermissionStatusComplete(
    UNAuthorizationStatus status,
    UNNotificationSetting badge_setting) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  is_synchronizing_permission_status_ = false;
  auto callbacks = std::exchange(pending_synchronize_permission_callbacks_, {});
  OnGotAuthorizationStatus(status);
  CHECK(last_permission_status_.has_value());
  const bool badge_enabled = badge_setting == UNNotificationSettingEnabled;
  for (auto& callback : callbacks) {
    std::move(callback).Run(*last_permission_status_, badge_enabled);
  }
}

void MacNotificationServiceUN::OnGotAuthorizationStatus(
    UNAuthorizationStatus status) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  mojom::PermissionStatus mojo_status = mojom::PermissionStatus::kNotDetermined;
  switch (status) {
    case UNAuthorizationStatusNotDetermined:
      mojo_status = mojom::PermissionStatus::kNotDetermined;
      break;
    case UNAuthorizationStatusDenied:
      mojo_status = mojom::PermissionStatus::kDenied;
      break;
    case UNAuthorizationStatusAuthorized:
    case UNAuthorizationStatusProvisional:
      mojo_status = mojom::PermissionStatus::kGranted;
      break;
  }
  if (mojo_status != mojom::PermissionStatus::kGranted &&
      is_permission_prompt_pending_) {
    mojo_status = mojom::PermissionStatus::kPromptPending;
  }
  if (mojo_status != last_permission_status_) {
    last_permission_status_ = mojo_status;
    permission_status_changed_callback_.Run(mojo_status);
  }
  MaybeFinishInitialization();
}

}  // namespace mac_notifications

@implementation AlertUNNotificationCenterDelegate {
  base::RepeatingCallback<void(
      mac_notifications::mojom::NotificationActionInfoPtr)>
      _handler;
  std::atomic<bool> _recentlyHandledClickAction;
  scoped_refptr<base::SequencedTaskRunner>
      _resetRecentlyHandledClickActionRunner;
}

- (instancetype)initWithActionHandler:
    (base::RepeatingCallback<
        void(mac_notifications::mojom::NotificationActionInfoPtr)>)handler {
  if ((self = [super init])) {
    // We're binding to the current sequence here as we need to reply on the
    // same sequence and the methods below get called by macOS.
    _handler = base::BindPostTaskToCurrentDefault(std::move(handler));
    _recentlyHandledClickAction = false;
    _resetRecentlyHandledClickActionRunner =
        base::SequencedTaskRunner::GetCurrentDefault();
  }
  return self;
}

- (bool)recentlyHandledClickAction {
  return _recentlyHandledClickAction;
}

- (void)userNotificationCenter:(UNUserNotificationCenter*)center
       willPresentNotification:(UNNotification*)notification
         withCompletionHandler:
             (void (^)(UNNotificationPresentationOptions options))
                 completionHandler {
  // Receiving a notification when the app is in the foreground.
  completionHandler(UNNotificationPresentationOptionSound |
                    UNNotificationPresentationOptionList |
                    UNNotificationPresentationOptionBanner |
                    UNNotificationPresentationOptionBadge);
}

- (void)userNotificationCenter:(UNUserNotificationCenter*)center
    didReceiveNotificationResponse:(UNNotificationResponse*)response
             withCompletionHandler:(void (^)(void))completionHandler {
  if ([response.actionIdentifier
          isEqual:UNNotificationDefaultActionIdentifier]) {
    _recentlyHandledClickAction = true;
    _resetRecentlyHandledClickActionRunner->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(
            [](__weak AlertUNNotificationCenterDelegate* delegate) {
              if (__strong AlertUNNotificationCenterDelegate* self = delegate) {
                self->_recentlyHandledClickAction = false;
              }
            },
            self),
        base::Milliseconds(100));
  }
  mac_notifications::mojom::NotificationMetadataPtr meta =
      mac_notifications::GetMacNotificationMetadata(
          response.notification.request.content.userInfo);
  NotificationOperation operation =
      GetNotificationOperationFromAction(response.actionIdentifier);
  int buttonIndex = GetActionButtonIndexFromAction(response.actionIdentifier);
  std::optional<std::u16string> reply = GetReplyFromResponse(response);
  auto actionInfo = mac_notifications::mojom::NotificationActionInfo::New(
      std::move(meta), operation, buttonIndex, std::move(reply));
  _handler.Run(std::move(actionInfo));
  completionHandler();
}

@end
