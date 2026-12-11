// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import android.app.Activity;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.provider.Browser;
import android.text.format.DateUtils;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkItem;
import org.chromium.components.bookmarks.BookmarkType;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.ui.base.PageTransition;

import java.util.ArrayList;
import java.util.List;
import java.util.function.Supplier;

/** Opens bookmarks via intents, or executes {@code javascript:} bookmarklets on the current tab. */
@NullMarked
public class BookmarkOpenerImpl implements BookmarkOpener {
    private final Supplier<@Nullable Profile> mProfileSupplier;
    private final Context mContext;
    private final @Nullable ComponentName mComponentName;
    private final @Nullable MultiInstanceManager mMultiInstanceManager;
    private final @Nullable Supplier<@Nullable Tab> mCurrentTabSupplier;

    /**
     * Constructs a {@link BookmarkOpenerImpl}. Off-the-record profiles from {@code profileSupplier}
     * are normalized via {@link Profile#getOriginalProfile()}.
     *
     * @param profileSupplier Supplies the active regular or off-the-record {@link Profile}.
     * @param context The android activity context, used to build the intent to open bookmarks.
     * @param componentName The name of the parent component, or null if unknown (e.g. when launched
     *     without a parent activity).
     * @param multiInstanceManager The multi instance manager.
     * @param currentTabSupplier Supplies the active tab for bookmarklet execution, if available.
     */
    public BookmarkOpenerImpl(
            Supplier<@Nullable Profile> profileSupplier,
            Context context,
            @Nullable ComponentName componentName,
            @Nullable MultiInstanceManager multiInstanceManager,
            @Nullable Supplier<@Nullable Tab> currentTabSupplier) {
        mProfileSupplier = profileSupplier;
        mContext = context;
        mComponentName = componentName;
        mMultiInstanceManager = multiInstanceManager;
        mCurrentTabSupplier = currentTabSupplier;
    }

    @Override
    public boolean openBookmarkInCurrentTab(BookmarkId id, boolean incognito) {
        if (id == null) return false;
        BookmarkItem item = getBookmarkModel().getBookmarkById(id);
        if (item == null || item.isFolder()) return false;
        if (BookmarkUtils.isJavascriptBookmark(item)) {
            return openJavascriptBookmarkInCurrentTab(item, incognito);
        }
        maybeMarkReadingListItemAsRead(item);
        recordMetricsForOpenBookmarkInCurrentTab(item);

        Intent intent = createBasicOpenIntent(item, incognito, /* opensNewTabByDefault= */ false);
        launchIntent(intent);

        return true;
    }

    private boolean openJavascriptBookmarkInCurrentTab(BookmarkItem item, boolean incognito) {
        // Run in-process on a live web tab since IntentHandler drops javascript: URIs across IPC.
        Tab currentTab = mCurrentTabSupplier == null ? null : mCurrentTabSupplier.get();
        if (currentTab == null
                || currentTab.isDestroyed()
                || currentTab.isNativePage()
                || currentTab.isFrozen()
                || currentTab.isOffTheRecord() != incognito) {
            return false;
        }
        recordMetricsForOpenBookmarkInCurrentTab(item);
        currentTab.loadUrl(
                new LoadUrlParams(item.getUrl().getSpec(), PageTransition.AUTO_BOOKMARK));
        return true;
    }

    @Override
    public boolean openBookmarksInNewTabs(
            List<BookmarkId> bookmarkIds,
            boolean incognito,
            @Nullable @TabLaunchType Integer tabLaunchType,
            @Nullable Bundle extras) {
        Intent intent = createBatchOpenIntent(bookmarkIds, incognito);
        if (intent == null) return false;

        if (tabLaunchType != null) {
            intent.putExtra(BrowserIntentUtils.EXTRA_TAB_LAUNCH_TYPE, tabLaunchType.intValue());
            if (tabLaunchType == TabLaunchType.FROM_LONGPRESS_BACKGROUND_IN_GROUP) {
                intent.putExtra(BrowserIntentUtils.EXTRA_OPEN_ADDITIONAL_URLS_IN_TAB_GROUP, true);
            }
        }
        if (extras != null) {
            intent.putExtras(extras);
        }

        launchIntent(intent);

        return true;
    }

    private void launchIntent(Intent intent) {
        if (mMultiInstanceManager != null) {
            int windowId = mMultiInstanceManager.getCurrentInstanceId();
            if (windowId != MultiInstanceManager.INVALID_WINDOW_ID) {
                intent.putExtra(BrowserIntentUtils.EXTRA_WINDOW_ID, windowId);
                if (MultiWindowUtils.launchIntentInInstance(intent, windowId)) {
                    return;
                }
            }
        }
        BrowserIntentUtils.startActivityForTrustedIntent(mContext, intent);
    }

    @Override
    public boolean openBookmarksInNewWindow(
            List<BookmarkId> bookmarkIds, boolean incognito, @Nullable Bundle extras) {
        Intent intent = createBatchOpenIntent(bookmarkIds, incognito);
        if (intent == null) return false;

        intent.putExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_WINDOW, incognito);

