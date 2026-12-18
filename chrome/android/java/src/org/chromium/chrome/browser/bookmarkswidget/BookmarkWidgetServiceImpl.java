// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarkswidget;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.PendingIntent;
import android.appwidget.AppWidgetManager;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.graphics.Bitmap;
import android.net.Uri;
import android.os.Bundle;
import android.text.TextUtils;
import android.util.LruCache;
import android.view.ContextThemeWrapper;
import android.view.View;
import android.widget.RemoteViews;
import android.widget.RemoteViewsService.RemoteViewsFactory;

import androidx.annotation.BinderThread;
import androidx.annotation.UiThread;
import androidx.annotation.VisibleForTesting;

import com.google.android.apps.chrome.appwidget.bookmarks.BookmarkThumbnailWidgetProvider;

import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.Log;
import org.chromium.base.ThreadUtils;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.Contract;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.base.SplitCompatRemoteViewsService;
import org.chromium.chrome.browser.bookmarks.BookmarkListEntry;
import org.chromium.chrome.browser.bookmarks.BookmarkModel;
import org.chromium.chrome.browser.bookmarks.BookmarkModelObserver;
import org.chromium.chrome.browser.bookmarks.BookmarkNodeMaskBit;
import org.chromium.chrome.browser.bookmarks.BookmarkUiPrefs;
import org.chromium.chrome.browser.bookmarks.ImprovedBookmarkQueryHandler;
import org.chromium.chrome.browser.init.ChromeBrowserInitializer;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.night_mode.SystemNightModeMonitor;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.ui.favicon.FaviconUtils;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkItem;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.browser_ui.widget.RoundedIconGenerator;
import org.chromium.components.favicon.IconType;
import org.chromium.components.favicon.LargeIconBridge;
import org.chromium.components.favicon.LargeIconBridge.LargeIconCallback;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.ViewUtils;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicReference;

/**
 * Service to support the bookmarks widget.
 *
 * <p>This provides the list of bookmarks to show in the widget via a RemoteViewsFactory (the
 * RemoteViews equivalent of an Adapter), and updates the widget when the bookmark model changes.
 *
 * <p>Threading note: Be careful! Android calls some methods in this class on the UI thread and
 * others on (multiple) binder threads. Additionally, all interaction with the BookmarkModel must
 * happen on the UI thread. To keep the situation clear, every non-static method is annotated with
 * either {@link UiThread} or {@link BinderThread}.
 */
@NullMarked
public class BookmarkWidgetServiceImpl extends SplitCompatRemoteViewsService.Impl {
    private static final String TAG = "BookmarkWidget";
    private static final String ACTION_CHANGE_FOLDER_SUFFIX = ".CHANGE_FOLDER";
    @VisibleForTesting static final String PREF_CURRENT_FOLDER = "bookmarkswidget.current_folder";
    @VisibleForTesting static final String EXTRA_FOLDER_ID = "folderId";

    @UiThread
    @Override
    public @Nullable RemoteViewsFactory onGetViewFactory(Intent intent) {
        int widgetId = IntentUtils.safeGetIntExtra(intent, AppWidgetManager.EXTRA_APPWIDGET_ID, -1);
        if (widgetId < 0) {
            Log.w(TAG, "Missing EXTRA_APPWIDGET_ID!");
            return null;
        }
        return new BookmarkAdapter(assumeNonNull(getService()), widgetId);
    }

    static String getChangeFolderAction() {
        return ContextUtils.getApplicationContext().getPackageName() + ACTION_CHANGE_FOLDER_SUFFIX;
    }

    static SharedPreferences getWidgetState(int widgetId) {
        return ContextUtils.getApplicationContext()
                .getSharedPreferences(
                        String.format(Locale.US, "widgetState-%d", widgetId), Context.MODE_PRIVATE);
    }

    static void deleteWidgetState(int widgetId) {
        SharedPreferences preferences = getWidgetState(widgetId);
        if (preferences != null) preferences.edit().clear().apply();
    }

