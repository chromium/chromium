// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.native_page;

import android.view.View;

import androidx.annotation.ColorInt;
import androidx.annotation.IntDef;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.download.DownloadFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.history.HistoryFeatures;
import org.chromium.chrome.browser.settings.SettingsInTab;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.extensions.ExtensionsBuildflags;
import org.chromium.ui.webui.WebUiBuildflags;
import org.chromium.url.GURL;
import org.chromium.url.Origin;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/** An interface for pages that will be using Android views instead of html/rendered Web content. */
@NullMarked
public interface NativePage {

    /** An interface to trigger the native page's smooth transition. */
    interface SmoothTransitionDelegate {

        /** A callback for delegate to set the initial state of the smooth transition. */
        void prepare();

        /**
         * Start the smooth transition.
         *
         * @param onEnd A runnable to be invoked when the transition is complete.
         */
        void start(Runnable onEnd);

        /** Cancel the smooth transition. */
        void cancel();
    }

    /**
     * @return The View to display the page. This is always non-null.
     */
    @Nullable View getView();

    /**
     * @return The title of the page.
     */
    String getTitle();

    /**
     * @return The URL of the page.
     */
    String getUrl();

    /**
     * @return The hostname for this page, e.g. "newtab" or "bookmarks".
     */
    String getHost();

    /**
     * @return The background color of the page.
     */
    int getBackgroundColor();

    /**
     * Returns whether to use a light tint on icons of the toolbar and status bar for this tab. For
     * example, new tab page can use a light tint icons on icons of toolbar and status bar when a
     * customized background image is applied.
     */
    default boolean useLightIconTint() {
        return false;
    }

    /**
     * @param defaultColor Default color if not customized.
     * @return The color of the toolbar textbox background.
     */
    default @ColorInt int getToolbarTextBoxBackgroundColor(@ColorInt int defaultColor) {
        return defaultColor;
    }

    /**
     * @param defaultColor Default color if not customized.
     * @return The toolbar (or browser controls) color used in the compositor scene layer.
     * @see Toolbar#getToolbarSceneLayerBackground()
     */
    default @ColorInt int getToolbarSceneLayerBackground(@ColorInt int defaultColor) {
        return defaultColor;
    }

    /** Reloads the native page. */
    default void reload() {}

    /**
     * Whether the NativePage should be reused for the next URL.
     *
     * @param curl current URL
     * @param nurl next URL.
     * @param preferReuse Prefer reusing NativePage.
     */
    default boolean shouldReusePage(@Nullable String curl, String nurl, boolean preferReuse) {
        // By default, we do not reuse but create a new NativePage for the next URL.
        return false;
    }

    /**
     * @return True if the native page needs the toolbar shadow to be drawn.
     */
    boolean needsToolbarShadow();

    /** Whether the native page supports drawing edge to edge into the bottom system bar insets. */
    default boolean supportsEdgeToEdgeOnBottom() {
        return false;
    }

    /**
     * Whether the native page supports drawing edge to edge into the top system bar insets e.g.
     * status bar.
     */
    default boolean supportsEdgeToEdgeOnTop() {
        return false;
    }

    /** Returns the top inset of the native page. */
    default int getTopInset() {
        return 0;
    }

    /** Updates the native page based on the given url. */
    void updateForUrl(String url);

    /** Get the height of the region of the native page view that overlaps top browser controls. */
    default int getHeightOverlappedWithTopControls() {
        return 0;
    }

    /**
     * @return {@code true} if the native page is in inactive/frozen state.
     */
    default boolean isFrozen() {
        return false;
    }

    /**
     * Returns whether this page holds user changes that have not been persisted yet, and that would
     * therefore be lost if the page were destroyed or frozen.
     *
     * <p>Pages without user-editable state return {@code false}, which is the default.
     *
     * <p>A frozen page reports the value captured at the time it was frozen, since the underlying
     * page is destroyed by {@link FrozenNativePage#freeze(NativePage)}.
     *
     * @return {@code true} if there are unsaved changes, {@code false} otherwise.
     */
    default boolean hasUnsavedChanges() {
        return false;
    }

    /**
     * @return {@code true} if the native page is a pdf page.
     */
    default boolean isPdf() {
        return false;
    }

