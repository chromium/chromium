// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.searchwidget;

import android.content.Context;

import androidx.annotation.ColorInt;
import androidx.annotation.ColorRes;

import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.omnibox.FuseboxSessionState;
import org.chromium.chrome.browser.omnibox.LocationBarDataProvider;
import org.chromium.chrome.browser.omnibox.NewTabPageDelegate;
import org.chromium.chrome.browser.omnibox.UrlBarData;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityPreferencesManager;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.components.metrics.OmniboxEventProtosIntDef.PageClassification;
import org.chromium.components.security_state.ConnectionMaliciousContentStatus;
import org.chromium.components.security_state.ConnectionSecurityLevel;
import org.chromium.url.GURL;

@NullMarked
public class SearchBoxDataProvider implements LocationBarDataProvider {
    private final NonNullObservableSupplier<@ControlsPosition Integer> mToolbarPosition =
            ObservableSuppliers.createNonNull(ControlsPosition.TOP);
    private final FuseboxSessionState mFuseboxSessionState = new FuseboxSessionState();

    private @PageClassification int mPageClassification;
    private @ColorInt int mPrimaryColor;
    private @Nullable GURL mGurl;
    private boolean mIsIncognitoBranded;
    private boolean mIsOffTheRecord;

    /**
     * Initializes this instance of the SearchBoxDataProvider.
     *
     * @param context current context
     * @param isIncognitoBranded whether the current session is incognito branded (for UI styling)
     * @param isOffTheRecord whether the current session is off-the-record
     */
    public void initialize(Context context, boolean isIncognitoBranded, boolean isOffTheRecord) {
        assert !isIncognitoBranded || isOffTheRecord;
        mPrimaryColor = ChromeColors.getPrimaryBackgroundColor(context, isIncognitoBranded);
        mIsIncognitoBranded = isIncognitoBranded;
        mIsOffTheRecord = isOffTheRecord;
    }

    public void destroy() {
        mFuseboxSessionState.destroy();
    }

    @Override
    public boolean isUsingBrandColor() {
        return false;
    }

    @Override
    public boolean isIncognito() {
        // Matches LocationBarModel.isIncognito(); remaining callers of this deprecated method
        // gate privacy/OTR behavior and URL routing rather than Incognito UI styling.
        return mIsOffTheRecord;
    }

    @Override
    public boolean isIncognitoBranded() {
        return mIsIncognitoBranded;
    }

    @Override
    public boolean isOffTheRecord() {
        return mIsOffTheRecord;
    }

    @Override
    public UrlBarData getUrlBarData() {
        return UrlBarData.EMPTY;
    }

    @Override
    public String getTitle() {
        return "";
    }

    @Override
    public @Nullable Tab getTab() {
        return null;
    }

    @Override
    public boolean hasTab() {
        return false;
    }

    @Override
    public FuseboxSessionState getFuseboxSessionState() {
        return mFuseboxSessionState;
    }

    @Override
    public int getPrimaryColor() {
        return mPrimaryColor;
    }

    @Override
    public NewTabPageDelegate getNewTabPageDelegate() {
        return NewTabPageDelegate.EMPTY;
    }

    @Override
    public boolean isLoading() {
        return false;
    }

    @Override
    public void addObserver(Observer observer) {}

    @Override
    public void removeObserver(Observer observer) {}

    @Override
    public GURL getCurrentGurl() {
        if (GURL.isEmptyOrInvalid(mGurl)) {
            mGurl = SearchActivityPreferencesManager.getCurrent().searchEngineUrl;
        }

        return mGurl;
    }

    @Override
    public boolean isOfflinePage() {
        return false;
    }

    @Override
    public int getSecurityLevel() {
        return ConnectionSecurityLevel.NONE;
    }

    @Override
    public @ConnectionMaliciousContentStatus int getMaliciousContentStatus() {
        return ConnectionMaliciousContentStatus.NONE;
    }

    @Override
    public @PageClassification int getPageClassification(boolean prefetch) {
        return mPageClassification;
    }

    @Override
    public int getSecurityIconResource(boolean isTablet) {
        return 0;
    }

    @Override
    public @ColorRes int getSecurityIconColorStateList() {
        return 0;
    }

    @Override
    public int getSecurityIconContentDescriptionResourceId() {
        return 0;
    }

    public void setPageClassification(@PageClassification int pageClassification) {
        mPageClassification = pageClassification;
    }

    void setCurrentUrl(@Nullable GURL url) {
        mGurl = url;
    }

    @Override
    public NonNullObservableSupplier<@ControlsPosition Integer> getToolbarPositionSupplier() {
        return mToolbarPosition;
    }
}