    private static boolean isActiveWidgetId(int widgetId) {
        if (widgetId < 0) return false;
        Context context = ContextUtils.getApplicationContext();
        AppWidgetManager appWidgetManager = AppWidgetManager.getInstance(context);
        if (appWidgetManager == null) return false;
        int[] activeWidgetIds =
                appWidgetManager.getAppWidgetIds(BookmarkWidgetProvider.getComponentName(context));
        if (activeWidgetIds == null) return false;
        for (int activeId : activeWidgetIds) {
            if (activeId == widgetId) return true;
        }
        return false;
    }

    static @Nullable BookmarkId parseBookmarkId(@Nullable String bookmarkIdString) {
        if (TextUtils.isEmpty(bookmarkIdString)) {
            return null;
        }
        BookmarkId bookmarkId = BookmarkId.getBookmarkIdFromString(bookmarkIdString);
        if (bookmarkId.getId() < 0 || !bookmarkId.toString().equals(bookmarkIdString)) {
            return null;
        }
        return bookmarkId;
    }

    static void changeFolder(Intent intent) {
        int widgetId = IntentUtils.safeGetIntExtra(intent, AppWidgetManager.EXTRA_APPWIDGET_ID, -1);
        BookmarkId folderId =
                parseBookmarkId(IntentUtils.safeGetStringExtra(intent, EXTRA_FOLDER_ID));
        if (folderId != null && isActiveWidgetId(widgetId)) {
            SharedPreferences prefs = getWidgetState(widgetId);
            prefs.edit().putString(PREF_CURRENT_FOLDER, folderId.toString()).apply();
            redrawWidget(widgetId);
        }
    }

    /**
     * Redraws / refreshes a bookmark widget.
     *
     * @param widgetId The ID of the widget to redraw.
     */
    static void redrawWidget(int widgetId) {
        AppWidgetManager appWidgetManager =
                AppWidgetManager.getInstance(ContextUtils.getApplicationContext());
        if (appWidgetManager != null) {
            appWidgetManager.notifyAppWidgetViewDataChanged(widgetId, R.id.bookmarks_list);
        }
    }

    @Contract("null -> false")
    private static boolean isProfileUsable(@Nullable Profile profile) {
        return profile != null && !profile.shutdownStarted() && profile.isNativeInitialized();
    }

    /** Called when the BookmarkLoader has finished loading the bookmark folder. */
    private interface BookmarkLoaderCallback {
        @UiThread
        void onBookmarksLoaded(
                @Nullable BookmarkItem folder,
                @Nullable BookmarkItem parent,
                @Nullable List<BookmarkListEntry> entries);
    }

    /**
     * Loads bookmark data asynchronously, and returns the result via BookmarkLoaderCallback.
     *
     * <p>This class must be used only on the UI thread.
     */
    private static class BookmarkLoader {
        private @Nullable BookmarkLoaderCallback mCallback;
        private @Nullable BookmarkItem mFolder;
        private @Nullable BookmarkItem mParent;
        private @Nullable List<BookmarkListEntry> mEntries;
        private BookmarkModel mBookmarkModel;
        private ImprovedBookmarkQueryHandler mQueryHandler;
        private @Nullable BookmarkUiPrefs mBookmarkUiPrefs;

        @UiThread
        @Initializer
        public void initialize(
                Profile profile, final BookmarkId folderId, BookmarkLoaderCallback callback) {
            mCallback = callback;
            mBookmarkModel = BookmarkModel.getForProfile(profile);
            mBookmarkUiPrefs = new BookmarkUiPrefs(UserPrefs.get(profile));
            mQueryHandler =
                    new ImprovedBookmarkQueryHandler(
                            mBookmarkModel,
                            mBookmarkUiPrefs,
                            /* shoppingService= */ null,
                            BookmarkNodeMaskBit.NONE);
            mBookmarkModel.finishLoadingBookmarkModel(() -> loadBookmarks(folderId));
        }