    /**
     * @return the filepath or null if not available. Only pdf native page supports filepath now.
     */
    default @Nullable String getCanonicalFilepath() {
        return null;
    }

    /**
     * @return {@code true} if the associated download is from secure source or there is no
     *     associated download.
     */
    default boolean isDownloadSafe() {
        return true;
    }

    /**
     * @return the {@link Origin} that initiated the navigation to this page, or null if
     *     browser-initiated or not applicable.
     */
    default @Nullable Origin getInitiatorOrigin() {
        return null;
    }

    /**
     * Sets the {@link Origin} that initiated the navigation to this page.
     *
     * @param initiatorOrigin The initiator origin, or null if browser-initiated.
     */
    default void setInitiatorOrigin(@Nullable Origin initiatorOrigin) {}

    /** Triggers downloading for the native page. */
    default void download() {}

    /**
     * Gives the native page an opportunity to prepare asynchronously before printing starts (for
     * example, flushing unsaved PDF edits before printing).
     *
     * @param onReady Runnable to invoke once preparation completes so printing can proceed.
     * @return {@code true} if the native page is preparing asynchronously and will invoke {@code
     *     onReady} when ready, or {@code false} if the caller should start printing immediately.
     */
    default boolean onStartingPrint(Runnable onReady) {
        return false;
    }

    /** Notify the native page that it is about to be navigated back or hidden by a back press. */
    default void notifyHidingWithBack() {}

    /**
     * Enable the smooth transition for the native page. Defaults to null which means not supported.
     * Return a {@link SmoothTransitionDelegate} which will signal the start and execute the given
     * post-task.
     */
    default @Nullable SmoothTransitionDelegate enableSmoothTransition() {
        return null;
    }

    /** Called after a page has been removed from the view hierarchy and will no longer be used. */
    void destroy();

