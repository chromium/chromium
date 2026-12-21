// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions.action;

import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;

import org.chromium.base.IntentUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.contextual_tasks.ContextualTasksUtils;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabwindow.TabWindowInfo;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.ui.lens.LensOverlayCoordinator;
import org.chromium.chrome.browser.ui.lens.LensOverlayInvocationSource;
import org.chromium.components.browser_ui.settings.SettingsNavigation.SettingsFragment;
import org.chromium.components.omnibox.AutocompleteInput.SiteSearchData;
import org.chromium.components.omnibox.action.OmniboxAction;
import org.chromium.components.omnibox.action.OmniboxActionDelegate;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.WebContents;
import org.chromium.url.GURL;

import java.util.function.Consumer;
import java.util.function.Supplier;

/** Handle the events related to {@link OmniboxAction}. */
@NullMarked
public class OmniboxActionDelegateImpl implements OmniboxActionDelegate {
    /** Callback to bring the tab window to foreground and switch to the tab. */
    @NullMarked
    public interface BringTabToFrontCallback {
        /**
         * Invoked to bring the tab window to foreground and switch to the tab.
         *
         * @param tabWindowInfo The info of the {@link Tab}.
         * @param url The page url of the {@link Tab}.
         * @return Whether the tab was brought to the front.
         */
        boolean onResult(TabWindowInfo tabWindowInfo, GURL url);
    }

    private final Context mContext;
    private final Consumer<String> mOpenUrlInExistingTabElseNewTabCb;
    private final Runnable mOpenIncognitoTabCb;
    private final Runnable mOpenPasswordSettingsCb;
    private final Supplier<@Nullable Tab> mTabSupplier;
    private final @Nullable Runnable mOpenQuickDeleteCb;
    private final Supplier<@Nullable TabWindowManager> mTabWindowManagerSupplier;
    private final BringTabToFrontCallback mBringTabToFrontCallback;
    private @Nullable Consumer<@Nullable SiteSearchData> mOnKeywordModeEnteredCb;

    public OmniboxActionDelegateImpl(
            Context context,
            Supplier<@Nullable Tab> tabSupplier,
            Consumer<String> openUrlInExistingTabElseNewTabCb,
            Runnable openIncognitoTabCb,
            Runnable openPasswordSettingsCb,
            @Nullable Runnable openQuickDeleteCb,
            Supplier<@Nullable TabWindowManager> tabWindowManagerSupplier,
            BringTabToFrontCallback bringTabToFrontCallback) {
        mContext = context;
        mTabSupplier = tabSupplier;
        mOpenUrlInExistingTabElseNewTabCb = openUrlInExistingTabElseNewTabCb;
        mOpenIncognitoTabCb = openIncognitoTabCb;
        mOpenPasswordSettingsCb = openPasswordSettingsCb;
        mOpenQuickDeleteCb = openQuickDeleteCb;
        mTabWindowManagerSupplier = tabWindowManagerSupplier;
        mBringTabToFrontCallback = bringTabToFrontCallback;
    }

    @Override
    public void handleClearBrowsingData() {
        if (mOpenQuickDeleteCb != null) {
            mOpenQuickDeleteCb.run();
        } else {
            openSettingsPage(SettingsFragment.CLEAR_BROWSING_DATA);
        }
    }

    @Override
    public void openIncognitoTab() {
        mOpenIncognitoTabCb.run();
    }

    @Override
    public void openPasswordManager() {
        mOpenPasswordSettingsCb.run();
    }

    @Override
    public void openSettingsPage(@SettingsFragment int fragment) {
        SettingsNavigationFactory.createSettingsNavigation().startSettings(mContext, fragment);
    }

    @Override
    public boolean isIncognito() {
        var tab = mTabSupplier.get();
        return (tab != null && tab.isIncognito());
    }

    @Override
    public void loadPageInCurrentTab(String url) {
        var tab = mTabSupplier.get();
        if (tab != null && tab.isUserInteractable()) {
            tab.loadUrl(new LoadUrlParams(url));
        } else {
            mOpenUrlInExistingTabElseNewTabCb.accept(url);
        }
    }

    @Override
    public boolean startActivity(Intent intent) {
        try {
            if (IntentUtils.intentTargetsSelf(intent)) {
                IntentUtils.addTrustedIntentExtras(intent);
            }
            mContext.startActivity(intent);
            return true;
        } catch (ActivityNotFoundException e) {
        }
        return false;
    }

    @Override
    public boolean switchToTab(int tabId, GURL url) {
        TabWindowManager tabWindowManager = mTabWindowManagerSupplier.get();
        if (tabWindowManager == null) return false;

        TabWindowInfo tabWindowInfo = tabWindowManager.getTabWindowInfoById(tabId);
        if (tabWindowInfo == null || tabWindowInfo.windowId == TabWindowManager.INVALID_WINDOW_ID) {
            return false;
        }

        return mBringTabToFrontCallback.onResult(tabWindowInfo, url);
    }

    @Override
    public void setSiteSearchData(@Nullable SiteSearchData siteSearchData) {
        if (mOnKeywordModeEnteredCb != null) {
            mOnKeywordModeEnteredCb.accept(siteSearchData);
        }
    }

    public void setOnKeywordModeEnteredCb(
            @Nullable Consumer<@Nullable SiteSearchData> onKeywordModeEnteredCb) {
        mOnKeywordModeEnteredCb = onKeywordModeEnteredCb;
    }

    @Override
    public void openLensOverlay() {
        Tab tab = mTabSupplier.get();
        if (tab == null) return;
        if (ContextualTasksUtils.shouldShowAskGoogleEntryPoint(
                tab, ChromeFeatureList.sContextualTasksEntryPointsOmnibox)) {
            ContextualTasksUtils.openAskGoogleAboutThisPage(
                    tab, LensOverlayInvocationSource.OMNIBOX_PAGE_ACTION);
            return;
        }
        if (tab.getWebContents() == null
                || !ChromeFeatureList.isEnabled(ChromeFeatureList.LENS_OVERLAY_ANDROID)) {
            return;
        }
        LensOverlayCoordinator.getOrCreateForTab(tab)
                .start(LensOverlayInvocationSource.OMNIBOX_PAGE_ACTION);
    }

    @Override
    public void issueContextualSearchQuery(GURL url) {
        Tab tab = mTabSupplier.get();
        WebContents webContents = tab != null ? tab.getWebContents() : null;
        if (webContents == null) {
            loadPageInCurrentTab(url.getSpec());
            return;
        }
        // Falls back to loading the suggestion URL in the tab when the contextual flow is
        // unavailable (e.g. not on Desktop Android, or the feature param is disabled).
        ContextualTasksUtils.issueOmniboxContextualQuery(webContents, url);
    }
}