        Activity activity = ContextUtils.activityFromContext(mContext);
        if (activity != null) {
            Class<? extends Activity> targetActivity =
                    MultiWindowUtils.getInstance().getOpenInOtherWindowActivity(activity);
            if (targetActivity != null) {
                MultiWindowUtils.setOpenInOtherWindowIntentExtras(intent, activity, targetActivity);
            }

            if (MultiWindowUtils.isMultiInstanceApi31Enabled()) {
                intent.addFlags(Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
                intent.putExtra(BrowserIntentUtils.EXTRA_PREFER_NEW, true);
            }
        }

        if (extras != null) intent.putExtras(extras);

        BrowserIntentUtils.startActivityForTrustedIntent(mContext, intent);

        return true;
    }

    private @Nullable Intent createBatchOpenIntent(
            List<BookmarkId> bookmarkIds, boolean incognito) {
        if (bookmarkIds.isEmpty()) return null;

        BookmarkModel bookmarkModel = getBookmarkModel();
        List<BookmarkItem> bookmarksToOpen = new ArrayList<>();
        for (BookmarkId id : bookmarkIds) {
            BookmarkItem item = bookmarkModel.getBookmarkById(id);
            // Bookmarklets require an active page context and cannot open in new tabs or windows.
            if (!BookmarkUtils.canOpenBookmarkInNewTab(item)) {
                continue;
            }
            maybeMarkReadingListItemAsRead(item);
            bookmarksToOpen.add(item);
        }
        if (bookmarksToOpen.isEmpty()) return null;
        recordMetricsForOpenBookmarksInNewTabs(bookmarksToOpen);

        // Pass URLs in forward order [A, B, C]; ChromeTabCreator handles background
        // insertion order internally without manual list reversal.
        BookmarkItem firstItem = bookmarksToOpen.remove(0);
        ArrayList<String> additionalUrls = new ArrayList<>();
        for (BookmarkItem item : bookmarksToOpen) {
            additionalUrls.add(item.getUrl().getSpec());
        }

        Intent intent =
                createBasicOpenIntent(firstItem, incognito, /* opensNewTabByDefault= */ true);
        intent.putExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, incognito);
        intent.putExtra(BrowserIntentUtils.EXTRA_ADDITIONAL_URLS, additionalUrls);
        return intent;
    }

    @Override
    public boolean isOpenInNewWindowSupported() {
        Activity activity = ContextUtils.activityFromContext(mContext);
        boolean supportedPreApi31 =
                activity != null
                        && !MultiWindowUtils.isMultiInstanceApi31Enabled()
                        && MultiWindowUtils.getInstance()
                                .isLinkNavigationToOtherWindowSupported(activity);
        return MultiWindowUtils.isLinkNavigationToNewWindowSupported() || supportedPreApi31;
    }

    @Override
    public boolean openBookmarksInNewTabGroup(
            List<BookmarkId> bookmarkIds, boolean incognito, @Nullable String title) {
        Bundle extras = new Bundle();
        if (title != null) {
            extras.putString(BrowserIntentUtils.EXTRA_TAB_GROUP_TITLE, title);
        }
        extras.putBoolean(BrowserIntentUtils.EXTRA_DISABLE_INITIALIZE_RENDERER, true);
        extras.putBoolean(BrowserIntentUtils.EXTRA_OPEN_ADDITIONAL_URLS_IN_TAB_GROUP, true);
        return openBookmarksInNewTabs(
                bookmarkIds, incognito, TabLaunchType.FROM_BOOKMARK_BAR_BACKGROUND, extras);
    }

    @Override
    public boolean openFolderBookmarksInNewTabs(
            BookmarkId folderId,
            boolean incognito,
            @Nullable @TabLaunchType Integer tabLaunchType) {
        List<BookmarkId> bookmarksToOpen = extractBookmarkChildrenFromFolder(folderId);
        if (bookmarksToOpen.isEmpty()) return false;

        Bundle extras = new Bundle();
        extras.putBoolean(BrowserIntentUtils.EXTRA_DISABLE_INITIALIZE_RENDERER, true);
        return openBookmarksInNewTabs(bookmarksToOpen, incognito, tabLaunchType, extras);
    }

    @Override
    public boolean openFolderBookmarksInNewWindow(BookmarkId folderId, boolean incognito) {
        List<BookmarkId> bookmarksToOpen = extractBookmarkChildrenFromFolder(folderId);
        if (bookmarksToOpen.isEmpty()) return false;
        return openBookmarksInNewWindow(bookmarksToOpen, incognito);
    }

    @Override
    public boolean openFolderBookmarksInNewTabGroup(
            BookmarkId folderId, boolean incognito, @Nullable String title) {
        List<BookmarkId> bookmarksToOpen = extractBookmarkChildrenFromFolder(folderId);
        if (bookmarksToOpen.isEmpty()) return false;
        return openBookmarksInNewTabGroup(bookmarksToOpen, incognito, title);
    }

    @VisibleForTesting
    List<BookmarkId> extractBookmarkChildrenFromFolder(BookmarkId folderId) {
        BookmarkModel bookmarkModel = getBookmarkModel();
        List<BookmarkId> children = bookmarkModel.getChildIds(folderId);
        List<BookmarkId> bookmarksToOpen = new ArrayList<>();
        for (BookmarkId childId : children) {
            BookmarkItem child = bookmarkModel.getBookmarkById(childId);
            if (child != null && !child.isFolder()) {
                bookmarksToOpen.add(childId);
            }
        }
        return bookmarksToOpen;
    }

    private Intent createBasicOpenIntent(
            BookmarkItem item, boolean incognito, boolean opensNewTabByDefault) {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(item.getUrl().getSpec()));
        intent.putExtra(
                Browser.EXTRA_APPLICATION_ID, mContext.getApplicationContext().getPackageName());
        intent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        intent.putExtra(
                BrowserIntentUtils.EXTRA_PAGE_TRANSITION_TYPE, PageTransition.AUTO_BOOKMARK);
        intent.putExtra(
                BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, item.getId().toString());

        if (mComponentName != null) {
            BrowserIntentUtils.setNonAliasedComponentForMainBrowsingActivity(
                    intent, mComponentName);
        } else {
            // If no parent component name is available (e.g. BookmarkActivity launched without a
            // parent activity), send the intent through ChromeLauncherActivity instead to avoid
            // crashing. See crbug.com/40470797.
            intent.setClassName(
                    mContext.getApplicationContext(),
                    BrowserIntentUtils.CHROME_LAUNCHER_ACTIVITY_CLASS_NAME);
        }

        // Reading list has special back button behavior which brings the reading list back up
        // as the first back action when viewing an item. This is driven by the FROM_READING_LIST
        // TabLaunchType.
        if (item.getId().getType() == BookmarkType.READING_LIST) {
            intent.putExtra(
                    BrowserIntentUtils.EXTRA_TAB_LAUNCH_TYPE, TabLaunchType.FROM_READING_LIST);
            intent.putExtra(Browser.EXTRA_CREATE_NEW_TAB, true);
            intent.putExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, incognito);
        } else if (opensNewTabByDefault) {
            intent.putExtra(Browser.EXTRA_CREATE_NEW_TAB, true);
        } else {
            intent.putExtra(
                    BrowserIntentUtils.EXTRA_TAB_OPEN_TYPE,
                    BrowserIntentUtils.TabOpenType.CLOBBER_CURRENT_TAB);
        }

        IntentUtils.addTrustedIntentExtras(intent);
        return intent;
    }

    private void maybeMarkReadingListItemAsRead(BookmarkItem item) {
        if (item.getId().getType() == BookmarkType.READING_LIST) {
            getBookmarkModel().setReadStatusForReadingList(item.getId(), /* read= */ true);
        }
    }

    private BookmarkModel getBookmarkModel() {
        return BookmarkModel.getForProfile(getOriginalProfile());
    }

    private Profile getOriginalProfile() {
        Profile profile = mProfileSupplier.get();
        assert profile != null;
        return profile.getOriginalProfile();
    }

    // Metrics

    private void recordMetricsForOpenBookmarkInCurrentTab(BookmarkItem item) {
        RecordUserAction.record("MobileBookmarkManagerEntryOpened");
        recordTypeOpened(item, "Bookmarks.OpenBookmarkType");
        recordTimeSinceAdded(item, "Bookmarks.OpenBookmarkTimeInterval2.");
        recordBookmarkURLOpened();
    }

    private void recordMetricsForOpenBookmarksInNewTabs(List<BookmarkItem> items) {
        RecordUserAction.record("MobileBookmarkManagerMultipleEntriesOpened");

        for (BookmarkItem item : items) {
            recordTypeOpened(item, "Bookmarks.MultipleOpened.OpenBookmarkType");
            recordTimeSinceAdded(item, "Bookmarks.MultipleOpened.OpenBookmarkTimeInterval2.");
            recordBookmarkURLOpened();
        }
    }

    private String bookmarkTypeToHistogramSuffix(@BookmarkType int type) {
        switch (type) {
            case BookmarkType.NORMAL:
                return "Normal";
            case BookmarkType.PARTNER:
                return "Partner";
            case BookmarkType.READING_LIST:
                return "ReadingList";
        }
        assert false : "Unknown BookmarkType";
        return "";
    }

    private void recordTypeOpened(BookmarkItem item, String histogram) {
        RecordHistogram.recordEnumeratedHistogram(
                histogram, item.getId().getType(), BookmarkType.LAST + 1);
    }

    private void recordTimeSinceAdded(BookmarkItem item, String histogramPrefix) {
        RecordHistogram.recordCustomTimesHistogram(
                histogramPrefix + bookmarkTypeToHistogramSuffix(item.getId().getType()),
                System.currentTimeMillis() - item.getDateAdded(),
                1,
                DateUtils.DAY_IN_MILLIS * 30,
                50);
    }

    private void recordBookmarkURLOpened() {
        RecordHistogram.recordBooleanHistogram("Bookmarks.MobileBookmarkManager.OpenedURL", true);
    }
}
