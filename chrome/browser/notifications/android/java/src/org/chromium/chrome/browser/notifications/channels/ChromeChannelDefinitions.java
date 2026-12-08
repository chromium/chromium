// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.notifications.channels;

import android.app.NotificationManager;
import android.text.TextUtils;

import androidx.annotation.StringDef;

import org.chromium.base.DeviceInfo;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.notifications.R;
import org.chromium.components.browser_ui.notifications.channels.ChannelDefinitions;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * Contains Chrome-specific properties for pre-definable notification channels on Android O+. In
 * practice this is all our channels except site channels, which are defined dynamically by the
 * {@link SiteChannelsManager}. <br>
 * <br>
 * PLEASE NOTE: Notification channels appear in system UI and their properties are persisted forever
 * by Android, so should not be added or removed lightly, and the proper deprecation and versioning
 * steps must be taken when doing so. <br>
 * <br>
 * See the README.md in this directory for more information before adding or changing any channels.
 */
@NullMarked
public class ChromeChannelDefinitions extends ChannelDefinitions {
    /**
     * Version number identifying the current set of channels. This must be incremented whenever the
     * set of channels returned by {@link #getStartupChannelIds()} or {@link #getLegacyChannelIds()}
     * changes.
     */
    static final int CHANNELS_VERSION = 9;

    private static class LazyHolder {
        private static final ChromeChannelDefinitions sInstance = new ChromeChannelDefinitions();
    }

    public static ChromeChannelDefinitions getInstance() {
        return LazyHolder.sInstance;
    }

    private ChromeChannelDefinitions() {}

    /**
     * Keeps the value consistent with {@link
     * org.chromium.webapk.lib.common.WebApkConstants#DEFAULT_NOTIFICATION_CHANNEL_ID}.
     */
    public static final String CHANNEL_ID_WEBAPKS = "default_channel_id";

    /**
     * Keeps the value consistent with {@link
     * org.chromium.webapk.lib.common.WebApkConstants#HIGH_PRIORITY_NOTIFICATION_CHANNEL_ID}.
     */
    public static final String CHANNEL_ID_WEBAPKS_HIGH_PRIORITY = "default_channel_id_high";

    public static boolean isHighPrioritySiteNotificationsEnabled() {
        return DeviceInfo.isDesktop()
                && ChromeFeatureList.sHighPrioritySiteNotifications.isEnabled();
    }

