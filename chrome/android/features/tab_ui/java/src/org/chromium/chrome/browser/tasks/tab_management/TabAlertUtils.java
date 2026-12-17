// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import android.content.Context;
import android.content.res.Resources;

import androidx.annotation.ColorInt;
import androidx.annotation.DrawableRes;
import androidx.annotation.StringRes;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.tab.MediaState;
import org.chromium.chrome.tab_ui.R;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.tabs.TabAlert;

/** Utility methods for resolving tab alert indicator assets, descriptions, and priorities. */
@NullMarked
public class TabAlertUtils {
    // LINT.IfChange(TabAlertPriority)
    /** The maximum alert priority value returned by {@link #getTabAlertPriority(int)}. */
    public static final int MAX_TAB_ALERT_PRIORITY = 21;

    private TabAlertUtils() {}

    /**
     * Returns the priority of a given tab alert (higher number = higher priority to show).
     *
     * @param alertState The {@link TabAlert} for which to get the priority.
     * @return The priority integer, or -1 if {@code alertState} is {@link TabAlert#NONE} or
     *     unknown.
     */
    public static int getTabAlertPriority(@TabAlert int alertState) {
        return switch (alertState) {
            case TabAlert.DESKTOP_CAPTURING -> MAX_TAB_ALERT_PRIORITY;
            case TabAlert.TAB_CAPTURING -> 20;
            case TabAlert.MEDIA_RECORDING -> 19;
            case TabAlert.AUDIO_RECORDING -> 18;
            case TabAlert.VIDEO_RECORDING -> 17;
            case TabAlert.BLUETOOTH_CONNECTED -> 16;
            case TabAlert.BLUETOOTH_SCAN_ACTIVE -> 15;
            case TabAlert.USB_CONNECTED -> 14;
            case TabAlert.HID_CONNECTED -> 13;
            case TabAlert.SERIAL_CONNECTED -> 12;
            case TabAlert.ACTOR_WAITING_ON_USER -> 11;
            case TabAlert.ACTOR_ACCESSING -> 10;
            case TabAlert.GLIC_ACCESSING -> 9;
            case TabAlert.GLIC_SHARING -> 8;
            case TabAlert.AI_MODE_SHARING -> 7;
            case TabAlert.AGENT_NEEDS_ATTENTION -> 6;
            case TabAlert.AGENT_WORKING -> 5;
            case TabAlert.AGENT_DONE -> 4;
            case TabAlert.VR_PRESENTING_IN_HEADSET -> 3;
            case TabAlert.PIP_PLAYING -> 2;
            case TabAlert.AUDIO_MUTING -> 1;
            case TabAlert.AUDIO_PLAYING -> 0;
            default -> -1;
        };
    }

    // LINT.ThenChange(//chrome/browser/ui/tabs/alert/tab_alert_controller.cc:TabAlertPriority)

    // LINT.IfChange(TabAlert)
    /**
     * Returns the {@link DrawableRes} ID for a given tab alert.
     *
     * @param alertState The {@link TabAlert} for which to get the indicator drawable.
     */
    public static @DrawableRes int getTabAlertDrawable(@TabAlert int alertState) {
        return switch (alertState) {
            case TabAlert.ACTOR_ACCESSING,
                    TabAlert.ACTOR_WAITING_ON_USER,
                    TabAlert.AGENT_WORKING,
                    TabAlert.AGENT_NEEDS_ATTENTION,
                    TabAlert.AGENT_DONE ->
                    R.drawable.ic_arrow_selector_spark_24dp;
            case TabAlert.AUDIO_MUTING -> R.drawable.volume_off_24dp;
            case TabAlert.AUDIO_PLAYING -> R.drawable.volume_up_24dp;
            case TabAlert.AUDIO_RECORDING, TabAlert.MEDIA_RECORDING, TabAlert.VIDEO_RECORDING ->
                    R.drawable.radio_button_checked_24dp;
            case TabAlert.BLUETOOTH_CONNECTED -> R.drawable.ic_bluetooth_connected;
            case TabAlert.BLUETOOTH_SCAN_ACTIVE -> R.drawable.gm_filled_bluetooth_searching_24;
            case TabAlert.DESKTOP_CAPTURING, TabAlert.TAB_CAPTURING -> R.drawable.capture_24dp;
            case TabAlert.AI_MODE_SHARING, TabAlert.GLIC_ACCESSING, TabAlert.GLIC_SHARING ->
                    R.drawable.ic_screensaver_auto_24dp;
            // WebHID is unsupported on Android (services/device/hid lacks an Android driver).
            case TabAlert.HID_CONNECTED -> Resources.ID_NULL;
            case TabAlert.PIP_PLAYING -> R.drawable.picture_in_picture_24px;
            case TabAlert.SERIAL_CONNECTED -> R.drawable.gm_filled_developer_board_24;
            case TabAlert.USB_CONNECTED -> R.drawable.gm_filled_usb_24;
            case TabAlert.VR_PRESENTING_IN_HEADSET -> R.drawable.gm_filled_cardboard_24;
            default -> Resources.ID_NULL;
        };
    }