        @UiThread
        private void loadBookmarks(BookmarkId folderId) {
            if (mCallback == null) {
                destroy();
                return;
            }
            // Load the requested folder if it exists. Otherwise, fall back to the default folder.
            if (folderId != null) {
                mFolder = mBookmarkModel.getBookmarkById(folderId);
            }
            if (mFolder == null || !mFolder.isFolder()) {
                folderId = mBookmarkModel.getDefaultBookmarkFolder();
                mFolder = mBookmarkModel.getBookmarkById(folderId);
            }
            assertNonNull(folderId);
            assertNonNull(mFolder);

            mParent = mBookmarkModel.getBookmarkById(mFolder.getParentId());
            mEntries = mQueryHandler.buildBookmarkListForParent(folderId, /* powerFilter= */ null);

            BookmarkLoaderCallback callback = mCallback;
            mCallback = null;
            callback.onBookmarksLoaded(mFolder, mParent, mEntries);
            destroy();
        }

        @UiThread
        void cancel() {
            BookmarkLoaderCallback callback = mCallback;
            mCallback = null;
            destroy();
            if (callback != null) {
                callback.onBookmarksLoaded(
                        /* folder= */ null, /* parent= */ null, /* entries= */ null);
            }
        }

        @UiThread
        private void destroy() {
            if (mBookmarkUiPrefs != null) {
                mBookmarkUiPrefs.destroy();
                mBookmarkUiPrefs = null;
            }
        }
    }

    /** Provides the RemoteViews, one per bookmark, to be shown in the widget. */
    @VisibleForTesting
    static class BookmarkAdapter implements RemoteViewsFactory, SystemNightModeMonitor.Observer {
        private static final class BookmarkSnapshot {
            static final BookmarkSnapshot EMPTY =
                    new BookmarkSnapshot(
                            /* folder= */ null, /* parent= */ null, /* entries= */ null);

            final @Nullable BookmarkItem mFolder;
            final @Nullable BookmarkItem mParent;
            final @Nullable List<BookmarkListEntry> mEntries;

            BookmarkSnapshot(
                    @Nullable BookmarkItem folder,
                    @Nullable BookmarkItem parent,
                    @Nullable List<BookmarkListEntry> entries) {
                mFolder = folder;
                mParent = parent;
                mEntries = entries;
            }
        }

        private static final int HEADER_HEIGHT_DP = 48;
        private static final int EMPTY_MESSAGE_TEXT_HEIGHT_DP = 24;
        private static final int EMPTY_MESSAGE_HORIZONTAL_PADDING_DP = 16;
        private static final int MAX_FAVICON_CACHE_SIZE = 16;
        private static final long FAVICON_FETCH_TIMEOUT_MS = 5000;

        // Can be accessed on any thread
        private final Context mContext;
        private final int mWidgetId;
        private final SharedPreferences mPreferences;
        private final int mMinIconSizePx;
        private final int mDisplayedIconSize;
        private final LruCache<GURL, Bitmap> mFaviconCache = new LruCache<>(MAX_FAVICON_CACHE_SIZE);
        private int mIconColor;

        // Accessed only on the UI thread
        private @Nullable Profile mProfile;
        private @Nullable BookmarkModel mBookmarkModel;
        private @Nullable BookmarkModelObserver mBookmarkModelObserver;
        private ProfileManager.@Nullable Observer mProfileManagerObserver;
        private @Nullable BookmarkLoader mActiveLoader;
        private final List<CountDownLatch> mPendingFaviconLatches = new ArrayList<>();
        private final RoundedIconGenerator mIconGenerator;
        private @Nullable LargeIconBridge mLargeIconBridge;

        // Accessed only on binder threads.
        private @Nullable BookmarkItem mCurrentFolder;
        private @Nullable BookmarkItem mParentFolder;
        private final List<BookmarkListEntry> mEntries;

