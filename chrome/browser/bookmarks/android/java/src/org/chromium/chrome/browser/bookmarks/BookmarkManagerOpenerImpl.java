// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import static org.chromium.chrome.browser.url_constants.ExtensionsUrlOverrideRegistry.isBookmarksPageOverridden;

import android.app.Activity;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.text.TextUtils;

import org.chromium.base.ContextUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.ThreadUtils;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.build.annotations.Contract;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.app.bookmarks.BookmarkActivity;
import org.chromium.chrome.browser.app.bookmarks.BookmarkEditActivity;
import org.chromium.chrome.browser.app.bookmarks.BookmarkFolderPickerActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileTokenUtils;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tabmodel.AsyncTabCreationParams;
import org.chromium.chrome.browser.tabmodel.AsyncTabLauncher;
import org.chromium.chrome.browser.tabmodel.AsyncTabLauncherFactory;
import org.chromium.chrome.browser.url_constants.UrlConstantResolver;
import org.chromium.chrome.browser.url_constants.UrlConstantResolverFactory;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkType;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.webui.WebUiBuildflags;

@NullMarked
public class BookmarkManagerOpenerImpl implements BookmarkManagerOpener {

    private static @Nullable Boolean sWebUiBookmarksBuildEnabledForTesting;

    // TODO(crbug.com/): Figure out what dependencies can be injected here.
    public BookmarkManagerOpenerImpl() {}

    // TODO(crbug.com/573205576): Align Java CachedFlag evaluation here and in NativePage with live
    // C++ FeatureList checks in HandleBookmarksURL() before Finch rollout, and consider sharing a
    // single Java helper with NativePage.
    /** Returns whether WebUI Bookmarks is enabled in both build configuration and feature flags. */
    public static boolean isWebUiBookmarksEnabled() {
        boolean buildEnabled =
                sWebUiBookmarksBuildEnabledForTesting != null
                        ? sWebUiBookmarksBuildEnabledForTesting
                        : WebUiBuildflags.ENABLE_WEBUI_BOOKMARKS;
        return buildEnabled && ChromeFeatureList.sUseWebUiBookmarksAndroid.isEnabled();
    }

    @Override
    public void showBookmarkManager(
            Activity activity, @Nullable Tab tab, Profile profile, @Nullable BookmarkId folderId) {
        ThreadUtils.assertOnUiThread();
        String url = getFirstUrlToLoad(folderId, profile);

        boolean useWebUi = isWebUiBookmarksEnabled();
        boolean isReadingList = isReadingListFolder(folderId);
        // Only record the native session-reopen action on the native UI path, since WebUI neither
        // reads nor writes `Pref.BOOKMARKS_LAST_USED_URL`.
        if ((!useWebUi || isReadingList)
                && !TextUtils.isEmpty(
                        UserPrefs.get(profile.getOriginalProfile())
                                .getString(Pref.BOOKMARKS_LAST_USED_URL))) {
            RecordUserAction.record("MobileBookmarkManagerReopenBookmarksInSameSession");
        }

        int parentTabId = tab == null ? Tab.INVALID_TAB_ID : tab.getId();
        // Reading List is only hosted in the native Android UI. When WebUI Bookmarks is enabled,
        // open Reading List in BookmarkActivity even on tablets because NativePage no longer
        // handles chrome-native://bookmarks/ tabs.
        boolean openInTab =
                useWebUi
                        ? !isReadingList
                        : DeviceFormFactor.isNonMultiDisplayContextOnTablet(activity);
        if (openInTab) {
            // TODO(crbug.com/573205576): Consider switching to an existing `chrome://bookmarks`
            // tab (matching desktop's singleton-tab behavior) instead of always creating a new
            // tab, especially on phones where repeated opens can accumulate tabs.
            showBookmarkManagerInNewTab(
                    activity,
                    parentTabId,
                    /* parentComponent= */ activity == null ? null : activity.getComponentName(),
                    url,
                    profile.isOffTheRecord());
        } else {
            showBookmarkManagerInActivity(activity, url, profile, parentTabId);
        }
    }

