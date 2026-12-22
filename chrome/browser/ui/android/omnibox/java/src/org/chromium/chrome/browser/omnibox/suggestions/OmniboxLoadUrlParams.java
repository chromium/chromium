// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteDelegate.AutocompleteLoadCallback;
import org.chromium.chrome.browser.page_load_metrics.ChromeNavigationInitiator;
import org.chromium.ui.base.PageTransition;

import java.util.Map;

/** Holds parameters for AutocompleteDelegate.LoadUrl. */
@NullMarked
public class OmniboxLoadUrlParams {
    public final String url;
    public final @PageTransition int transitionType;
    public final long inputStartTimestamp;
    public final boolean openInNewTab;
    public final boolean openInNewWindow;
    public final boolean openInBackground;
    public final byte @Nullable [] postData;
    public final Map<String, String> extraHeaders;
    public final @Nullable AutocompleteLoadCallback callback;
    public final boolean isRecentlyClosedTab;
    public final boolean urlTypedWithHttpScheme;
    public final @Nullable @ChromeNavigationInitiator Integer navigationInitiator;

    private OmniboxLoadUrlParams(
            String url,
            @PageTransition int transitionType,
            long inputStartTimestamp,
            boolean openInNewTab,
            boolean openInNewWindow,
            boolean openInBackground,
            byte @Nullable [] postData,
            Map<String, String> extraHeaders,
            @Nullable AutocompleteLoadCallback callback,
            boolean isRecentlyClosedTab,
            boolean urlTypedWithHttpScheme,
            @Nullable @ChromeNavigationInitiator Integer navigationInitiator) {
        this.url = url;
        this.transitionType = transitionType;
        this.inputStartTimestamp = inputStartTimestamp;
        this.openInNewTab = openInNewTab;
        this.openInNewWindow = openInNewWindow;
        this.openInBackground = openInBackground;
        this.postData = postData;
        this.extraHeaders = extraHeaders;
        this.callback = callback;
        this.isRecentlyClosedTab = isRecentlyClosedTab;
        this.urlTypedWithHttpScheme = urlTypedWithHttpScheme;
        this.navigationInitiator = navigationInitiator;
    }

    /** The builder class for {@link OmniboxLoadUrlParams}. */
    public static class Builder {
        public String url;
        public @PageTransition int transitionType;
        public long inputStartTimestamp;
        public boolean openInNewTab;
        public boolean openInNewWindow;
        public boolean openInBackground;
        public byte @Nullable [] postData;
        public Map<String, String> extraHeaders = Map.of();
        public @Nullable AutocompleteLoadCallback callback;
        public boolean isRecentlyClosedTab;
        public boolean urlTypedWithHttpScheme;
        public @Nullable @ChromeNavigationInitiator Integer navigationInitiator;

        /**
         * @param url the URL will be loaded.
         * @param transitionType One of PAGE_TRANSITION static constants in ContentView.
         */
        public Builder(String url, @PageTransition int transitionType) {
            this.url = url;
            this.transitionType = transitionType;
        }

        /**
         * @param inputStartTimestamp the timestamp of the event in the location bar that triggered
         *     this URL load.
         * @return This builder instance.
         */
        public Builder setInputStartTimestamp(long inputStartTimestamp) {
            this.inputStartTimestamp = inputStartTimestamp;
            return this;
        }

        /**
         * Set Whether the URL will be loaded in a new tab.
         *
         * @param openInNewTab Whether the URL will be loaded in a new tab.
         * @return This builder instance.
         */
        public Builder setOpenInNewTab(boolean openInNewTab) {
            this.openInNewTab = openInNewTab;
            return this;
        }

        /**
         * Set Whether the URL will be loaded in a new window.
         *
         * @param openInNewWindow Whether the URL will be loaded in a new window.
         * @return This builder instance.
         */
        public Builder setOpenInNewWindow(boolean openInNewWindow) {
            this.openInNewWindow = openInNewWindow;
            return this;
        }

        /**
         * Sets whether the URL will be loaded in the background.
         *
         * @param openInBackground Whether the URL will be loaded in the background.
         * @return This builder instance.
         */
        public Builder setOpenInBackground(boolean openInBackground) {
            this.openInBackground = openInBackground;
            return this;
        }

        /**
         * Set the post data of this load, and its type.
         *
         * @param postData Post data for this http post load.
         * @return This builder instance.
         */
        public Builder setPostData(byte @Nullable [] postData) {
            this.postData = postData;
            return this;
        }

        /**
         * Set the extra headers for this navigation.
         *
         * @param extraHeaders Extra headers to be included with the HTTP request.
         * @return This builder instance.
         */
        public Builder setExtraHeaders(Map<String, String> extraHeaders) {
            this.extraHeaders = extraHeaders;
            return this;
        }

        /**
         * Specify callback to be invoked once the URL is loaded.
         *
         * @param callback The callback to be invoked.
         * @return This builder instance.
         */
        public Builder setAutocompleteLoadCallback(AutocompleteLoadCallback callback) {
            this.callback = callback;
            return this;
        }

        /**
         * Set whether the URL belongs to a recently closed tab, which the embedder may restore
         * instead of loading the URL.
         *
         * @param isRecentlyClosedTab Whether the URL belongs to a recently closed tab.
         * @return This builder instance.
         */
        public Builder setIsRecentlyClosedTab(boolean isRecentlyClosedTab) {
            this.isRecentlyClosedTab = isRecentlyClosedTab;
            return this;
        }

        /**
         * Set whether the user explicitly typed the URL with an {@code http://} scheme, opting out
         * of HTTPS upgrades in non-strict modes.
         */
        public Builder setUrlTypedWithHttpScheme(boolean urlTypedWithHttpScheme) {
            this.urlTypedWithHttpScheme = urlTypedWithHttpScheme;
            return this;
        }

        /**
         * Sets the explicit {@link ChromeNavigationInitiator} for this navigation, if any.
         *
         * @param navigationInitiator The navigation initiator, or {@code null} if none.
         * @return This builder instance.
         */
        public Builder setNavigationInitiator(
                @Nullable @ChromeNavigationInitiator Integer navigationInitiator) {
            this.navigationInitiator = navigationInitiator;
            return this;
        }

        /** Builds the OmniboxLoadUrlParams. */
        public OmniboxLoadUrlParams build() {
            return new OmniboxLoadUrlParams(
                    url,
                    transitionType,
                    inputStartTimestamp,
                    openInNewTab,
                    openInNewWindow,
                    openInBackground,
                    postData,
                    extraHeaders,
                    callback,
                    isRecentlyClosedTab,
                    urlTypedWithHttpScheme,
                    navigationInitiator);
        }
    }
}