        @UiThread
        public BookmarkAdapter(Context context, int widgetId) {
            mContext = context;
            mWidgetId = widgetId;
            mPreferences = getWidgetState(mWidgetId);
            Resources res = mContext.getResources();
            mMinIconSizePx = (int) res.getDimension(R.dimen.default_favicon_min_size);
            mDisplayedIconSize = res.getDimensionPixelSize(R.dimen.default_favicon_size);
            mIconGenerator = FaviconUtils.createRoundedRectangleIconGenerator(mContext);
            mIconColor = getIconColor(mContext);
            SystemNightModeMonitor.getInstance().addObserver(this);
            mEntries = new ArrayList<>();
        }

        @UiThread
        @Override
        public void onCreate() {
            // Required to be applied here redundantly to prevent crashes in the cases where the
            // package data is deleted or the Chrome application forced to stop.
            ChromeBrowserInitializer.getInstance().handleSynchronousStartup();
            if (isWidgetNewlyCreated()) {
                RecordUserAction.record("BookmarkNavigatorWidgetAdded");
            }

            mProfile = ProfileManager.getLastUsedRegularProfile();
            Profile profile = mProfile;
            if (!isProfileUsable(profile)) {
                mProfile = null;
                return;
            }

            mBookmarkModel = BookmarkModel.getForProfile(profile);
            mLargeIconBridge = new LargeIconBridge(profile);
            mBookmarkModelObserver =
                    new BookmarkModelObserver() {
                        @Override
                        public void bookmarkModelLoaded() {
                            // Do nothing. No need to refresh.
                        }

                        @Override
                        public void bookmarkModelChanged() {
                            mFaviconCache.evictAll();
                            redrawWidget(mWidgetId);
                        }
                    };
            mBookmarkModel.addObserver(mBookmarkModelObserver);
            mProfileManagerObserver =
                    new ProfileManager.Observer() {
                        @Override
                        public void onProfileAdded(Profile addedProfile) {}

                        @Override
                        public void onProfileDestroyed(Profile destroyedProfile) {
                            if (destroyedProfile.equals(mProfile)) {
                                teardownProfileResources();
                                redrawWidget(mWidgetId);
                            }
                        }
                    };
            ProfileManager.addObserver(mProfileManagerObserver);
        }

        @UiThread
        private void teardownProfileResources() {
            if (mProfileManagerObserver != null) {
                ProfileManager.removeObserver(mProfileManagerObserver);
                mProfileManagerObserver = null;
            }
            if (mActiveLoader != null) {
                BookmarkLoader activeLoader = mActiveLoader;
                mActiveLoader = null;
                activeLoader.cancel();
            }
            if (mBookmarkModel != null && mBookmarkModelObserver != null) {
                mBookmarkModel.removeObserver(mBookmarkModelObserver);
            }
            mBookmarkModelObserver = null;
            mBookmarkModel = null;
            if (mLargeIconBridge != null) {
                mLargeIconBridge.destroy();
                mLargeIconBridge = null;
            }
            for (CountDownLatch latch : mPendingFaviconLatches) {
                latch.countDown();
            }
            mPendingFaviconLatches.clear();
            mProfile = null;
            mFaviconCache.evictAll();
        }

        @UiThread
        private boolean isWidgetNewlyCreated() {
            // This method relies on the fact that PREF_CURRENT_FOLDER is not yet
            // set when onCreate is called for a newly created widget.
            String serializedFolder = mPreferences.getString(PREF_CURRENT_FOLDER, null);
            return serializedFolder == null;
        }

        @UiThread
        private void refreshWidget() {
            if (!isProfileUsable(mProfile)) return;
            mContext.sendBroadcast(
                    new Intent(
                                    BookmarkWidgetProvider.getBookmarkAppWidgetUpdateAction(
                                            mContext),
                                    null,
                                    mContext,
                                    BookmarkThumbnailWidgetProvider.class)
                            .putExtra(AppWidgetManager.EXTRA_APPWIDGET_ID, mWidgetId));
        }

        // ---------------------------------------------------------------- //
        // Methods below this line are called on binder threads.            //
        // ---------------------------------------------------------------- //
        // Different methods may be called on *different* binder threads,   //
        // but the system ensures that the effects of each method call will //
        // be visible before the next method is called. Thus, additional    //
        // synchronization is not needed when accessing mCurrentFolder.     //
        // ---------------------------------------------------------------- //