    /**
     * Returns the tint color for a given tab alert.
     *
     * @param context The {@link Context} used to retrieve color.
     * @param alertState The {@link TabAlert} for which to get the tint.
     * @param defaultTint The default tint to use.
     */
    public static @ColorInt int getTabAlertTintColor(
            Context context, @TabAlert int alertState, @ColorInt int defaultTint) {
        return switch (alertState) {
            case TabAlert.ACTOR_ACCESSING,
                    TabAlert.ACTOR_WAITING_ON_USER,
                    TabAlert.AGENT_WORKING,
                    TabAlert.AGENT_NEEDS_ATTENTION,
                    TabAlert.AGENT_DONE,
                    TabAlert.AI_MODE_SHARING,
                    TabAlert.GLIC_ACCESSING,
                    TabAlert.GLIC_SHARING ->
                    SemanticColorUtils.getColorPrimary(context);
            case TabAlert.AUDIO_RECORDING, TabAlert.MEDIA_RECORDING, TabAlert.VIDEO_RECORDING ->
                    context.getColor(R.color.tab_recording_alert_color);
            case TabAlert.DESKTOP_CAPTURING, TabAlert.TAB_CAPTURING ->
                    context.getColor(R.color.tab_sharing_alert_color);
            case TabAlert.PIP_PLAYING -> context.getColor(R.color.tab_pip_alert_color);
            default -> defaultTint;
        };
    }

    /**
     * Returns the {@link StringRes} ID for the tooltip / accessibility description of a tab alert.
     *
     * @param alertState The {@link TabAlert} for which to get the description.
     */
    public static @StringRes int getTabAlertDescriptionRes(@TabAlert int alertState) {
        return switch (alertState) {
            case TabAlert.ACTOR_ACCESSING, TabAlert.ACTOR_WAITING_ON_USER ->
                    R.string.tooltip_tab_alert_state_actor_accessing;
            case TabAlert.AGENT_WORKING -> R.string.tooltip_tab_alert_state_agent_working;
            case TabAlert.AGENT_NEEDS_ATTENTION ->
                    R.string.tooltip_tab_alert_state_agent_needs_attention;
            case TabAlert.AGENT_DONE -> R.string.tooltip_tab_alert_state_agent_done;
            case TabAlert.AI_MODE_SHARING -> R.string.tooltip_tab_alert_state_ai_mode_sharing;
            case TabAlert.AUDIO_MUTING -> R.string.tooltip_tab_alert_state_audio_muting;
            case TabAlert.AUDIO_PLAYING -> R.string.tooltip_tab_alert_state_audio_playing;
            case TabAlert.AUDIO_RECORDING -> R.string.tooltip_tab_alert_state_audio_recording;
            case TabAlert.BLUETOOTH_CONNECTED ->
                    R.string.tooltip_tab_alert_state_bluetooth_connected;
            case TabAlert.BLUETOOTH_SCAN_ACTIVE ->
                    R.string.tooltip_tab_alert_state_bluetooth_scan_active;
            case TabAlert.DESKTOP_CAPTURING -> R.string.tooltip_tab_alert_state_desktop_capturing;
            case TabAlert.GLIC_ACCESSING -> R.string.tooltip_tab_alert_state_glic_accessing;
            case TabAlert.GLIC_SHARING -> R.string.tooltip_tab_alert_state_glic_sharing;
            // WebHID is unsupported on Android (see getTabAlertDrawable above).
            case TabAlert.HID_CONNECTED -> Resources.ID_NULL;
            case TabAlert.MEDIA_RECORDING -> R.string.tooltip_tab_alert_state_media_recording;
            case TabAlert.PIP_PLAYING -> R.string.tooltip_tab_alert_state_pip_playing;
            case TabAlert.SERIAL_CONNECTED -> R.string.tooltip_tab_alert_state_serial_connected;
            case TabAlert.TAB_CAPTURING -> R.string.tooltip_tab_alert_state_tab_capturing;
            case TabAlert.USB_CONNECTED -> R.string.tooltip_tab_alert_state_usb_connected;
            case TabAlert.VIDEO_RECORDING -> R.string.tooltip_tab_alert_state_video_recording;
            case TabAlert.VR_PRESENTING_IN_HEADSET ->
                    R.string.tooltip_tab_alert_state_vr_presenting;
            default -> Resources.ID_NULL;
        };
    }

    // LINT.ThenChange(/components/tabs/public/tab_alert.h)

    /**
     * Returns the {@link MediaState} corresponding to the given {@link TabAlert}.
     *
     * @param alertState The {@link TabAlert} for which to get the corresponding media state.
     * @deprecated Android is migrating from {@link MediaState} to {@link TabAlert}. Use {@link
     *     TabAlert} directly instead.
     */
    @Deprecated
    public static @MediaState int getMediaStateForAlert(@TabAlert int alertState) {
        return switch (alertState) {
            case TabAlert.AUDIO_PLAYING -> MediaState.AUDIBLE;
            case TabAlert.AUDIO_MUTING -> MediaState.MUTED;
            case TabAlert.AUDIO_RECORDING, TabAlert.MEDIA_RECORDING, TabAlert.VIDEO_RECORDING ->
                    MediaState.RECORDING;
            case TabAlert.TAB_CAPTURING, TabAlert.DESKTOP_CAPTURING -> MediaState.SHARING;
            case TabAlert.PIP_PLAYING -> MediaState.PICTURE_IN_PICTURE;
            default -> MediaState.NONE;
        };
    }
}
