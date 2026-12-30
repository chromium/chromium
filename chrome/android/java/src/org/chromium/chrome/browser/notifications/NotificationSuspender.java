// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.notifications;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Notification;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.Icon;
import android.net.Uri;
import android.text.TextUtils;

import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxy;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxyFactory;
import org.chromium.components.browser_ui.notifications.NotificationMetadata;
import org.chromium.components.browser_ui.notifications.NotificationWrapper;
import org.chromium.components.embedder_support.util.UrlConstants;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collection;
import java.util.List;

/**
 * Class that suspends and revives notifications.
 *
 * <p>All calls must be made on the UI thread, and the full browser must be started before using
 * this class.
 */
@NullMarked
public class NotificationSuspender {
    private final @Nullable Profile mProfile;
    private final Context mContext;
    private final BaseNotificationManagerProxy mNotificationManager;

    public NotificationSuspender(Profile profile) {
        this(
                profile,
                ContextUtils.getApplicationContext(),
                BaseNotificationManagerProxyFactory.create());
    }

    public NotificationSuspender(
            @Nullable Profile profile,
            Context context,
            BaseNotificationManagerProxy notificationManager) {
        mProfile = profile;
        mContext = context;
        mNotificationManager = notificationManager;
    }

    /**
     * Suspends notifications from the given domains.
     *
     * <p>Suspending means storing the notification resources and canceling the Android
     * notifications themselves, so that they can be re-displayed later.
     *
     * @param fqdns The list of domain strings to suspend notifications from.
     */
    public void suspendNotificationsFromDomains(List<String> fqdns) {
        getActiveNotificationsForOrigins(
                getOriginsForDomains(fqdns),
                (List<NotificationWrapper> activeNotifications) ->
                        cancelNotificationsWithIds(
                                storeNotificationResources(activeNotifications)));
    }

    /**
     * Stores resources for all notifications from the given origins back into the native
     * NotificationDatabase.
     *
     * <p>This allows re-displaying these notifications later.
     *
     * @param origins The origins for which all notification resources are to be stored.
     * @param callback The callback to be invoked with the IDs of the stored notifications.
     */
    public void storeNotificationResourcesFromOrigins(
            List<Uri> origins, Callback<List<String>> callback) {
        getActiveNotificationsForOrigins(
                origins,
                (activeNotifications) ->
                        callback.onResult(storeNotificationResources(activeNotifications)));
    }

    /**
     * Stores resources for the given notifications back into the native NotificationDatabase.
     *
     * @param notifications The list of notifications whose resources to store.
     */
    public List<String> storeNotificationResources(List<NotificationWrapper> notifications) {
        if (notifications.isEmpty() || (mProfile != null && mProfile.shutdownStarted())) {
            return new ArrayList<>();
        }

        String[] notificationIds = new String[notifications.size()];
        @Nullable String[] origins = new String[notifications.size()];
        @Nullable Bitmap[] resources = new Bitmap[notifications.size() * 3];

        for (int i = 0; i < notifications.size(); ++i) {
            NotificationWrapper wrapper = notifications.get(i);
            Notification notification = wrapper.getNotification();
            String tag = assertNonNull(wrapper.getMetadata().tag);
            // Chromium's `notificationId` is used as the Android notification's tag.
            notificationIds[i] = tag;
            origins[i] = NotificationPlatformBridge.getOriginFromNotificationTag(tag);
            resources[i * 3 + 0] = getNotificationIcon(notification);
            resources[i * 3 + 1] = getNotificationBadge(notification);
            resources[i * 3 + 2] = getNotificationImage(notification);
        }

        NotificationSuspenderJni.get()
                .storeNotificationResources(mProfile, notificationIds, origins, resources);
        return Arrays.asList(notificationIds);
    }

    /**
     * Unsuspends notifications from the given domains.
     *
     * This means re-displaying the notification using the prevously stored resources.
     *
     * @param fqdns The list of domain strings to unsuspend notifications from.
     */
    public void unsuspendNotificationsFromDomains(List<String> fqdns) {
        unsuspendNotificationsFromOrigins(getOriginsForDomains(fqdns));
    }