        @BinderThread
        @Override
        public void onDestroy() {
            PostTask.runOrPostTask(
                    TaskTraits.UI_DEFAULT,
                    () -> {
                        SystemNightModeMonitor.getInstance().removeObserver(this);
                        teardownProfileResources();
                    });
            mFaviconCache.evictAll();
            deleteWidgetState(mWidgetId);
        }

        @BinderThread
        @Override
        public void onDataSetChanged() {
            updateBookmarkList();
        }

        @BinderThread
        private void updateBookmarkList() {
            BookmarkId folderId =
                    BookmarkId.getBookmarkIdFromString(
                            mPreferences.getString(PREF_CURRENT_FOLDER, null));

            // Blocks until bookmarks are loaded from the UI thread.
            loadBookmarks(folderId);

            if (mCurrentFolder != null) {
                mPreferences
                        .edit()
                        .putString(PREF_CURRENT_FOLDER, mCurrentFolder.getId().toString())
                        .apply();
            }
        }

        @BinderThread
        private void loadBookmarks(final BookmarkId folderId) {
            final CountDownLatch latch = new CountDownLatch(1);
            final AtomicReference<@Nullable BookmarkSnapshot> resultRef = new AtomicReference<>();
            // A reference of BookmarkLoader is needed in binder thread to
            // prevent it from being garbage collected.
            final BookmarkLoader bookmarkLoader = new BookmarkLoader();
            PostTask.runOrPostTask(
                    TaskTraits.UI_DEFAULT,
                    () -> {
                        Profile profile = mProfile;
                        if (!isProfileUsable(profile)) {
                            resultRef.set(BookmarkSnapshot.EMPTY);
                            latch.countDown();
                            return;
                        }
                        if (mActiveLoader != null) {
                            BookmarkLoader previousLoader = mActiveLoader;
                            mActiveLoader = null;
                            previousLoader.cancel();
                        }
                        mActiveLoader = bookmarkLoader;
                        bookmarkLoader.initialize(
                                profile,
                                folderId,
                                (@Nullable BookmarkItem folder,
                                        @Nullable BookmarkItem parent,
                                        @Nullable List<BookmarkListEntry> entries) -> {
                                    if (mActiveLoader == bookmarkLoader) {
                                        mActiveLoader = null;
                                    }
                                    resultRef.set(new BookmarkSnapshot(folder, parent, entries));
                                    latch.countDown();
                                });
                    });
            try {
                latch.await();
            } catch (InterruptedException e) {
                Log.e(TAG, "Unable to load bookmarks", e);
                Thread.currentThread().interrupt();
                return;
            }
            BookmarkSnapshot snapshot = resultRef.get();
            if (snapshot != null) {
                mCurrentFolder = snapshot.mFolder;
                mParentFolder = snapshot.mParent;
                mEntries.clear();
                if (snapshot.mEntries != null) {
                    mEntries.addAll(snapshot.mEntries);
                }
            }
        }

        private @Nullable BookmarkListEntry getBookmarkAtPosition(int position) {
            if (mEntries == null || position < 0 || position >= mEntries.size()) {
                return null;
            }
            return mEntries.get(position);
        }

        @BinderThread
        @Override
        public int getViewTypeCount() {
            return 3;
        }

        @BinderThread
        @Override
        public boolean hasStableIds() {
            return false;
        }

        @BinderThread
        @Override
        public int getCount() {
            // On some Sony devices, getCount() could be called before onDatasetChanged()
            // returns. If it happens, refresh widget until the bookmarks are all loaded.
            if (mCurrentFolder == null
                    || !mPreferences
                            .getString(PREF_CURRENT_FOLDER, "")
                            .equals(mCurrentFolder.getId().toString())) {
                PostTask.runOrPostTask(TaskTraits.UI_DEFAULT, this::refreshWidget);
            }
            if (mCurrentFolder == null) {
                return 0;
            }
            int count = mEntries.size() + (mParentFolder != null ? 1 : 0);
            if (mEntries.isEmpty()) {
                // When empty, include an empty message row inside the collection so that the empty
                // state and the folder items are delivered atomically in the same dataset payload,
                // eliminating any desync.
                count++;
            }
            return count;
        }