    /**
     * Opens the last used bookmark folder in a new tab. Used to move the bookmark manager out of
     * {@link BookmarkActivity} when the display grows to tablet width.
     *
     * @param activity The activity initiating the tab launch.
     * @param profile The profile associated with the bookmarks.
     * @param parentTabId The originating tab ID, or {@link Tab#INVALID_TAB_ID}.
     * @param parentComponent The browsing activity component that opened the manager, if known.
     */
    public void showBookmarkManagerInTab(
            Activity activity,
            Profile profile,
            @TabId int parentTabId,
            @Nullable ComponentName parentComponent) {
        showBookmarkManagerInNewTab(
                activity,
                parentTabId,
                parentComponent,
                getFirstUrlToLoad(/* folderId= */ null, profile),
                profile.isOffTheRecord());
    }

    @Override
    public void startEditActivity(Context context, Profile profile, BookmarkId bookmarkId) {
        RecordUserAction.record("MobileBookmarkManagerEditBookmark");
        Intent intent = getEditActivityIntent(context, profile, bookmarkId);
        if (context instanceof BookmarkActivity bookmarkActivity) {
            bookmarkActivity.startActivityForResult(
                    intent, BookmarkActivity.EDIT_BOOKMARK_REQUEST_CODE);
        } else {
            context.startActivity(intent);
        }
    }

    @Override
    public void startFolderPickerActivity(
            Context context, Profile profile, BookmarkId... bookmarkIds) {
        Intent intent = new Intent(context, BookmarkFolderPickerActivity.class);
        intent.putStringArrayListExtra(
                BookmarkFolderPickerActivity.INTENT_BOOKMARK_IDS,
                BookmarkUtils.bookmarkIdsToStringList(bookmarkIds));
        ProfileTokenUtils.addProfileToIntent(profile, intent);
        // When launched from BookmarkEditActivity, the folder picker is opened as a child dialog.
        // It needs to know it was opened from another bookmark dialog (to show the back arrow at
        // the root folder on desktop) and needs to report results so dismissals chain properly.
        if (context instanceof BookmarkEditActivity bookmarkEditActivity) {
            intent.putExtra(BookmarkFolderPickerActivity.INTENT_IS_FROM_BOOKMARK_DIALOG, true);
            bookmarkEditActivity.startActivityForResult(
                    intent, BookmarkEditActivity.FOLDER_PICKER_REQUEST_CODE);
        } else {
            context.startActivity(intent);
        }
    }

    @Override
    public void finishActivityOnPhone(Context context) {
        if (context instanceof BookmarkActivity bookmarkActivity) {
            bookmarkActivity.finish();
        }
    }

    @Override
    public String getLastUsedUrl(Profile profile) {
        UrlConstantResolver resolver = UrlConstantResolverFactory.getForProfile(profile);
        String url =
                UserPrefs.get(profile.getOriginalProfile()).getString(Pref.BOOKMARKS_LAST_USED_URL);
        return TextUtils.isEmpty(url) ? resolver.getBookmarksPageUrl() : url;
    }

    @Contract("null -> false")
    private static boolean isReadingListFolder(@Nullable BookmarkId folderId) {
        return folderId != null && folderId.getType() == BookmarkType.READING_LIST;
    }

    private static boolean isBookmarksPageOverriddenByExtension(Profile profile) {
        return ChromeFeatureList.sChromeNativeUrlOverriding.isEnabled()
                && isBookmarksPageOverridden(profile.isOffTheRecord());
    }