    /** Unsuspends notifications from the given origins. */
    public void unsuspendNotificationsFromOrigins(List<Uri> origins) {
        if (origins.isEmpty()) {
            return;
        }
        int size = origins.size();
        String[] originStrs = new String[size];
        for (int i = 0; i < size; ++i) {
            originStrs[i] = origins.get(i).toString();
        }

        NotificationSuspenderJni.get().reDisplayNotifications(mProfile, originStrs);
    }

    /**
     * Retrieves the fully-qualified domain name of the website that displayed a notification.
     *
     * @param notification The notification whose originating domain to return.
     */
    public static String getValidFqdnOrEmptyString(NotificationWrapper notification) {
        String tag = notification.getMetadata().tag;
        String origin = NotificationPlatformBridge.getOriginFromNotificationTag(tag);
        if (TextUtils.isEmpty(origin)) return "";
        String host = Uri.parse(origin).getHost();
        return host == null ? "" : host;
    }

    /**
     * Cancels the notifications with the given notification IDs.
     *
     * @param notificationIds The IDs of notifications to cancel.
     */
    public void cancelNotificationsWithIds(Collection<String> notificationIds) {
        for (String notificationId : notificationIds) {
            mNotificationManager.cancel(
                    /* tag= */ notificationId, NotificationPlatformBridge.PLATFORM_ID);
        }
    }

    private List<Uri> getOriginsForDomains(List<String> fqdns) {
        final String[] notificationSchemes = {UrlConstants.HTTPS_SCHEME, UrlConstants.HTTP_SCHEME};
        ArrayList<Uri> origins = new ArrayList<>();
        for (String fqdn : fqdns) {
            for (String scheme : notificationSchemes) {
                origins.add(new Uri.Builder().scheme(scheme).authority(fqdn).build());
            }
        }
        return origins;
    }

    public void getActiveNotificationsForOrigins(
            List<Uri> origins, Callback<List<NotificationWrapper>> callback) {
        List<NotificationWrapper> notifications = new ArrayList<>();

        if (origins.isEmpty()) {
            callback.onResult(notifications);
            return;
        }

        mNotificationManager.getActiveNotifications(
                (activeNotifications) -> {
                    for (BaseNotificationManagerProxy.StatusBarNotificationProxy notification :
                            activeNotifications) {
                        if (notification.getId() != NotificationPlatformBridge.PLATFORM_ID) {
                            continue;
                        }
                        String tag = notification.getTag();
                        String origin =
                                NotificationPlatformBridge.getOriginFromNotificationTag(tag);
                        if (origin == null || !origins.contains(Uri.parse(origin))) continue;
                        NotificationMetadata metadata =
                                new NotificationMetadata(
                                        NotificationUmaTracker.SystemNotificationType.SITES,
                                        tag,
                                        NotificationPlatformBridge.PLATFORM_ID);
                        notifications.add(
                                new NotificationWrapper(notification.getNotification(), metadata));
                    }
                    callback.onResult(notifications);
                });
    }

    private @Nullable Bitmap getBitmapFromIcon(Icon icon) {
        if (icon == null || icon.getType() != Icon.TYPE_BITMAP) return null;
        return assumeNonNull(((BitmapDrawable) icon.loadDrawable(mContext))).getBitmap();
    }

    private @Nullable Bitmap getNotificationIcon(Notification notification) {
        return getBitmapFromIcon(notification.getLargeIcon());
    }

    private @Nullable Bitmap getNotificationBadge(Notification notification) {
        return getBitmapFromIcon(notification.getSmallIcon());
    }

    private @Nullable Bitmap getNotificationImage(Notification notification) {
        return (Bitmap) notification.extras.get(Notification.EXTRA_PICTURE);
    }

    @NativeMethods
    interface Natives {
        // Stores the given |resources| to be displayed later again. Note that |resources| is
        // expected to have 3 entries (icon, badge, image in that order) for each notification id in
        // |notificationIds|. If a notification does not have a particular resource, pass null
        // instead. |origins| must be the same size as |notificationIds|.
        void storeNotificationResources(
                @JniType("Profile*") @Nullable Profile profile,
                @JniType("std::vector<std::string>") String[] notificationIds,
                @JniType("std::vector<std::string>") @Nullable String[] origins,
                @Nullable Bitmap[] resources);

        // Displays all suspended notifications for the given |origins|.
        void reDisplayNotifications(
                @JniType("Profile*") @Nullable Profile profile,
                @JniType("std::vector<std::string>") String[] origins);
    }
}