        @BinderThread
        @Override
        public long getItemId(int position) {
            if (mParentFolder != null) {
                if (position == 0) {
                    assertNonNull(mCurrentFolder);
                    // mCurrentFolder is BookmarkItem:getId -> BookmarkId:getId -> long
                    return mCurrentFolder.getId().getId();
                }
                position--;
            }

            BookmarkListEntry entry = getBookmarkAtPosition(position);
            if (entry == null) return BookmarkId.INVALID_FOLDER_ID;
            if (entry.getBookmarkItem() != null) {
                return entry.getBookmarkItem().getId().getId();
            }

            // Bookmark widget section headers don't have stable IDs.
            return position;
        }

        @BinderThread
        @Override
        public RemoteViews getLoadingView() {
            return new RemoteViews(mContext.getPackageName(), R.layout.bookmark_widget_item);
        }

        @BinderThread
        @Override
        public @Nullable RemoteViews getViewAt(int position) {
            // Handle navigation bookmark item to the parent folder.
            if (mParentFolder != null) {
                // The position 0 is saved for an entry of the current folder used to go up.
                // This is not the case when the current node has no parent (it's the root node).
                if (position == 0) {
                    if (mCurrentFolder == null) return getLoadingView();
                    return createUpView();
                }
                position--;
            }

            if (mEntries.isEmpty() && position == 0) {
                return createEmptyItemView();
            }

            BookmarkListEntry entry = getBookmarkAtPosition(position);
            if (entry == null) return getLoadingView();

            if (entry.getViewType() == BookmarkListEntry.ViewType.SECTION_HEADER) {
                return createHeaderView(entry, position);
            }

            return createBookmarkView(entry);
        }

        @Override
        public void onSystemNightModeChanged() {
            mIconColor = getIconColor(mContext);
            if (!isProfileUsable(mProfile)) return;
            redrawWidget(mWidgetId);
        }

        private RemoteViews createUpView() {
            assertNonNull(mCurrentFolder);
            assertNonNull(mParentFolder);
            RemoteViews views =
                    new RemoteViews(mContext.getPackageName(), R.layout.bookmark_widget_item);
            views.setTextViewText(R.id.title, mCurrentFolder.getTitle());
            views.setInt(R.id.back_button, "setColorFilter", mIconColor);
            setWidgetItemBackButtonVisible(true, views);

            Intent fillIn =
                    new Intent(getChangeFolderAction())
                            .putExtra(AppWidgetManager.EXTRA_APPWIDGET_ID, mWidgetId)
                            .putExtra(EXTRA_FOLDER_ID, mParentFolder.getId().toString());
            views.setOnClickFillInIntent(R.id.list_item, fillIn);
            return views;
        }

        private RemoteViews createHeaderView(BookmarkListEntry entry, int position) {
            RemoteViews headerViews =
                    new RemoteViews(
                            mContext.getPackageName(), R.layout.bookmark_widget_section_header);
            headerViews.setTextViewText(R.id.title, entry.getTitle(mContext.getResources()));
            // Headers are not clickable.
            Intent emptyIntent = new Intent();
            PendingIntent pendingIntent =
                    PendingIntent.getBroadcast(
                            mContext, position, emptyIntent, PendingIntent.FLAG_IMMUTABLE);
            headerViews.setOnClickPendingIntent(R.id.title, pendingIntent);
            return headerViews;
        }