    @IntDef({
        NativePageType.NONE,
        NativePageType.CANDIDATE,
        NativePageType.NTP,
        NativePageType.BOOKMARKS,
        NativePageType.RECENT_TABS,
        NativePageType.DOWNLOADS,
        NativePageType.HISTORY,
        NativePageType.EXPLORE,
        NativePageType.MANAGEMENT,
        NativePageType.PDF,
        NativePageType.BRICKS,
        NativePageType.SETTINGS,
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface NativePageType {
        int NONE = 0;
        int CANDIDATE = 1;
        int NTP = 2;
        int BOOKMARKS = 3;
        int RECENT_TABS = 4;
        int DOWNLOADS = 5;
        int HISTORY = 6;
        int EXPLORE = 7;
        int MANAGEMENT = 8;
        int PDF = 9;
        int BRICKS = 10;
        int SETTINGS = 11;
    }

    /**
     * @param url The URL to be checked.
     * @param isIncognito Whether the page will be displayed in incognito mode.
     * @param hasPdfDownload Whether the page has an associated pdf download.
     * @return Whether the URL would navigate to a native page.
     */
    static boolean isNativePageUrl(GURL url, boolean isIncognito, boolean hasPdfDownload) {
        return url != null
                && nativePageType(url, null, isIncognito, /* preferReuse= */ false, hasPdfDownload)
                        != NativePageType.NONE;
    }

    /**
     * @param url The URL to be checked.
     * @param isIncognito Whether the page will be displayed in incognito mode.
     * @return Whether the URL would navigate to a native page, excluding pdf native page which do
     *     not have chrome or chrome-native scheme.
     */
    static boolean isChromePageUrl(GURL url, boolean isIncognito) {
        return url != null && chromePageType(url, null, isIncognito) != NativePageType.NONE;
    }

    /**
     * @param url The URL to be checked.
     * @param candidatePage NativePage to return as result if the url is matched.
     * @param isIncognito Whether the page will be displayed in incognito mode.
     * @param preferReuse Prefer reusing NativePage.
     * @param hasPdfDownload Whether the page has an associated pdf download.
     * @return Type of the native page defined in {@link NativePageType}.
     */
    static @NativePageType int nativePageType(
            GURL url,
            @Nullable NativePage candidatePage,
            boolean isIncognito,
            boolean preferReuse,
            boolean hasPdfDownload) {
        // A frozen page has no view, so it must never be reused. See crbug.com/568278676.
        if (candidatePage != null && candidatePage.isFrozen()) {
            candidatePage = null;
        }
        if (hasPdfDownload) {
            String curl = candidatePage != null ? candidatePage.getUrl() : null;
            String nurl = url.getSpec();
            if (candidatePage != null && candidatePage.shouldReusePage(curl, nurl, preferReuse)) {
                return NativePageType.CANDIDATE;
            } else {
                return NativePageType.PDF;
            }
        } else if (UrlConstants.PDF_HOST.equals(url.getHost())) {
            // For navigation to chrome-native://pdf/ without associated pdf download (e.g. navigate
            // back/forward to pdf page), do not create pdf page yet. The pdf page will be
            // created after the pdf document is re-downloaded in other parts of the code.
            return NativePageType.NONE;
        } else {
            return chromePageType(url, candidatePage, isIncognito);
        }
    }

    /**
     * @param url The URL to be checked.
     * @param candidatePage NativePage to return as result if the host is matched.
     * @param isIncognito Whether the page will be displayed in incognito mode.
     * @return Type of the native page defined in {@link NativePageType}, excluding pdf native page
     *     which do not have chrome or chrome-native scheme.
     */
    private static @NativePageType int chromePageType(
            GURL url, @Nullable NativePage candidatePage, boolean isIncognito) {
        if (!UrlUtilities.isChromeScheme(url)) {
            return NativePageType.NONE;
        }

        String host = url.getHost();

        if (candidatePage != null && candidatePage.getHost().equals(host)) {
            return NativePageType.CANDIDATE;
        }

        if (UrlConstants.NTP_HOST.equals(host)) {
            return NativePageType.NTP;
        } else if (UrlConstants.BOOKMARKS_HOST.equals(host)) {
            // LINT.IfChange(UseWebUiBookmarksAndroid)
            if (WebUiBuildflags.ENABLE_WEBUI_BOOKMARKS
                    && ChromeFeatureList.sUseWebUiBookmarksAndroid.isEnabled()) {
                return NativePageType.NONE;
            }
            // LINT.ThenChange(//chrome/browser/android/ntp/new_tab_page_url_handler.cc:UseWebUiBookmarksAndroid, //chrome/browser/ui/webui/bookmarks/bookmarks_ui_platform_delegate_android.cc:UseWebUiBookmarksAndroid)
            return NativePageType.BOOKMARKS;
        } else if (UrlConstants.DOWNLOADS_HOST.equals(host)) {
            if (DownloadFeatures.isAndroidDesktopWebUiDownloadsEnabled()) {
                return NativePageType.NONE;
            }
            return NativePageType.DOWNLOADS;
        } else if (UrlConstants.HISTORY_HOST.equals(host)) {
            if (HistoryFeatures.isAndroidDesktopWebUiHistoryEnabled()) {
                return NativePageType.NONE;
            }
            return NativePageType.HISTORY;
        } else if (UrlConstants.RECENT_TABS_HOST.equals(host) && !isIncognito) {
            return NativePageType.RECENT_TABS;
        } else if (UrlConstants.EXPLORE_HOST.equals(host)) {
            return NativePageType.EXPLORE;
        } else if (UrlConstants.MANAGEMENT_HOST.equals(host)) {
            // WebUI chrome://management is enabled by default on Desktop Android (which supports
            // extensions core) and gated behind an experiment flag on Mobile Android.
            if (ExtensionsBuildflags.ENABLE_EXTENSIONS_CORE
                    || ChromeFeatureList.sMigrateManagementToWebUIOnMobile.isEnabled()) {
                return NativePageType.NONE;
            }
            return NativePageType.MANAGEMENT;
        } else if ((UrlConstants.BRICKS_HOST.equals(host)
                        || UrlConstants.BRICKS_JAVA_HOST.equals(host))
                && ChromeFeatureList.isEnabled(ChromeFeatureList.ANDROID_BRICKS_NATIVE_PAGE)) {
            return NativePageType.BRICKS;
        } else if (UrlConstants.SETTINGS_HOST.equals(host)
                && SettingsInTab.isFeatureEnabled()
                && !isIncognito) {
            return NativePageType.SETTINGS;
        } else {
            return NativePageType.NONE;
        }
    }
}