    /**
     * To define a new channel, add the channel ID to this StringDef and add a new entry to
     * PredefinedChannels.MAP below with the appropriate channel parameters. To remove an existing
     * channel, remove the ID from this StringDef, remove its entry from Predefined Channels.MAP,
     * and add the ID to the LEGACY_CHANNELS_ID array below. If the channel holds a user's opt-in
     * decision, also add it to LEGACY_CHANNEL_REPLACEMENTS. See the README in this directory for
     * more detailed instructions.
     */
    // LINT.IfChange(ChannelId)
    @StringDef({
        ChannelId.BROWSER,
        ChannelId.ACTOR,
        ChannelId.COLLABORATION,
        ChannelId.DOWNLOADS,
        ChannelId.INCOGNITO,
        ChannelId.MEDIA_PLAYBACK,
        ChannelId.SCREEN_CAPTURE,
        ChannelId.CONTENT_SUGGESTIONS,
        ChannelId.WEBAPP_ACTIONS,
        ChannelId.SITES,
        ChannelId.VR,
        ChannelId.SHARING,
        ChannelId.UPDATES,
        ChannelId.COMPLETED_DOWNLOADS,
        ChannelId.PERMISSION_REQUESTS,
        ChannelId.PERMISSION_REQUESTS_HIGH,
        ChannelId.ANNOUNCEMENT,
        ChannelId.WEBAPPS,
        ChannelId.WEBAPPS_QUIET,
        ChannelId.WEBRTC_CAM_AND_MIC,
        ChannelId.PRICE_DROP, // Deprecated, use PRICE_DROP_DEFAULT.
        ChannelId.PRICE_DROP_DEFAULT,
        ChannelId.SECURITY_KEY,
        ChannelId.BLUETOOTH,
        ChannelId.USB,
        ChannelId.SERIAL,
        ChannelId.HID,
        ChannelId.TIPS, // Deprecated, use TIPS_V2.
        ChannelId.TIPS_V2,
        ChannelId.CHROME_FINDS,
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface ChannelId {
        String BROWSER = "browser";
        String ACTOR = "actor";
        String COLLABORATION = "collaboration";
        String DOWNLOADS = "downloads";
        String INCOGNITO = "incognito";
        String MEDIA_PLAYBACK = "media";
        String SCREEN_CAPTURE = "screen_capture";
        String CONTENT_SUGGESTIONS = "content_suggestions";
        String WEBAPP_ACTIONS = "webapp_actions";
        // TODO(crbug.com/40510194): Deprecate the 'sites' channel.
        String SITES = "sites";
        String VR = "vr";
        String SHARING = "sharing";
        String UPDATES = "updates";
        String COMPLETED_DOWNLOADS = "completed_downloads";
        String PERMISSION_REQUESTS = "permission_requests";
        String PERMISSION_REQUESTS_HIGH = "permission_requests_high";
        String ANNOUNCEMENT = "announcement";
        String WEBAPPS = "twa_disclosure_initial";
        String WEBAPPS_QUIET = "twa_disclosure_subsequent";
        String WEBRTC_CAM_AND_MIC = "webrtc_cam_and_mic";
        // TODO(crbug.com/40244973): This PRICE_DROP channel is initialized with IMPORTANCE_LOW in
        // M107. To update the initial importance level to DEFAULT, we have to introduce a new
        // channel PRICE_DROP_DEFAULT and deprecate this one. Since we want to initialize the new
        // channel based on this old channel's status to keep users' experience consistent, this old
        // channel will be kept for one or two milestones and then be cleaned up.
        String PRICE_DROP = "shopping_price_drop_alerts";
        String PRICE_DROP_DEFAULT = "shopping_price_drop_alerts_default";
        String SECURITY_KEY = "security_key";
        String BLUETOOTH = "bluetooth";
        String USB = "usb";
        String SERIAL = "serial";
        String HID = "hid";
        String TIPS = "tips";
        String TIPS_V2 = "tips_v2";
        String CHROME_FINDS = "chrome_finds";
    }

    // clang-format off
    // LINT.ThenChange(
    //   //tools/metrics/histograms/metadata/mobile/histograms.xml:NotificationChannelId,
    //   ../NotificationUmaTracker.java:NotificationChannelId
    // )
    // clang-format on

    @StringDef({ChannelGroupId.GENERAL, ChannelGroupId.SITES})
    @Retention(RetentionPolicy.SOURCE)
    public @interface ChannelGroupId {
        String SITES = "sites";
        String GENERAL = "general";
    }

    // Map defined in static inner class so it's only initialized lazily.
    private static class PredefinedChannels {
        /**
         * Definitions for predefined channels. Any channel listed in STARTUP must have an entry in
         * this map; it may also contain channels that are enabled conditionally.
         */
        static final Map<String, PredefinedChannel> MAP;

        /**
         * The set of predefined channels to be initialized on startup.
         *
         * <p>CHANNELS_VERSION must be incremented every time an entry is added to or removed from
         * this set, or when the definition of one of a channel in this set is changed. If an entry
         * is removed from here then it must be added to the LEGACY_CHANNEL_IDs array.
         */
        static final Set<String> STARTUP;

        // This block must only build the definitions and must not have side effects, such as
        // reading or writing notification channels. The class is loaded lazily, so this code runs
        // at an unpredictable point, e.g. after ChannelsUpdater has deleted the legacy channels.
        static {
            Map<String, PredefinedChannel> map = new HashMap<>();
            Set<String> startup = new HashSet<>();

            map.put(
                    ChannelId.BROWSER,
                    PredefinedChannel.create(
                            ChannelId.BROWSER,
                            R.string.notification_category_browser,
                            NotificationManager.IMPORTANCE_LOW,
                            ChannelGroupId.GENERAL));
            startup.add(ChannelId.BROWSER);

            map.put(
                    ChannelId.ACTOR,
                    PredefinedChannel.create(
                            ChannelId.ACTOR,
                            R.string.notification_category_actor,
                            NotificationManager.IMPORTANCE_HIGH,
                            ChannelGroupId.GENERAL));

            map.put(
                    ChannelId.COLLABORATION,
                    PredefinedChannel.create(
                            ChannelId.COLLABORATION,
                            R.string.notification_category_collaboration,
                            NotificationManager.IMPORTANCE_LOW,
                            ChannelGroupId.GENERAL));

            map.put(
                    ChannelId.DOWNLOADS,
                    PredefinedChannel.create(
                            ChannelId.DOWNLOADS,
                            R.string.notification_category_downloads,
                            NotificationManager.IMPORTANCE_LOW,
                            ChannelGroupId.GENERAL));
            startup.add(ChannelId.DOWNLOADS);

            map.put(
                    ChannelId.INCOGNITO,
                    PredefinedChannel.create(
                            ChannelId.INCOGNITO,
                            R.string.notification_category_incognito,
                            NotificationManager.IMPORTANCE_LOW,
                            ChannelGroupId.GENERAL));
            startup.add(ChannelId.INCOGNITO);

            map.put(
                    ChannelId.MEDIA_PLAYBACK,
                    PredefinedChannel.create(
                            ChannelId.MEDIA_PLAYBACK,
                            R.string.notification_category_media_playback,
                            NotificationManager.IMPORTANCE_LOW,
                            ChannelGroupId.GENERAL));
            startup.add(ChannelId.MEDIA_PLAYBACK);

            map.put(
                    ChannelId.WEBRTC_CAM_AND_MIC,
                    PredefinedChannel.create(
                            ChannelId.WEBRTC_CAM_AND_MIC,
                            R.string.notification_category_webrtc_cam_and_mic,
                            NotificationManager.IMPORTANCE_LOW,
                            ChannelGroupId.GENERAL));

            // ChannelId.SCREEN_CAPTURE will be created on first use, instead of on startup,
            // so that it doesn't clutter the list for users who don't use this feature.
            map.put(
                    ChannelId.SCREEN_CAPTURE,
                    PredefinedChannel.create(
                            ChannelId.SCREEN_CAPTURE,
                            R.string.notification_category_screen_capture,
                            NotificationManager.IMPORTANCE_HIGH,
                            ChannelGroupId.GENERAL));

            map.put(
                    ChannelId.SHARING,
                    PredefinedChannel.create(
                            ChannelId.SHARING,
                            R.string.notification_category_sharing,
                            NotificationManager.IMPORTANCE_HIGH,
                            ChannelGroupId.GENERAL));
            // Not adding sites channel to startup channels because notifications may be posted to
            // this channel if no site-specific channel could be found.
            // TODO(crbug.com/40558363) Stop using this channel as a fallback and fully deprecate
            // it.
            map.put(
                    ChannelId.SITES,
                    PredefinedChannel.create(
                            ChannelId.SITES,
                            R.string.notification_category_sites,
                            NotificationManager.IMPORTANCE_DEFAULT,
                            ChannelGroupId.GENERAL));

            // Not adding to startup channels because this channel is experimental and enabled only
            // through the associated feature (see
            // org.chromium.chrome.browser.ntp.ContentSuggestionsNotificationHelper).
            map.put(
                    ChannelId.CONTENT_SUGGESTIONS,
                    PredefinedChannel.create(
                            ChannelId.CONTENT_SUGGESTIONS,
                            R.string.notification_category_content_suggestions,
                            NotificationManager.IMPORTANCE_LOW,
                            ChannelGroupId.GENERAL));

            // Not adding to startup channels because we want ChannelId.WEBAPP_ACTIONS to be
            // created on the first use, as not all users use installed web apps.
            map.put(
                    ChannelId.WEBAPP_ACTIONS,
                    PredefinedChannel.create(
                            ChannelId.WEBAPP_ACTIONS,
                            R.string.notification_category_fullscreen_controls,
                            NotificationManager.IMPORTANCE_MIN,
                            ChannelGroupId.GENERAL));

            // Not adding to startup channels because we want ChannelId.VR to be created on the
            // first use, as not all users use VR. Channel must have high importance for
            // notifications to show up in VR.
            map.put(
                    ChannelId.VR,
                    PredefinedChannel.create(
                            ChannelId.VR,
                            R.string.notification_category_vr,
                            NotificationManager.IMPORTANCE_HIGH,
                            ChannelGroupId.GENERAL));

            map.put(
                    ChannelId.UPDATES,
                    PredefinedChannel.create(
                            ChannelId.UPDATES,
                            R.string.notification_category_updates,
                            NotificationManager.IMPORTANCE_HIGH,
                            ChannelGroupId.GENERAL));

            map.put(
                    ChannelId.COMPLETED_DOWNLOADS,
                    PredefinedChannel.createBadged(
                            ChannelId.COMPLETED_DOWNLOADS,
                            R.string.notification_category_completed_downloads,
                            NotificationManager.IMPORTANCE_LOW,
                            ChannelGroupId.GENERAL));

            map.put(
                    ChannelId.ANNOUNCEMENT,
                    PredefinedChannel.createBadged(
                            ChannelId.ANNOUNCEMENT,
                            R.string.notification_category_announcement,
                            NotificationManager.IMPORTANCE_LOW,
                            ChannelGroupId.GENERAL));

            // Not added to startup channels as not all users will use Trusted Web Activities.
            map.put(
                    ChannelId.WEBAPPS,
                    PredefinedChannel.createSilenced(
                            ChannelId.WEBAPPS,
                            R.string.notification_category_webapps,
                            NotificationManager.IMPORTANCE_MAX,
                            ChannelGroupId.GENERAL));
            map.put(
                    ChannelId.WEBAPPS_QUIET,
                    PredefinedChannel.create(
                            ChannelId.WEBAPPS_QUIET,
                            R.string.notification_category_webapps_quiet,
                            NotificationManager.IMPORTANCE_MIN,
                            ChannelGroupId.GENERAL));

            // Not added to startup channels because we want this channel to be created on the first
            // use.
            map.put(
                    ChannelId.PRICE_DROP_DEFAULT,
                    PredefinedChannel.create(
                            ChannelId.PRICE_DROP_DEFAULT,
                            R.string.notification_category_price_drop,
                            NotificationManager.IMPORTANCE_DEFAULT,
                            ChannelGroupId.GENERAL));

            // The security key notification channel will only appear for users
            // who use this feature.
            map.put(
                    ChannelId.SECURITY_KEY,
                    PredefinedChannel.create(
                            ChannelId.SECURITY_KEY,
                            R.string.notification_category_security_key,
                            NotificationManager.IMPORTANCE_HIGH,
                            ChannelGroupId.GENERAL));

            // The bluetooth notification channel will only appear for users
            // who are targeted for this feature.
            map.put(
                    ChannelId.BLUETOOTH,
                    PredefinedChannel.create(
                            ChannelId.BLUETOOTH,
                            R.string.notification_category_bluetooth,
                            NotificationManager.IMPORTANCE_LOW,
                            ChannelGroupId.GENERAL));

            // The usb notification channel will only appear for users
            // who are targeted for this feature.
            map.put(
                    ChannelId.USB,
                    PredefinedChannel.create(
                            ChannelId.USB,
                            R.string.notification_category_usb,
                            NotificationManager.IMPORTANCE_LOW,
                            ChannelGroupId.GENERAL));

            // The serial notification channel will only appear for users
            // who are targeted for this feature.
            map.put(
                    ChannelId.SERIAL,
                    PredefinedChannel.create(
                            ChannelId.SERIAL,
                            R.string.notification_category_serial,
                            NotificationManager.IMPORTANCE_LOW,
                            ChannelGroupId.GENERAL));

            // The hid notification channel will only appear for users
            // who are targeted for this feature.
            map.put(
                    ChannelId.HID,
                    PredefinedChannel.create(
                            ChannelId.HID,
                            R.string.notification_category_hid,
                            NotificationManager.IMPORTANCE_LOW,
                            ChannelGroupId.GENERAL));

            // The tips notification channel will appear for users who opted in.
            // For new users, it will be created when they explicitly opt in.
            map.put(
                    ChannelId.TIPS_V2,
                    PredefinedChannel.create(
                            ChannelId.TIPS_V2,
                            R.string.notification_category_tips,
                            NotificationManager.IMPORTANCE_DEFAULT,
                            ChannelGroupId.GENERAL));

            // The finds notification channel will be added to the notification settings when a user
            // explicitly accepts or declines the opt-in promo for the first time.
            map.put(
                    ChannelId.CHROME_FINDS,
                    PredefinedChannel.create(
                            ChannelId.CHROME_FINDS,
                            R.string.notification_category_finds,
                            NotificationManager.IMPORTANCE_DEFAULT,
                            ChannelGroupId.GENERAL));

            MAP = Collections.unmodifiableMap(map);
            STARTUP = Collections.unmodifiableSet(startup);
        }
    }

    /**
     * When channels become deprecated they should be removed from PredefinedChannels and their ids
     * added to this array so they can be deleted on upgrade. We also want to keep track of old
     * channel ids so they aren't accidentally reused.
     */
    private static final String[] LEGACY_CHANNEL_IDS = {
        ChromeChannelDefinitions.ChannelId.SITES,
        ChromeChannelDefinitions.ChannelId.PERMISSION_REQUESTS,
        ChromeChannelDefinitions.ChannelId.PERMISSION_REQUESTS_HIGH,
        ChromeChannelDefinitions.ChannelId.TIPS,
    };

    /**
     * Legacy channels that hold a user's opt-in decision, mapped to the channels that replace them.
     * The channel's importance is the only record of that decision, so an enabled legacy channel is
     * copied to its replacement before it is deleted. Every key must also be in LEGACY_CHANNEL_IDS,
     * and a replacement must not be a startup channel.
     */
    private static final Map<String, String> LEGACY_CHANNEL_REPLACEMENTS =
            Map.of(
                    // A user opted in to V1 Tips by enabling this channel in system settings. See
                    // crbug.com/581908995.
                    ChromeChannelDefinitions.ChannelId.TIPS,
                    ChromeChannelDefinitions.ChannelId.TIPS_V2);

    // Map defined in static inner class so it's only initialized lazily.
    private static class PredefinedChannelGroups {
        static final Map<String, PredefinedChannelGroup> MAP;

        static {
            Map<String, PredefinedChannelGroup> map = new HashMap<>();
            map.put(
                    ChannelGroupId.GENERAL,
                    new PredefinedChannelGroup(
                            ChannelGroupId.GENERAL, R.string.notification_category_group_general));
            map.put(
                    ChannelGroupId.SITES,
                    new PredefinedChannelGroup(
                            ChannelGroupId.SITES, R.string.notification_category_group_sites));
            MAP = Collections.unmodifiableMap(map);
        }
    }

    @Override
    public Set<String> getAllChannelGroupIds() {
        return PredefinedChannelGroups.MAP.keySet();
    }

    @Override
    public Set<String> getAllChannelIds() {
        return PredefinedChannels.MAP.keySet();
    }

    @Override
    public Set<String> getStartupChannelIds() {
        // CHANNELS_VERSION must be incremented if the set of channels returned here changes.
        return PredefinedChannels.STARTUP;
    }

    @Override
    public List<String> getLegacyChannelIds() {
        List<String> legacyChannels = new ArrayList<>(Arrays.asList(LEGACY_CHANNEL_IDS));
        return legacyChannels;
    }

    @Override
    public Map<String, String> getLegacyChannelReplacements() {
        return LEGACY_CHANNEL_REPLACEMENTS;
    }

    @Override
    public @Nullable PredefinedChannelGroup getChannelGroup(@ChannelGroupId String groupId) {
        return PredefinedChannelGroups.MAP.get(groupId);
    }

    @Override
    public @Nullable PredefinedChannel getChannelFromId(@ChannelId String channelId) {
        return PredefinedChannels.MAP.get(channelId);
    }

    @Override
    public boolean isValidNonPredefinedChannelId(String channelId) {
        return SiteChannelsManager.isValidSiteChannelId(channelId)
                || TextUtils.equals(channelId, ChromeChannelDefinitions.CHANNEL_ID_WEBAPKS)
                || TextUtils.equals(
                        channelId, ChromeChannelDefinitions.CHANNEL_ID_WEBAPKS_HIGH_PRIORITY);
    }
}