        private RemoteViews createBookmarkView(BookmarkListEntry entry) {
            BookmarkItem item = entry.getBookmarkItem();
            assertNonNull(item);

            // All other view types are rendered as bookmark widget item.
            RemoteViews views =
                    new RemoteViews(mContext.getPackageName(), R.layout.bookmark_widget_item);

            // Set the title of the bookmark. Use the url as a backup.
            String title = entry.getTitle(mContext.getResources());
            views.setTextViewText(
                    R.id.title, TextUtils.isEmpty(title) ? item.getUrl().getSpec() : title);

            Intent fillIn;

            if (item.isFolder()) {
                views.setInt(R.id.favicon, "setColorFilter", mIconColor);
                views.setImageViewResource(R.id.favicon, R.drawable.ic_folder_blue_24dp);

                fillIn =
                        new Intent(getChangeFolderAction())
                                .putExtra(AppWidgetManager.EXTRA_APPWIDGET_ID, mWidgetId)
                                .putExtra(EXTRA_FOLDER_ID, item.getId().toString());
            } else {
                // Clear any color filter so that it doesn't cover the favicon bitmap.
                views.setInt(R.id.favicon, "setColorFilter", 0);
                views.setImageViewBitmap(R.id.favicon, loadFavicon(item.getUrl()));

                fillIn = new Intent(Intent.ACTION_VIEW);
                fillIn.putExtra(
                        BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID,
                        item.getId().toString());
                if (!item.getUrl().isEmpty()) {
                    fillIn.addCategory(Intent.CATEGORY_BROWSABLE)
                            .setData(Uri.parse(item.getUrl().getSpec()));
                } else {
                    fillIn.addCategory(Intent.CATEGORY_LAUNCHER);
                }
            }
            setWidgetItemBackButtonVisible(false, views);
            views.setOnClickFillInIntent(R.id.list_item, fillIn);
            return views;
        }

        @BinderThread
        @VisibleForTesting
        @Nullable Bitmap loadFavicon(GURL url) {
            ThreadUtils.assertOnBackgroundThread();
            Bitmap cachedFavicon = mFaviconCache.get(url);
            if (cachedFavicon != null) {
                return cachedFavicon;
            }
            CountDownLatch latch = new CountDownLatch(1);
            AtomicReference<@Nullable Bitmap> faviconRef = new AtomicReference<>();
            PostTask.postTask(
                    TaskTraits.UI_DEFAULT,
                    () -> {
                        if (!isProfileUsable(mProfile) || mLargeIconBridge == null) {
                            latch.countDown();
                            return;
                        }
                        LargeIconCallback callback =
                                (@Nullable Bitmap icon, int fallbackColor, boolean _, int _) -> {
                                    mPendingFaviconLatches.remove(latch);
                                    if (icon == null) {
                                        mIconGenerator.setBackgroundColor(fallbackColor);
                                        icon = mIconGenerator.generateIconForUrl(url);
                                    } else {
                                        icon =
                                                Bitmap.createScaledBitmap(
                                                        icon,
                                                        mDisplayedIconSize,
                                                        mDisplayedIconSize,
                                                        /* filter= */ true);
                                    }
                                    if (icon != null) {
                                        mFaviconCache.put(url, icon);
                                    }
                                    faviconRef.set(icon);
                                    latch.countDown();
                                };
                        mPendingFaviconLatches.add(latch);
                        boolean willRunCallback =
                                mLargeIconBridge.getLargeIconForUrl(
                                        url, mMinIconSizePx, mDisplayedIconSize, callback);
                        // LargeIconBridge does not invoke the callback when it declines the request
                        // (e.g. for NTP or about:blank URLs). Fall back to a generated icon so the
                        // pending task still completes; otherwise the widget never finishes
                        // loading.
                        if (!willRunCallback) {
                            callback.onLargeIconAvailable(
                                    /* icon= */ null,
                                    LargeIconBridge.DEFAULT_ICON_FALLBACK_COLOR,
                                    /* isFallbackColorDefault= */ true,
                                    IconType.INVALID);
                        }
                    });
            try {
                if (!latch.await(FAVICON_FETCH_TIMEOUT_MS, TimeUnit.MILLISECONDS)) {
                    Log.w(TAG, "Timed out waiting for favicon");
                }
            } catch (InterruptedException e) {
                Log.e(TAG, "Unable to load favicon", e);
            }
            return faviconRef.get();
        }

