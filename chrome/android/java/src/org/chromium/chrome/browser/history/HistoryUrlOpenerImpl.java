// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.history;

import static android.content.Intent.ACTION_VIEW;

import android.app.Activity;
import android.content.ComponentName;
import android.content.Intent;
import android.net.Uri;
import android.provider.Browser;

import org.chromium.base.IntentUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.List;

/** {@link HistoryUrlOpener} implementation backed by {@link IntentHandler}. */
@NullMarked
public final class HistoryUrlOpenerImpl implements HistoryUrlOpener {
    private final Activity mActivity;
    private final boolean mLaunchedForApp;

    /**
     * @param activity The activity hosting the history UI.
     * @param launchedForApp Whether history was launched in app-specific mode.
     */
    public HistoryUrlOpenerImpl(Activity activity, boolean launchedForApp) {
        mActivity = activity;
        mLaunchedForApp = launchedForApp;
    }

    @Override
    public void openUrl(GURL url, @Nullable Boolean isIncognito, boolean createNewTab) {
        // Only history entries are loaded into the existing tab.
        if (HistoryFeatures.isAppSpecificHistoryEnabled() && mLaunchedForApp && !createNewTab) {
            Intent intent = new Intent(ACTION_VIEW, Uri.parse(url.getSpec()));
            intent.putExtra(
                    BrowserIntentUtils.EXTRA_PAGE_TRANSITION_TYPE,
                    HistoryContentManager.PAGE_TRANSITION_TYPE);
            mActivity.setResult(Activity.RESULT_OK, intent);
            mActivity.finish();
        } else {
            BrowserIntentUtils.startActivityForTrustedIntent(
                    /* context= */ null, getOpenUrlIntent(url, isIncognito, createNewTab));
        }
    }

    @Override
    public void openUrlsInNewTabs(List<GURL> urls, boolean isIncognito) {
        if (urls.isEmpty()) {
            return;
        }
        ArrayList<String> additionalUrls = new ArrayList<>(urls.size() - 1);
        for (int i = 1; i < urls.size(); i++) {
            additionalUrls.add(urls.get(i).getSpec());
        }

        Intent intent = getOpenUrlIntent(urls.get(0), isIncognito, /* createNewTab= */ true);
        intent.putExtra(BrowserIntentUtils.EXTRA_ADDITIONAL_URLS, additionalUrls);
        BrowserIntentUtils.startActivityForTrustedIntent(/* context= */ null, intent);
    }

    @Override
    public void openFullChromeHistory() {
        Intent fullHistoryIntent = new Intent(Intent.ACTION_MAIN);
        fullHistoryIntent.setClass(mActivity, ChromeLauncherActivity.class);
        fullHistoryIntent.putExtra(IntentHandler.EXTRA_OPEN_HISTORY, true);
        IntentUtils.addTrustedIntentExtras(fullHistoryIntent);
        mActivity.startActivity(fullHistoryIntent);
    }

    Intent getOpenUrlIntent(GURL url, @Nullable Boolean isIncognito, boolean createNewTab) {
        // Construct basic intent.
        Intent viewIntent = createOpenUrlIntent(url, mActivity);

        // Set other intent extras.
        if (isIncognito != null) {
            viewIntent.putExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, isIncognito);
        } else if (createNewTab) {
            viewIntent.putExtra(Browser.EXTRA_CREATE_NEW_TAB, true);
        } else {
            viewIntent.putExtra(
                    BrowserIntentUtils.EXTRA_TAB_OPEN_TYPE,
                    BrowserIntentUtils.TabOpenType.CLOBBER_CURRENT_TAB);
        }

        return viewIntent;
    }

    /**
     * Creates a view intent for opening the given url that is trusted and targets the correct main
     * browsing activity.
     */
    private static Intent createOpenUrlIntent(GURL url, Activity activity) {
        Intent viewIntent = new Intent(ACTION_VIEW, Uri.parse(url.getSpec()));
        viewIntent.putExtra(
                Browser.EXTRA_APPLICATION_ID, activity.getApplicationContext().getPackageName());
        viewIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        viewIntent.putExtra(
                BrowserIntentUtils.EXTRA_PAGE_TRANSITION_TYPE,
                HistoryContentManager.PAGE_TRANSITION_TYPE);
        // Determine component or class name.
        ComponentName component;
        if (activity instanceof HistoryActivity) { // phone
            component =
                    IntentUtils.safeGetParcelableExtra(
                            activity.getIntent(), BrowserIntentUtils.EXTRA_PARENT_COMPONENT);
        } else { // tablet
            component = activity.getComponentName();
        }
        if (component != null) {
            BrowserIntentUtils.setNonAliasedComponentForMainBrowsingActivity(viewIntent, component);
        } else {
            viewIntent.setClass(activity, ChromeLauncherActivity.class);
        }
        IntentUtils.addTrustedIntentExtras(viewIntent);
        return viewIntent;
    }
}