    private void showBookmarkManagerInActivity(
            Activity activity, String url, Profile profile, int parentTabId) {
        Intent intent =
                new Intent(
                        activity == null ? ContextUtils.getApplicationContext() : activity,
                        BookmarkActivity.class);
        ProfileTokenUtils.addProfileToIntent(profile, intent);
        intent.setData(Uri.parse(url));
        // Lets BookmarkActivity reopen the manager as a child tab if the display becomes tablet
        // width.
        intent.putExtra(BrowserIntentUtils.EXTRA_PARENT_TAB_ID, parentTabId);
        if (activity != null) {
            // Start from an existing activity.
            intent.putExtra(BrowserIntentUtils.EXTRA_PARENT_COMPONENT, activity.getComponentName());
            activity.startActivity(intent);
        } else {
            // Start a new task.
            intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            BrowserIntentUtils.startActivityForTrustedIntent(/* context= */ null, intent);
        }
    }

    private void showBookmarkManagerInNewTab(
            Activity activity,
            @TabId int parentTabId,
            @Nullable ComponentName parentComponent,
            String url,
            boolean incognito) {
        // Bookmarks show up as a tab on tablets and when WebUI Bookmarks is enabled on phones.
        LoadUrlParams loadUrlParams = new LoadUrlParams(url);
        AsyncTabCreationParams params =
                parentComponent != null
                        ? new AsyncTabCreationParams(loadUrlParams, parentComponent)
                        : new AsyncTabCreationParams(loadUrlParams);
        AsyncTabLauncherFactory factory =
                ServiceLoaderUtil.maybeCreate(AsyncTabLauncherFactory.class);
        assert factory != null;
        AsyncTabLauncher delegate = factory.create(incognito, activity);
        delegate.launchNewTab(params, TabLaunchType.FROM_CHROME_UI, parentTabId);
    }

    // Returns the first URL to load.
    private String getFirstUrlToLoad(@Nullable BookmarkId folderId, Profile profile) {
        String url;
        UrlConstantResolver resolver = UrlConstantResolverFactory.getForProfile(profile);
        boolean useWebUi = isWebUiBookmarksEnabled();
        if (useWebUi && isReadingListFolder(folderId)) {
            // Reading List is hosted in the native Android UI when WebUI Bookmarks is enabled.
            url = BookmarkUiState.createFolderUrl(folderId).toString();
        } else if (isBookmarksPageOverriddenByExtension(profile)) {
            url = resolver.getBookmarksPageUrl();
        } else if (useWebUi) {
            // Match desktop `chrome://bookmarks` by opening the default folder instead of reading
            // the native-only `BOOKMARKS_LAST_USED_URL` pref (which WebUI never updates).
            // `chrome://bookmarks/?id=<numeric id>` resolves legacy `BookmarkModel` node IDs.
            url =
                    folderId != null
                                    && folderId.getType() == BookmarkType.NORMAL
                                    && folderId.getId() > 0
                            ? UrlConstantResolver.getOriginalBookmarksUrl()
                                    + "?id="
                                    + folderId.getId()
                            : UrlConstantResolver.getOriginalBookmarksUrl();
        } else if (folderId == null) {
            // Load most recently visited bookmark folder.
            url = getLastUsedUrl(profile);
        } else {
            // Load a specific folder.
            url = BookmarkUiState.createFolderUrl(folderId).toString();
        }

        return TextUtils.isEmpty(url) ? resolver.getNtpUrl() : url;
    }

    private Intent getEditActivityIntent(Context context, Profile profile, BookmarkId bookmarkId) {
        Intent intent = new Intent(context, BookmarkEditActivity.class);
        intent.putExtra(BookmarkEditActivity.INTENT_BOOKMARK_ID, bookmarkId.toString());
        ProfileTokenUtils.addProfileToIntent(profile, intent);
        return intent;
    }

    static void setWebUiBookmarksBuildEnabledForTesting(boolean enabled) {
        sWebUiBookmarksBuildEnabledForTesting = enabled;
        ResettersForTesting.register(() -> sWebUiBookmarksBuildEnabledForTesting = null);
    }
}