        private RemoteViews createEmptyItemView() {
            RemoteViews views =
                    new RemoteViews(mContext.getPackageName(), R.layout.bookmark_widget_empty_item);

            AppWidgetManager appWidgetManager = AppWidgetManager.getInstance(mContext);
            if (appWidgetManager != null) {
                int heightDp = getCurrentWidgetHeightDp(appWidgetManager);
                if (heightDp > 0) {
                    int topPaddingDp = calculateEmptyItemTopPaddingDp(heightDp);
                    // RemoteViews#setViewPadding accepts padding values in physical pixels (px).
                    int topPaddingPx = ViewUtils.dpToPx(mContext, topPaddingDp);
                    int horizontalPaddingPx =
                            ViewUtils.dpToPx(mContext, EMPTY_MESSAGE_HORIZONTAL_PADDING_DP);
                    views.setViewPadding(
                            R.id.empty_item_container,
                            horizontalPaddingPx,
                            topPaddingPx,
                            horizontalPaddingPx,
                            0);
                }
            }
            return views;
        }

        /**
         * Returns the height of the widget in portrait orientation, in dp.
         *
         * <p>The options bundle reports both orientations at once so that rotating the screen needs
         * no re-render or round trip to this provider: the taller portrait height is stored in
         * OPTION_APPWIDGET_MAX_HEIGHT and the shorter landscape one in OPTION_APPWIDGET_MIN_HEIGHT.
         */
        private static int getPortraitWidgetHeightDp(Bundle options) {
            return options.getInt(AppWidgetManager.OPTION_APPWIDGET_MAX_HEIGHT, 0);
        }

        /**
         * Returns the height of the widget in landscape orientation, in dp. See {@link
         * #getPortraitWidgetHeightDp}.
         */
        private static int getLandscapeWidgetHeightDp(Bundle options) {
            return options.getInt(AppWidgetManager.OPTION_APPWIDGET_MIN_HEIGHT, 0);
        }

        /**
         * Returns the height of the widget in the current orientation, in dp, or 0 if the host
         * reported none. OPTION_APPWIDGET_SIZES would list the sizes directly, but it requires API
         * 31, above the minimum supported API level.
         */
        private int getCurrentWidgetHeightDp(AppWidgetManager appWidgetManager) {
            Bundle options = appWidgetManager.getAppWidgetOptions(mWidgetId);
            boolean isPortrait =
                    mContext.getResources().getConfiguration().orientation
                            == Configuration.ORIENTATION_PORTRAIT;
            return isPortrait
                    ? getPortraitWidgetHeightDp(options)
                    : getLandscapeWidgetHeightDp(options);
        }

        private int calculateEmptyItemTopPaddingDp(int heightDp) {
            int headerOffsetDp = (mParentFolder != null) ? HEADER_HEIGHT_DP : 0;

            /*
             * Sizing cases:
             * 1. Tall (>= 120dp): Center across the entire widget card.
             * 2. Constrained (72dp - 120dp): Center in remaining space below the header.
             * 3. Minimum (< 72dp): Clamp padding to 0dp to prevent overflow and scrollbars.
             */
            int wholeWidgetPadding = (heightDp - EMPTY_MESSAGE_TEXT_HEIGHT_DP) / 2 - headerOffsetDp;
            if (wholeWidgetPadding >= 0) {
                return wholeWidgetPadding;
            }
            return Math.max(0, (heightDp - headerOffsetDp - EMPTY_MESSAGE_TEXT_HEIGHT_DP) / 2);
        }

        private void setWidgetItemBackButtonVisible(boolean visible, RemoteViews views) {
            views.setViewVisibility(R.id.favicon, visible ? View.GONE : View.VISIBLE);
            views.setViewVisibility(R.id.back_button, visible ? View.VISIBLE : View.GONE);
        }

        private int getIconColor(Context context) {
            ContextThemeWrapper wrapper =
                    new ContextThemeWrapper(context, R.style.Theme_Chromium_Widget);

            return SemanticColorUtils.getDefaultIconColorSecondary(wrapper);
        }
    }
}
