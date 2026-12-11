// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.logo;

import android.graphics.Bitmap;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;

/** Provides access to the search provider's logo via the C++ LogoService. */
@NullMarked
public class LogoBridge {
    private final JniUniquePtr<NativeLogoBridge> mNativeLogoBridge;

    @JniType("::LogoBridge")
    interface NativeLogoBridge extends JniTypeToken {}

    /** A logo for a search provider (e.g. the Yahoo! logo or Google doodle). */
    public static class Logo {
        /** The logo image. Non-null. */
        public final Bitmap image;

        /** The dark mode logo image. May be null. */
        public final @Nullable Bitmap darkImage;

        /** The URL to navigate to when the user clicks on the logo. */
        public final @Nullable String onClickUrl;

        /** The accessibility text describing the logo. */
        public final @Nullable String altText;

        /**
         * The URL to download animated GIF logo. If null, there is no animated logo to download.
         */
        public final @Nullable String animatedLogoUrl;

        /**
         * The URL to download dark mode animated GIF logo. If null, there is no dark animated logo
         * to download.
         */
        public final @Nullable String darkAnimatedLogoUrl;

        /** The URL to ping when the logo is shown. */
        public final @Nullable String logUrl;

        /** The URL to ping when the dark mode logo is shown. */
        public final @Nullable String darkLogUrl;

        /** The URL to ping when the CTA image is shown. */
        public final @Nullable String ctaLogUrl;

        /** The URL to ping when the dark mode CTA image is shown. */
        public final @Nullable String darkCtaLogUrl;

        @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
        public Logo(
                Bitmap image,
                @Nullable Bitmap darkImage,
                @Nullable String onClickUrl,
                @Nullable String altText,
                @Nullable String animatedLogoUrl,
                @Nullable String darkAnimatedLogoUrl,
                @Nullable String logUrl,
                @Nullable String darkLogUrl,
                @Nullable String ctaLogUrl,
                @Nullable String darkCtaLogUrl) {
            this.image = image;
            this.darkImage = darkImage;
            this.onClickUrl = onClickUrl;
            this.altText = altText;
            this.animatedLogoUrl = animatedLogoUrl;
            this.darkAnimatedLogoUrl = darkAnimatedLogoUrl;
            this.logUrl = logUrl;
            this.darkLogUrl = darkLogUrl;
            this.ctaLogUrl = ctaLogUrl;
            this.darkCtaLogUrl = darkCtaLogUrl;
        }
    }

    /** Observer for receiving the logo when it's available. */
    public interface LogoObserver {
        /**
         * Called when the cached or fresh logo is available. This may be called up to two times,
         * once with the cached logo and once with a freshly downloaded logo.
         *
         * @param logo The search provider's logo.
         * @param fromCache Whether the logo was loaded from the cache.
         */
        @CalledByNative
        void onLogoAvailable(Logo logo, boolean fromCache);
    }

    /** Receives click-tracking data returned when a doodle impression is logged. */
    interface ImpressionCallback {
        /**
         * Called when the impression logging request completes.
         *
         * @param targetUrlParams Query parameters (e.g. {@code ved=...}) to append to the
         *     click-through URL.
         * @param interactionLogUrl The resolved URL to ping when the doodle is clicked.
         */
        @CalledByNative
        void onImpressionRecorded(
                @JniType("std::optional<std::string>") @Nullable String targetUrlParams,
                @JniType("std::optional<std::string>") @Nullable String interactionLogUrl);
    }

    /**
     * Creates a LogoBridge for getting the logo of the default search provider.
     *
     * @param profile Profile of the tab that will show the logo.
     */
    public LogoBridge(Profile profile) {
        mNativeLogoBridge = LogoBridgeJni.get().init(profile);
    }

    /**
     * Cleans up the C++ side of this class. After calling this, LogoObservers passed to
     * getCurrentLogo() will no longer receive updates.
     */
    void destroy() {
        mNativeLogoBridge.destroy();
    }

    /**
     * Gets the current logo for the default search provider.
     *
     * @param logoObserver The observer to receive the cached and/or fresh logos when they're
     *     available. logoObserver.onLogoAvailable() may be called synchronously if the cached logo
     *     is already available.
     */
    void getCurrentLogo(LogoObserver logoObserver) {
        LogoBridgeJni.get().getCurrentLogo(mNativeLogoBridge, logoObserver);
    }

    /**
     * Records a doodle impression and passes returned click-tracking data to {@code callback}.
     *
     * @param logUrl The URL to ping to record the impression.
     * @param callback Receives parsed click-tracking data when the request completes.
     */
    void recordImpression(String logUrl, ImpressionCallback callback) {
        LogoBridgeJni.get().recordImpression(mNativeLogoBridge, logUrl, callback);
    }

    @CalledByNative
    private static Logo createLogo(
            @JniType("SkBitmap") Bitmap image,
            @JniType("SkBitmap") @Nullable Bitmap darkImage,
            @JniType("std::optional<std::string>") @Nullable String onClickUrl,
            @JniType("std::optional<std::string>") @Nullable String altText,
            @JniType("std::optional<std::string>") @Nullable String gifUrl,
            @JniType("std::optional<std::string>") @Nullable String darkGifUrl,
            @JniType("std::optional<std::string>") @Nullable String logUrl,
            @JniType("std::optional<std::string>") @Nullable String darkLogUrl,
            @JniType("std::optional<std::string>") @Nullable String ctaLogUrl,
            @JniType("std::optional<std::string>") @Nullable String darkCtaLogUrl) {
        return new Logo(
                image,
                darkImage,
                onClickUrl,
                altText,
                gifUrl,
                darkGifUrl,
                logUrl,
                darkLogUrl,
                ctaLogUrl,
                darkCtaLogUrl);
    }

    @NativeMethods
    interface Natives {
        JniUniquePtr<NativeLogoBridge> init(@JniType("Profile*") Profile profile);

        void getCurrentLogo(JniPtr<NativeLogoBridge> self, LogoObserver logoObserver);

        void recordImpression(
                JniPtr<NativeLogoBridge> self,
                @JniType("std::string") String logUrl,
                ImpressionCallback callback);
    }
}
