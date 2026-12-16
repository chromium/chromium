// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.content.Context;
import android.content.res.Resources;
import android.graphics.Point;
import android.graphics.Rect;
import android.view.Display;

import org.chromium.build.annotations.Contract;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.media.MediaCaptureDevicesDispatcherAndroid;
import org.chromium.components.browser_ui.site_settings.WebsitePreferenceBridge;
import org.chromium.components.content_settings.ContentSetting;
import org.chromium.components.content_settings.ContentSettingsType;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.display.DisplayAndroidManager;
import org.chromium.url.GURL;

/** Collection of utility methods that operates on Tab. */
@NullMarked
public class TabUtils {
    // Do not instantiate this class.
    private TabUtils() {}

    /** Returns whether the given tab is initialized and not destroyed. */
    @Contract("null -> false")
    public static boolean isValid(@Nullable Tab tab) {
        return tab != null && tab.isInitialized() && !tab.isDestroyed();
    }

    /** Returns the {@link Activity} associated with the given tab. */
    public static @Nullable Activity getActivity(@Nullable Tab tab) {
        WebContents webContents = tab != null ? tab.getWebContents() : null;
        if (webContents == null || webContents.isDestroyed()) return null;
        WindowAndroid window = webContents.getTopLevelNativeWindow();
        return window != null ? window.getActivity().get() : null;
    }

    /**
     * Provides an estimate of the contents size.
     *
     * The estimate is likely to be incorrect. This is not a problem, as the aim
     * is to avoid getting a different layout and resources than needed at
     * render time.
     * @param context The application context.
     * @return The estimated prerender size in pixels.
     */
    // status_bar_height is not a public framework resource, so we have to getIdentifier()
    @SuppressWarnings("DiscouragedApi")
    public static Rect estimateContentSize(Context context) {
        // The size is estimated as:
        // X = screenSizeX
        // Y = screenSizeY - top bar - bottom bar - custom tabs bar
        // The bounds rectangle includes the bottom bar and the custom tabs bar as well.
        Rect screenBounds = new Rect();
        Point screenSize = new Point();
        Display display = DisplayAndroidManager.getDefaultDisplayForContext(context);
        display.getSize(screenSize);
        Resources resources = context.getResources();
        int statusBarId = resources.getIdentifier("status_bar_height", "dimen", "android");
        try {
            screenSize.y -= resources.getDimensionPixelSize(statusBarId);
        } catch (Resources.NotFoundException e) {
            // Nothing, this is just a best effort estimate.
        }
        screenBounds.set(
                0,
                resources.getDimensionPixelSize(R.dimen.custom_tabs_control_container_height),
                screenSize.x,
                screenSize.y);
        return screenBounds;
    }

    public static @Nullable Tab fromWebContents(@Nullable WebContents webContents) {
        return TabImplJni.get().fromWebContents(webContents);
    }

    /**
     * Call when tab need to switch user agent between desktop and mobile.
     *
     * @param tab The tab to be switched the user agent.
     * @param switchToDesktop Whether switching the user agent to desktop.
     */
    public static void switchUserAgent(Tab tab, boolean switchToDesktop) {
        final boolean reloadOnChange = !tab.isNativePage();
        assumeNonNull(tab.getWebContents())
                .getNavigationController()
                .setUseDesktopUserAgent(
                        switchToDesktop, reloadOnChange, /* skipOnInitialNavigation= */ true);
    }

    /**
     * Get UseDesktopUserAgent setting from webContents.
     *
     * @param webContents The webContents used to retrieve UseDesktopUserAgent setting.
     * @return Whether the webContents is set to use desktop user agent.
     */
    public static boolean isUsingDesktopUserAgent(@Nullable WebContents webContents) {
        return webContents != null
                && webContents.getNavigationController().getUseDesktopUserAgent();
    }

    /** Returns whether media is being captured for a tab. */
    public static boolean isCapturingForMedia(Tab tab) {
        WebContents webContents = tab.getWebContents();
        if (webContents == null) return false;
        return MediaCaptureDevicesDispatcherAndroid.isCapturingAudio(webContents)
                || MediaCaptureDevicesDispatcherAndroid.isCapturingVideo(webContents)
                || MediaCaptureDevicesDispatcherAndroid.isCapturingTab(webContents)
                || MediaCaptureDevicesDispatcherAndroid.isCapturingWindow(webContents)
                || MediaCaptureDevicesDispatcherAndroid.isCapturingScreen(webContents);
    }

    /** Pauses media for a tab. */
    public static void pauseMedia(Tab tab) {
        WebContents webContents = tab.getWebContents();
        if (webContents != null) {
            webContents.suspendAllMediaPlayers();
            webContents.setAudioMuted(true);
        }
    }

    /** Unmutes media for a tab unless sound is blocked by site settings. */
    public static void unmuteMedia(Tab tab) {
        WebContents webContents = tab.getWebContents();
        if (webContents == null) return;

        GURL url = webContents.getLastCommittedUrl();
        if (WebsitePreferenceBridge.getContentSetting(
                        tab.getProfile(), ContentSettingsType.SOUND, url, url)
                == ContentSetting.BLOCK) {
            return;
        }
        webContents.setAudioMuted(false);
    }
}
