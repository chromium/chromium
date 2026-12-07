// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.reader_mode;

import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.Callback;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.TriState;
import org.chromium.base.TriStateUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.navigation_interception.InterceptNavigationDelegate;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.web_distiller.core.DistillerHeuristicsType;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtils;
import org.chromium.content_public.browser.WebContents;
import org.chromium.url.GURL;

/** A helper class for using Reader Mode. */
@JNINamespace("reader_mode::android")
@NullMarked
public class ReaderModeTabUtils {
    /** Triggering heuristics encoded in native enum DistillerHeuristicsType. */
    private static @Nullable Integer sHeuristics;

    /** Used to specify whether mobile friendly is enabled for testing purposes. */
    private static @TriState int sExcludeMobileFriendlyForTesting;

    @DistillerHeuristicsType private static @Nullable Integer sHeuristicsForTesting;

    private ReaderModeTabUtils() {}

    /**
     * Distills the given WebContents and waits for the result. If the distillation succeeds, then
     * the Viewer is opened via a navigation.
     *
     * @param webContents The WebContents to distill.
     * @param callback The callback which will be called upon success/failure of the distillation.
     */
    public static void distillCurrentPageAndViewIfSuccessful(
            WebContents webContents, Callback<Boolean> callback) {
        ReaderModeTabUtilsJni.get().distillCurrentPageAndViewIfSuccessful(webContents, callback);
    }

    /**
     * Starts distillation in the source {@link WebContents}. The viewer needs to be handled
     * elsewhere.
     *
     * @param webContents the WebContents to distill.
     */
    public static void distillCurrentPage(WebContents webContents) {
        ReaderModeTabUtilsJni.get().distillCurrentPage(webContents);
    }

    /**
     * Starts distillation in the source {@link WebContents} while navigating the destination {@link
     * WebContents} to view the distilled content. This does not take ownership of any of the
     * WebContents.
     *
     * @param sourceWebContents the WebContents to distill.
     * @param destinationWebContents the WebContents to display the distilled content in.
     */
    public static void distillAndView(
            WebContents sourceWebContents, WebContents destinationWebContents) {
        ReaderModeTabUtilsJni.get().distillAndView(sourceWebContents, destinationWebContents);
    }

    /**
     * Returns the formatted version of the original URL of a distillation, given the original URL.
     *
     * @param url The original URL.
     * @return the formatted URL of the original page.
     */
    public static String getFormattedUrlFromOriginalDistillerUrl(GURL url) {
        return ReaderModeTabUtilsJni.get().getFormattedUrlFromOriginalDistillerUrl(url);
    }

    /**
     * Detect if any heuristic is being used to determine if a page is distillable. This is testing
     * if the heuristic is not "NONE".
     *
     * @return True if heuristics are being used to detect distillable pages.
     */
    public static boolean isDistillerHeuristicsEnabled() {
        return getDistillerHeuristics() != DistillerHeuristicsType.NONE;
    }

    /**
     * Check if the distiller is reporting every page as distillable.
     *
     * @return True if heuristic is ALWAYS_TRUE.
     */
    public static boolean isHeuristicAlwaysTrue() {
        return getDistillerHeuristics() == DistillerHeuristicsType.ALWAYS_TRUE;
    }

    /**
     * Returns whether the navigation is an exit from Reader Mode back to the original article.
     *
     * @param previousUrl The URL of the previously seen page.
     * @param currentUrl The URL of the current page.
     * @return whether the navigation is an exit from Reader Mode.
     */
    public static boolean isExitingReaderMode(
            @Nullable GURL previousUrl, @Nullable GURL currentUrl) {
        if (previousUrl == null || currentUrl == null) return false;
        if (!WebDistillerUrlUtils.isDistilledPage(previousUrl)
                || WebDistillerUrlUtils.isDistilledPage(currentUrl)) {
            return false;
        }
        GURL originalUrl = WebDistillerUrlUtils.getOriginalUrlFromDistillerUrl(previousUrl);
        return !GURL.isEmptyOrInvalid(originalUrl) && originalUrl.equalsIgnoringRef(currentUrl);
    }

    /** Returns whether the reader mode accessibility setting is enabled. */
    public static boolean isReaderModeAccessibilitySettingEnabled(Profile profile) {
        return UserPrefs.get(profile).getBoolean(Pref.READER_FOR_ACCESSIBILITY);
    }

    /**
     * Check if the distiller should report mobile-friendly pages as non-distillable.
     *
     * @return True if heuristic is ADABOOST_MODEL, and "Simplified view for accessibility" is
     *     disabled.
     */
    public static boolean shouldExcludeMobileFriendly(Tab tab) {
        if (sExcludeMobileFriendlyForTesting != TriState.NOT_SET) {
            return sExcludeMobileFriendlyForTesting == TriState.TRUE;
        }

        return !isReaderModeAccessibilitySettingEnabled(tab.getProfile())
                && getDistillerHeuristics() == DistillerHeuristicsType.ADABOOST_MODEL;
    }

    public static void setExcludeMobileFriendlyForTesting(boolean excludeForTesting) {
        sExcludeMobileFriendlyForTesting = TriStateUtils.from(excludeForTesting);
        ResettersForTesting.register(() -> sExcludeMobileFriendlyForTesting = TriState.NOT_SET);
    }

    /** Set a test value of DistillerHeuristicsType. */
    public static void setDistillerHeuristicsForTesting(
            @DistillerHeuristicsType Integer distillerHeuristicsType) {
        sHeuristicsForTesting = distillerHeuristicsType;
        ResettersForTesting.register(() -> sHeuristicsForTesting = null);
    }

    /** Cached version of ReaderModeTabUtilsJni.get().getDistillerHeuristics(). */
    public static @DistillerHeuristicsType int getDistillerHeuristics() {
        if (sHeuristicsForTesting != null) {
            return sHeuristicsForTesting;
        }
        if (sHeuristics == null) {
            sHeuristics = ReaderModeTabUtilsJni.get().getDistillerHeuristics();
        }
        return sHeuristics;
    }

    /**
     * Set an InterceptNavigationDelegate on a WebContents.
     *
     * @param delegate The navigation delegate.
     * @param webContents The WebContents to bind the delegate to.
     */
    public static void setInterceptNavigationDelegate(
            InterceptNavigationDelegate delegate, WebContents webContents) {
        ReaderModeTabUtilsJni.get().setInterceptNavigationDelegate(delegate, webContents);
    }

    @NativeMethods
    public interface Natives {
        void distillCurrentPageAndViewIfSuccessful(
                WebContents webContents,
                @JniType("base::OnceCallback<void(bool)>") Callback<Boolean> callback);

        void distillCurrentPage(WebContents webContents);

        void distillAndView(WebContents sourceWebContents, WebContents destinationWebContents);

        @JniType("std::u16string")
        String getFormattedUrlFromOriginalDistillerUrl(GURL url);

        int getDistillerHeuristics();

        void setInterceptNavigationDelegate(
                InterceptNavigationDelegate delegate, WebContents webContents);
    }
}
