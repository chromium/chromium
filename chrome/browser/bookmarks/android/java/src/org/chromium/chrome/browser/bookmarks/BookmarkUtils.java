// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.content.Context;
import android.content.res.Configuration;
import android.os.Build;
import android.os.LocaleList;
import android.text.TextUtils;
import android.view.View;
import android.view.ViewGroup;

import androidx.annotation.IdRes;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.ApkInfo;
import org.chromium.base.Callback;
import org.chromium.base.Log;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.build.annotations.Contract;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.bookmarks.BookmarkPopupCoordinator.BookmarkPopupLaunchType;
import org.chromium.chrome.browser.commerce.ShoppingServiceFactory;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.price_tracking.PriceDropNotificationManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager.SnackbarController;
import org.chromium.chrome.browser.url_constants.UrlConstantResolver;
import org.chromium.chrome.browser.url_constants.UrlConstantResolverFactory;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkItem;
import org.chromium.components.bookmarks.BookmarkType;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.commerce.core.ShoppingService;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.display.DisplayUtil;
import org.chromium.url.GURL;

import java.text.DateFormat;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Date;
import java.util.List;
import java.util.Locale;
import java.util.Objects;
import java.util.concurrent.TimeUnit;

/** A class holding static util functions for bookmark. */
// TODO(crbug.com/400793886): Audit arg ordering for functions.
@NullMarked
public class BookmarkUtils {
    private static final String TAG = "BookmarkUtils";
    private static final int READING_LIST_SESSION_LENGTH_MS = (int) TimeUnit.HOURS.toMillis(1);
    public static final int WIDE_DISPLAY_THRESHOLD_DP = 840;

    private static @Nullable Boolean sReadingListSupportedForTesting;

    /**
     * Adds or edits bookmarks for the given tabs. For a single tab, opens {@link
     * BookmarkPopupCoordinator} or {@link BookmarkManagerOpener#startEditActivity} if already
     * bookmarked, or adds the bookmark to {@link BookmarkModel} and shows the popup or {@link
     * BookmarkSaveFlowCoordinator} bottom sheet if new. For multiple tabs, adds them to the reading
     * list or a new bookmarks folder and shows a snackbar.
     *
     * @param existingBookmarkItems The {@link BookmarkItem} if the tab has already been bookmarked.
     * @param bookmarkModel The bookmark model.
     * @param tabs A list of tabs to add or edit a bookmark.
     * @param snackbarManager The {@link SnackbarManager} used to show the snack bar.
     * @param bottomSheetController The {@link BottomSheetController} used to show the bottom sheet.
     * @param activity Current activity.
     * @param bookmarkType Type of the added bookmark.
     * @param callback Invoked with the resulting bookmark ID, which could be null if unsuccessful.
     * @param fromExplicitTrackUi Whether the bookmark was added directly from a tracking ui (e.g.
     *     the shopping "track price" button).
     * @param bookmarkManagerOpener Manages opening bookmarks.
     * @param priceDropNotificationManager Manages price drop notifications.
     * @param isBookmarkBarVisible True when the user is currently showing the bookmark bar.
     * @param anchorView The view that triggered the flow, used to anchor the bookmark popup. Falls
     *     back to a default anchor if null or not shown.
     */
    public static void addOrEditBookmark(
            @Nullable List<@Nullable BookmarkItem> existingBookmarkItems,
            BookmarkModel bookmarkModel,
            List<Tab> tabs,
            @Nullable SnackbarManager snackbarManager,
            @Nullable BottomSheetController bottomSheetController,
            Activity activity,
            @BookmarkType int bookmarkType,
            Callback<List<@Nullable BookmarkId>> callback,
            boolean fromExplicitTrackUi,
            BookmarkManagerOpener bookmarkManagerOpener,
            PriceDropNotificationManager priceDropNotificationManager,
            boolean isBookmarkBarVisible,
            @Nullable View anchorView) {
        if (tabs.size() == 1) {
            assert bottomSheetController != null;
            BookmarkItem existingBookmarkItem =
                    existingBookmarkItems != null && !existingBookmarkItems.isEmpty()
                            ? existingBookmarkItems.get(0)
                            : null;
            addOrEditSingleBookmark(
                    existingBookmarkItem,
                    bookmarkModel,
                    tabs.get(0),
                    bottomSheetController,
                    activity,
                    bookmarkType,
                    callback,
                    fromExplicitTrackUi,
                    bookmarkManagerOpener,
                    priceDropNotificationManager,
                    isBookmarkBarVisible,
                    anchorView);
        } else {
            assert snackbarManager != null : "Snackbar manager should never be null";
            addOrEditMultipleBookmarks(
                    bookmarkModel,
                    tabs,
                    snackbarManager,
                    activity,
                    bookmarkType,
                    callback,
                    bookmarkManagerOpener,
                    isBookmarkBarVisible);
        }
    }

    private static void addOrEditSingleBookmark(
            @Nullable BookmarkItem existingBookmarkItem,
            BookmarkModel bookmarkModel,
            Tab tab,
            BottomSheetController bottomSheetController,
            Activity activity,
            @BookmarkType int bookmarkType,
            Callback<List<@Nullable BookmarkId>> callback,
            boolean fromExplicitTrackUi,
            BookmarkManagerOpener bookmarkManagerOpener,
            PriceDropNotificationManager priceDropNotificationManager,
            boolean isBookmarkBarVisible,
            @Nullable View anchorView) {
        assert bookmarkModel.isBookmarkModelLoaded();
        if (existingBookmarkItem != null) {
            if (shouldUseBookmarkPopup(activity)) {
                showSaveFlow(
                        activity,
                        bottomSheetController,
                        tab.getProfile(),
                        existingBookmarkItem.getId(),
                        fromExplicitTrackUi,
                        /* wasBookmarkMoved= */ false,
                        /* isNewBookmark= */ false,
                        bookmarkManagerOpener,
                        priceDropNotificationManager,
                        anchorView);
            } else {
                bookmarkManagerOpener.startEditActivity(
                        activity, tab.getProfile(), existingBookmarkItem.getId());
            }
            callback.onResult(Collections.singletonList(existingBookmarkItem.getId()));
            return;
        }

        BookmarkId parent = null;
        if (fromExplicitTrackUi) {
            // If account bookmarks are enabled and active, they take precedence, otherwise fall
            // back to the local-or-syncable mobile folder, e.g. for users that have
            // sync-the-feature enabled.

            parent = bookmarkModel.getDefaultBookmarkFolder();
        }

        BookmarkId newBookmarkId =
                addBookmarkInternal(
                        activity,
                        tab.getProfile(),
                        bookmarkModel,
                        tab.getTitle(),
                        tab.getOriginalUrl(),
                        parent,
                        bookmarkType,
                        isBookmarkBarVisible);
        showSaveFlow(
                activity,
                bottomSheetController,
                tab.getProfile(),
                newBookmarkId,
                fromExplicitTrackUi,
                /* wasBookmarkMoved= */ false,
                /* isNewBookmark= */ true,
                bookmarkManagerOpener,
                priceDropNotificationManager,
                anchorView);
        callback.onResult(Collections.singletonList(newBookmarkId));
    }

    private static void addOrEditMultipleBookmarks(
            BookmarkModel bookmarkModel,
            List<Tab> tabs,
            SnackbarManager snackbarManager,
            Activity activity,
            @BookmarkType int bookmarkType,
            Callback<List<@Nullable BookmarkId>> callback,
            BookmarkManagerOpener bookmarkManagerOpener,
            boolean isBookmarkBarVisible) {
        assert bookmarkModel.isBookmarkModelLoaded();
        // Multi-Tab Reading List Logic
        if (bookmarkType == BookmarkType.READING_LIST) {
            bookmarkModel.finishLoadingBookmarkModel(
                    () -> {
                        List<@Nullable BookmarkId> createdIds = new ArrayList<>();
                        Profile profile = null;
                        for (Tab tab : tabs) {
                            assert !tab.isClosing() && tab.isInitialized();
                            if (profile == null) {
                                profile = tab.getProfile();
                            } else {
                                assert profile == tab.getProfile();
                            }

                            BookmarkId bookmarkId =
                                    addBookmarkInternal(
                                            activity,
                                            profile,
                                            bookmarkModel,
                                            tab.getTitle(),
                                            tab.getOriginalUrl(),
                                            bookmarkModel.getDefaultReadingListFolder(),
                                            BookmarkType.READING_LIST,
                                            isBookmarkBarVisible);
                            createdIds.add(bookmarkId);
                        }
                        assert profile != null;

                        int addedCount = 0;
                        for (BookmarkId id : createdIds) {
                            if (id != null) addedCount++;
                        }

                        if (addedCount > 0) {
                            String snackbarMessage =
                                    activity.getResources()
                                            .getString(R.string.reading_list_saved_plural);
                            Snackbar snackbar =
                                    Snackbar.make(
                                            snackbarMessage,
                                            new SnackbarController() {},
                                            Snackbar.TYPE_ACTION,
                                            Snackbar.UMA_READING_LIST_BOOKMARK_ADDED);
                            snackbarManager.showSnackbar(snackbar);

                            TrackerFactory.getTrackerForProfile(profile)
                                    .notifyEvent(EventConstants.READ_LATER_ARTICLE_SAVED);
                        }
                        callback.onResult(createdIds);
                    });
        } else if (bookmarkType == BookmarkType.NORMAL) {
            // Multi-Tab Normal Bookmarks Logic (Timestamped Subfolder approach)
            bookmarkModel.finishLoadingBookmarkModel(
                    () -> {
                        List<@Nullable BookmarkId> createdIds =
                                addTabsToBookmarksFolder(
                                        activity,
                                        bookmarkModel,
                                        tabs,
                                        snackbarManager,
                                        bookmarkManagerOpener);
                        callback.onResult(createdIds);
                    });
        } else {
            assert false : "Multi-tab bookmark is only supported for READING_LIST and NORMAL types";
        }
    }

    /**
     * Shows the bookmark save flow with the given {@link BookmarkId}.
     *
     * @param activity The current Activity.
     * @param bottomSheetController The BottomSheetController, used to show the save flow.
     * @param profile The profile currently used.
     * @param bookmarkId The BookmarkId to show the save flow for. Can be null in some cases (e.g. a
     *     bookmark fails to be added) and in this case, the function writes to logcat and exits
     *     without any action.
     * @param fromExplicitTrackUi Whether the bookmark was added from the explicit UI (e.g. the
     *     price-track menu item).
     * @param wasBookmarkMoved Whether the save flow is shown as a result of a moved bookmark.
     * @param isNewBookmark Whether the bookmark is newly created.
     * @param bookmarkManagerOpener Manages opening bookmarks.
     * @param priceDropNotificationManager Manages price drop notifications.
     * @param anchorView The view that triggered the flow, used to anchor the bookmark popup. Falls
     *     back to a default anchor if null or not shown.
     */
    static void showSaveFlow(
            Activity activity,
            BottomSheetController bottomSheetController,
            Profile profile,
            @Nullable BookmarkId bookmarkId,
            boolean fromExplicitTrackUi,
            boolean wasBookmarkMoved,
            boolean isNewBookmark,
            BookmarkManagerOpener bookmarkManagerOpener,
            PriceDropNotificationManager priceDropNotificationManager,
            @Nullable View anchorView) {
        if (bookmarkId == null) {
            Log.e(TAG, "Null bookmark found when showing the save flow, aborting.");
            return;
        }

        if (shouldUseBookmarkPopup(activity)) {
            @BookmarkPopupLaunchType
            int launchType =
                    fromExplicitTrackUi
                            ? BookmarkPopupLaunchType.PRICE_TRACKING_ENABLE
                            : BookmarkPopupLaunchType.BOOKMARK;
            showBookmarkPopup(
                    activity,
                    profile,
                    bookmarkId,
                    launchType,
                    isNewBookmark,
                    bookmarkManagerOpener,
                    priceDropNotificationManager,
                    anchorView);
            return;
        }
        ShoppingService shoppingService = ShoppingServiceFactory.getForProfile(profile);
        // Redirect the original profile when getting the identity manager, it's not done
        // automatically in native.
        IdentityManager identityManager =
                IdentityServicesProvider.get().getIdentityManager(profile.getOriginalProfile());
        assumeNonNull(identityManager);

        BookmarkSaveFlowCoordinator bookmarkSaveFlowCoordinator =
                new BookmarkSaveFlowCoordinator(
                        activity,
                        bottomSheetController,
                        shoppingService,
                        profile,
                        identityManager,
                        bookmarkManagerOpener,
                        priceDropNotificationManager);

        bookmarkSaveFlowCoordinator.show(
                bookmarkId, fromExplicitTrackUi, wasBookmarkMoved, isNewBookmark);
    }

    /**
     * Shows the desktop bookmark popup.
     *
     * @param activity The current Activity.
     * @param profile The profile currently used.
     * @param bookmarkId The BookmarkId to show the popup for.
     * @param launchType The user intent that opened the popup.
     * @param isNewBookmark Whether the bookmark is newly created.
     * @param bookmarkManagerOpener Manages opening bookmarks.
     * @param priceDropNotificationManager Manages price drop notifications.
     * @param anchorView The view that triggered the popup. Falls back to a default anchor if null
     *     or not shown.
     */
    static void showBookmarkPopup(
            Activity activity,
            Profile profile,
            BookmarkId bookmarkId,
            @BookmarkPopupLaunchType int launchType,
            boolean isNewBookmark,
            BookmarkManagerOpener bookmarkManagerOpener,
            PriceDropNotificationManager priceDropNotificationManager,
            @Nullable View anchorView) {
        View anchor = resolvePopupAnchorView(activity, anchorView);
        BookmarkPopupCoordinator popupCoordinator =
                new BookmarkPopupCoordinator(
                        activity,
                        profile,
                        anchor,
                        resolveOmniboxView(activity, anchor),
                        bookmarkManagerOpener,
                        ShoppingServiceFactory.getForProfile(profile),
                        priceDropNotificationManager);
        popupCoordinator.show(bookmarkId, launchType, isNewBookmark);
    }

    // Adds a single-tab bookmark and shows a confirmation snackbar without triggering the bookmark
    // save flow.
    private static @Nullable BookmarkId addBookmarkAndShowSnackbar(
            BookmarkModel bookmarkModel,
            Tab tab,
            SnackbarManager snackbarManager,
            Activity activity,
            boolean fromCustomTab,
            @BookmarkType int bookmarkType,
            BookmarkManagerOpener bookmarkManagerOpener) {
        BookmarkId parentId = null;
        if (bookmarkType == BookmarkType.READING_LIST) {
            parentId = bookmarkModel.getDefaultReadingListFolder();
        }
        BookmarkId bookmarkId =
                addBookmarkInternal(
                        activity,
                        tab.getProfile(),
                        bookmarkModel,
                        tab.getTitle(),
                        tab.getOriginalUrl(),
                        /* parent= */ parentId,
                        BookmarkType.NORMAL);

        Snackbar snackbar;
        if (bookmarkId == null) {
            snackbar =
                    Snackbar.make(
                                    activity.getString(R.string.bookmark_page_failed),
                                    new SnackbarController() {
                                        @Override
                                        public void onDismissNoAction(
                                                @Nullable Object actionData) {}

                                        @Override
                                        public void onAction(@Nullable Object actionData) {}
                                    },
                                    Snackbar.TYPE_NOTIFICATION,
                                    Snackbar.UMA_BOOKMARK_ADDED)
                            .setDefaultLines(false);
            RecordUserAction.record("EnhancedBookmarks.AddingFailed");
        } else {
            String folderName =
                    bookmarkModel.getBookmarkTitle(
                            assumeNonNull(bookmarkModel.getBookmarkById(bookmarkId)).getParentId());
            SnackbarController snackbarController =
                    createSnackbarControllerForEditButton(
                            activity, tab.getProfile(), bookmarkId, bookmarkManagerOpener);
            if (getLastUsedParent(tab.getProfile()) == null) {
                if (fromCustomTab) {
                    String packageLabel = ApkInfo.getHostPackageLabel();
                    snackbar =
                            Snackbar.make(
                                    activity.getString(R.string.bookmark_page_saved, packageLabel),
                                    snackbarController,
                                    Snackbar.TYPE_ACTION,
                                    Snackbar.UMA_BOOKMARK_ADDED);
                } else if (folderName != null && !folderName.isEmpty()) {
                    // We may have a folderName even without a last used profile, since saving to
                    // the default location doesn't update the last used parent automatically.
                    snackbar =
                            Snackbar.make(
                                    activity.getString(
                                            R.string.bookmark_page_saved_folder, folderName),
                                    snackbarController,
                                    Snackbar.TYPE_ACTION,
                                    Snackbar.UMA_BOOKMARK_ADDED);
                } else {
                    snackbar =
                            Snackbar.make(
                                    activity.getString(R.string.bookmark_page_saved_default),
                                    snackbarController,
                                    Snackbar.TYPE_ACTION,
                                    Snackbar.UMA_BOOKMARK_ADDED);
                }
            } else {
                snackbar =
                        Snackbar.make(
                                activity.getString(R.string.bookmark_page_saved_folder, folderName),
                                snackbarController,
                                Snackbar.TYPE_ACTION,
                                Snackbar.UMA_BOOKMARK_ADDED);
            }
            snackbar.setDefaultLines(false)
                    .setAction(activity.getString(R.string.bookmark_item_edit), null);
        }
        snackbarManager.showSnackbar(snackbar);
        return bookmarkId;
    }

    /**
     * Add an article to the reading list. If the article was already loaded, the entry will be
     * overwritten. After successful addition, shows the bookmark save flow when account bookmark
     * folders are active, or a snackbar notifying the user otherwise.
     *
     * @param activity The associated activity which is adding this reading list item.
     * @param bookmarkModel The bookmark model that talks to the bookmark backend.
     * @param title The title of the reading list item being added.
     * @param url The associated URL.
     * @param snackbarManager The snackbar manager that will be used to show a snackbar.
     * @param profile The profile currently used.
     * @param bottomSheetController The {@link BottomSheetController} which is used to show the
     *     BookmarkSaveFlow.
     * @param bookmarkManagerOpener Manages opening bookmarks.
     * @param priceDropNotificationManager Manages price drop notifications.
     * @return The bookmark ID created after saving the article to the reading list.
     * @deprecated Legacy entry point; new callers should rely on {@link TabBookmarker} or {@link
     *     #addOrEditBookmark}.
     */
    @Deprecated
    public static @Nullable BookmarkId addToReadingList(
            Activity activity,
            BookmarkModel bookmarkModel,
            String title,
            GURL url,
            SnackbarManager snackbarManager,
            Profile profile,
            BottomSheetController bottomSheetController,
            BookmarkManagerOpener bookmarkManagerOpener,
            PriceDropNotificationManager priceDropNotificationManager) {
        assert bookmarkModel.isBookmarkModelLoaded();
        BookmarkId bookmarkId =
                addBookmarkInternal(
                        activity,
                        profile,
                        bookmarkModel,
                        title,
                        url,
                        bookmarkModel.getDefaultReadingListFolder(),
                        BookmarkType.READING_LIST);
        if (bookmarkId == null) {
            return null;
        }

        // Reading list is aligned with the bookmark save flow used by all other bookmark saves.
        // This is bundled with account bookmarks to modernize the infra.
        if (bookmarkModel.areAccountBookmarkFoldersActive()) {
            showSaveFlow(
                    activity,
                    bottomSheetController,
                    profile,
                    bookmarkId,
                    /* fromExplicitTrackUi= */ false,
                    /* wasBookmarkMoved= */ false,
                    /* isNewBookmark= */ true,
                    bookmarkManagerOpener,
                    priceDropNotificationManager,
                    /* anchorView= */ null);
        } else {
            Snackbar snackbar =
                    Snackbar.make(
                            activity.getString(R.string.reading_list_saved),
                            new SnackbarController() {},
                            Snackbar.TYPE_ACTION,
                            Snackbar.UMA_READING_LIST_BOOKMARK_ADDED);
            snackbarManager.showSnackbar(snackbar);
        }

        TrackerFactory.getTrackerForProfile(profile)
                .notifyEvent(EventConstants.READ_LATER_ARTICLE_SAVED);
        return bookmarkId;
    }

    /**
     * Add all selected tabs from TabListEditor as bookmarks. This logic depends on the snackbar
     * workflow above. Currently there is no support for adding the selected tabs or newly created
     * folder directly to the reading list.
     *
     * @param activity The current activity.
     * @param bookmarkModel The bookmark model.
     * @param tabList The list of all currently selected tabs from the TabListEditor menu.
     * @param snackbarManager The SnackbarManager used to show the snackbar.
     * @param bookmarkManagerOpener Manages opening bookmarks.
     * @return The number of bookmarks successfully created.
     */
    public static int addTabsToBookmarks(
            Activity activity,
            BookmarkModel bookmarkModel,
            List<Tab> tabList,
            SnackbarManager snackbarManager,
            BookmarkManagerOpener bookmarkManagerOpener) {
        // TODO(crbug.com/40879467): Refactor the bookmark folder select activity to allow for the
        // view to display in a dialog implementation approach.
        assert bookmarkModel != null && !tabList.isEmpty();
        // For a single selected bookmark, default to the single tab-to-bookmark approach.
        if (tabList.size() == 1) {
            BookmarkId id =
                    addBookmarkAndShowSnackbar(
                            bookmarkModel,
                            tabList.get(0),
                            snackbarManager,
                            activity,
                            false,
                            BookmarkType.NORMAL,
                            bookmarkManagerOpener);
            return id != null ? 1 : 0;
        }
        // Delegate to the unified bulk normal helper
        List<@Nullable BookmarkId> createdIds =
                addTabsToBookmarksFolder(
                        activity, bookmarkModel, tabList, snackbarManager, bookmarkManagerOpener);
        // Count successful additions
        int tabsBookmarkedCount = 0;
        for (@Nullable BookmarkId id : createdIds) {
            if (id != null) {
                tabsBookmarkedCount++;
            }
        }
        return tabsBookmarkedCount;
    }

    static List<@Nullable BookmarkId> addTabsToBookmarksFolder(
            Activity activity,
            BookmarkModel bookmarkModel,
            List<Tab> tabList,
            SnackbarManager snackbarManager,
            BookmarkManagerOpener bookmarkManagerOpener) {
        DateFormat dateFormat =
                DateFormat.getDateTimeInstance(
                        DateFormat.MEDIUM, DateFormat.LONG, getLocale(activity));
        String fileName =
                activity.getString(
                        R.string.tab_selection_editor_add_bookmarks_folder_name,
                        dateFormat.format(new Date(System.currentTimeMillis())));
        BookmarkId newFolder =
                bookmarkModel.addFolder(bookmarkModel.getDefaultBookmarkFolder(), 0, fileName);
        assumeNonNull(newFolder);
        List<@Nullable BookmarkId> createdIds = new ArrayList<>();
        Profile profile = null;
        for (Tab tab : tabList) {
            if (profile == null) {
                profile = tab.getProfile();
            } else {
                assert profile == tab.getProfile();
            }
            BookmarkId bookmarkId =
                    addBookmarkInternal(
                            activity,
                            profile,
                            bookmarkModel,
                            tab.getTitle(),
                            tab.getOriginalUrl(),
                            newFolder,
                            BookmarkType.NORMAL,
                            /* isBookmarkBarVisible= */ false);
            createdIds.add(bookmarkId);
        }
        assert profile != null;

        SnackbarController snackbarController =
                createSnackbarControllerForBookmarkFolderEditButton(
                        activity, profile, newFolder, bookmarkManagerOpener);
        Snackbar snackbar =
                Snackbar.make(
                        activity.getString(R.string.bookmark_page_saved_default),
                        snackbarController,
                        Snackbar.TYPE_ACTION,
                        Snackbar.UMA_BOOKMARK_ADDED);
        snackbar.setDefaultLines(false)
                .setAction(activity.getString(R.string.bookmark_item_edit), null);
        snackbarManager.showSnackbar(snackbar);
        return createdIds;
    }

    /**
     * Adds a bookmark with the given {@link Tab} without showing save flow.
     *
     * @param context The current Android {@link Context}.
     * @param tab The tab to add or edit a bookmark.
     * @param bookmarkModel The current {@link BookmarkModel} which talks to native.
     */
    public static @Nullable BookmarkId addBookmarkWithoutShowingSaveFlow(
            Context context, Tab tab, BookmarkModel bookmarkModel) {
        BookmarkId parent = bookmarkModel.getDefaultBookmarkFolder();
        return addBookmarkInternal(
                context,
                tab.getProfile(),
                bookmarkModel,
                tab.getTitle(),
                tab.getOriginalUrl(),
                parent,
                BookmarkType.NORMAL);
    }

    static @Nullable BookmarkId addBookmarkInternal(
            Context context,
            Profile profile,
            BookmarkModel bookmarkModel,
            String title,
            GURL url,
            @Nullable BookmarkId parent,
            @BookmarkType int bookmarkType) {
        return addBookmarkInternal(
                context, profile, bookmarkModel, title, url, parent, bookmarkType, false);
    }

    /**
     * Adds a bookmark with the given title and URL. This will reset the last used parent if it
     * fails to add a bookmark.
     *
     * @param context The current Android {@link Context}.
     * @param profile The profile being used when adding the bookmark.
     * @param bookmarkModel The current {@link BookmarkModel} which talks to native.
     * @param title The title of the new bookmark.
     * @param url The {@link GURL} of the new bookmark.
     * @param parent The {@link BookmarkId} which is the parent of the bookmark. If this is null for
     *     {@link BookmarkType#NORMAL}, the last used parent is used before falling back to a
     *     default folder. If this is null or not a reading list folder for {@link
     *     BookmarkType#READING_LIST}, the default reading list folder is used.
     * @param bookmarkType The {@link BookmarkType} of the bookmark.
     * @param isBookmarkBarVisible True when the user is currently showing the bookmark bar.
     */
    static @Nullable BookmarkId addBookmarkInternal(
            Context context,
            Profile profile,
            BookmarkModel bookmarkModel,
            String title,
            GURL url,
            @Nullable BookmarkId parent,
            @BookmarkType int bookmarkType,
            boolean isBookmarkBarVisible) {
        // When the user did not have a last used parent, then we will usually save into a default
        // folder, which for normal bookmarks is the default bookmark folder ("Mobile Bookmarks" on
        // mobile devices). In the special case of the Bookmark Bar being visible, we will instead
        // make this the default by setting the parent here. However, we don't want this choice to
        // update the last used, because if the user hides the bookmark bar, we do not want to
        // continue saving to it unless the user explicitly chose to from the Edit dialog.
        boolean shouldSetAsLastUsed = true;
        if (parent == null && bookmarkType == BookmarkType.NORMAL) {
            parent = getLastUsedParent(profile);
            if (parent == null && isBookmarkBarVisible) {
                parent =
                        bookmarkModel.areAccountBookmarkFoldersActive()
                                ? bookmarkModel.getAccountDesktopFolderId()
                                : bookmarkModel.getDesktopFolderId();
                shouldSetAsLastUsed = false;
            }
        }

        BookmarkItem parentItem = null;
        if (parent != null) {
            parentItem = bookmarkModel.getBookmarkById(parent);
        }

        if (parent == null
                || parentItem == null
                || parentItem.isManaged()
                || !parentItem.isFolder()
                || (bookmarkType == BookmarkType.READING_LIST
                        && parent.getType() != BookmarkType.READING_LIST)) {
            parent =
                    bookmarkType == BookmarkType.READING_LIST
                            ? bookmarkModel.getDefaultReadingListFolder()
                            : bookmarkModel.getDefaultBookmarkFolder();

            // When we had to fall back on a default item, we do not also want to set this as the
            // last used location. Without setting this as the last used location, it will still be
            // returned in future bookmark actions (same behavior as setting it). However, if we do
            // set this as last used, then if in the future the user opens the bookmark bar, we
            // would not save by default to the bookmark bar like desired. If the user explicitly
            // picks the default location from then Edit dialog, then it it saved.
            if (bookmarkType == BookmarkType.NORMAL) {
                shouldSetAsLastUsed = false;
            }
        }
        assumeNonNull(parent);

        // Reading list items will be added when either one of the 2 conditions is met:
        // 1. The bookmark type explicitly specifies READING_LIST.
        // 2. The last used parent implicitly specifies READING_LIST.
        final BookmarkId bookmarkId;
        if (bookmarkType == BookmarkType.READING_LIST
                || parent.getType() == BookmarkType.READING_LIST) {
            bookmarkId = bookmarkModel.addToReadingList(parent, title, url);
        } else {
            UrlConstantResolver urlConstantResolver =
                    UrlConstantResolverFactory.getForProfile(profile);
            // Use "New tab" as title for both incognito and regular NTP.
            if (url.getSpec().equals(urlConstantResolver.getNtpUrl())) {
                title = context.getString(R.string.new_tab_title);
            }

            bookmarkId =
                    bookmarkModel.addBookmark(
                            parent, bookmarkModel.getChildCount(parent), title, url);
        }

        if (bookmarkId == null) {
            // Adding bookmark failed, so clear cached last used parent folder and URL.
            RecordUserAction.record("BookmarkAdded.Failure");
            clearLastUsedPrefs(profile);
        } else {
            BookmarkMetrics.recordBookmarkAdded(profile, bookmarkId);
            if (shouldSetAsLastUsed) {
                setLastUsedParent(profile, parent);
            }
        }
        return bookmarkId;
    }

    /**
     * Creates a snackbar controller for a case where "Edit" button is shown to edit the newly
     * created bookmark.
     */
    private static SnackbarController createSnackbarControllerForEditButton(
            final Activity activity,
            Profile profile,
            final BookmarkId bookmarkId,
            BookmarkManagerOpener bookmarkManagerOpener) {
        return new SnackbarController() {
            @Override
            public void onDismissNoAction(@Nullable Object actionData) {
                RecordUserAction.record("EnhancedBookmarks.EditAfterCreateButtonNotClicked");
            }

            @Override
            public void onAction(@Nullable Object actionData) {
                RecordUserAction.record("EnhancedBookmarks.EditAfterCreateButtonClicked");
                bookmarkManagerOpener.startEditActivity(activity, profile, bookmarkId);
            }
        };
    }

    /**
     * Creates a snackbar controller for a case where "Edit" button is shown to edit a newly created
     * bookmarks folder with bulk added bookmarks
     */
    private static SnackbarController createSnackbarControllerForBookmarkFolderEditButton(
            Activity activity,
            Profile profile,
            BookmarkId folder,
            BookmarkManagerOpener bookmarkManagerOpener) {
        return new SnackbarController() {
            @Override
            public void onDismissNoAction(@Nullable Object actionData) {
                RecordUserAction.record("TabMultiSelectV2.BookmarkTabsSnackbarEditNotClicked");
            }

            @Override
            public void onAction(@Nullable Object actionData) {
                RecordUserAction.record("TabMultiSelectV2.BookmarkTabsSnackbarEditClicked");
                bookmarkManagerOpener.startEditActivity(activity, profile, folder);
            }
        };
    }

    /**
     * Saves the last used url to preference. The saved url will be later queried by {@link
     * BookmarkManagerOpener#getLastUsedUrl(Profile)}.
     */
    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public static void setLastUsedUrl(Profile profile, String url) {
        UserPrefs.get(profile.getOriginalProfile()).setString(Pref.BOOKMARKS_LAST_USED_URL, url);
    }

    /** Save the last used {@link BookmarkId} as a folder to put new bookmarks to. */
    public static void setLastUsedParent(Profile profile, BookmarkId bookmarkId) {
        UserPrefs.get(profile.getOriginalProfile())
                .setString(Pref.BOOKMARKS_LAST_USED_PARENT_FOLDER, bookmarkId.toString());
    }

    /**
     * Returns the parent {@link BookmarkId} that the user used the last time or null if the user
     * has never selected a parent folder to use.
     */
    public static @Nullable BookmarkId getLastUsedParent(Profile profile) {
        String parent =
                UserPrefs.get(profile.getOriginalProfile())
                        .getString(Pref.BOOKMARKS_LAST_USED_PARENT_FOLDER);
        if (TextUtils.isEmpty(parent)) return null;

        return BookmarkId.getBookmarkIdFromString(parent);
    }

    /** Clears the last used parent folder and url. */
    @VisibleForTesting
    public static void clearLastUsedPrefs(Profile profile) {
        PrefService prefs = UserPrefs.get(profile.getOriginalProfile());
        prefs.clearPref(Pref.BOOKMARKS_LAST_USED_PARENT_FOLDER);
        prefs.clearPref(Pref.BOOKMARKS_LAST_USED_URL);
    }

    /** Given the {@link BookmarkId}s, return a list of those ids serialized to string. */
    public static ArrayList<String> bookmarkIdsToStringList(BookmarkId... bookmarkIds) {
        ArrayList<String> bookmarkStrings = new ArrayList<>(bookmarkIds.length);
        for (BookmarkId id : bookmarkIds) {
            bookmarkStrings.add(id.toString());
        }

        return bookmarkStrings;
    }

    /**
     * Given the {@link BookmarkId}s serialized {@link String}s, return a list of the {@link
     * BookmarkId}s.
     */
    public static List<BookmarkId> stringListToBookmarkIds(
            BookmarkModel bookmarkModel, List<String> bookmarkIdStrings) {
        List<BookmarkId> bookmarkIds = new ArrayList<>(bookmarkIdStrings.size());
        for (String string : bookmarkIdStrings) {
            BookmarkId bookmarkId = BookmarkId.getBookmarkIdFromString(string);
            if (bookmarkModel.doesBookmarkExist(bookmarkId)) {
                bookmarkIds.add(bookmarkId);
            }
        }
        return bookmarkIds;
    }

    /**
     * Expires the stored last used url if Chrome has been in the background long enough to mark it
     * as a new session. We're using the "Start Surface" concept of session here which is if the app
     * has been in the background for X amount of time. Called from #onStartWithNative, after which
     * the time stored in {@link ChromeInactivityTracker} is expired.
     *
     * @param profile The profile whose last used url should be expired.
     * @param timeSinceLastBackgroundedMs The time since Chrome has sent into the background.
     */
    public static void maybeExpireLastBookmarkLocationForReadLater(
            Profile profile, long timeSinceLastBackgroundedMs) {
        if (timeSinceLastBackgroundedMs > READING_LIST_SESSION_LENGTH_MS) {
            UserPrefs.get(profile.getOriginalProfile()).clearPref(Pref.BOOKMARKS_LAST_USED_URL);
        }
    }

    /** Returns whether this bookmark can be moved */
    public static boolean isMovable(BookmarkModel bookmarkModel, BookmarkItem item) {
        if (Objects.equals(item.getParentId(), bookmarkModel.getPartnerFolderId())) return false;
        return item.isEditable();
    }

    /**
     * Returns whether the given folder can have a folder added to it. Uses the base implementation
     * of {@link #canAddBookmarkToParent} with the additional constraint that a folder can't be
     * added to the reading list.
     */
    public static boolean canAddFolderToParent(
            BookmarkModel bookmarkModel, @Nullable BookmarkId parentId) {
        if (!canAddBookmarkToParent(bookmarkModel, parentId)) {
            return false;
        }

        if (bookmarkModel.isReadingListFolder(parentId)) {
            return false;
        }

        return true;
    }

    /** Returns whether the given folder can have a bookmark added to it. */
    public static boolean canAddBookmarkToParent(
            BookmarkModel bookmarkModel, @Nullable BookmarkId parentId) {
        BookmarkItem parentItem = bookmarkModel.getBookmarkById(parentId);
        if (parentItem == null) return false;
        if (parentItem.isManaged()) return false;
        if (Objects.equals(parentId, bookmarkModel.getPartnerFolderId())) return false;
        if (Objects.equals(parentId, bookmarkModel.getRootFolderId())) return false;

        return true;
    }

    /** Returns whether the URL can be added as reading list article. */
    public static boolean isReadingListSupported(GURL url) {
        if (sReadingListSupportedForTesting != null) return sReadingListSupportedForTesting;
        if (url == null || url.isEmpty() || !url.isValid()) return false;

        // This should match ReadingListModel::IsUrlSupported(), having a separate function since
        // the UI may not load native library.
        return UrlUtilities.isHttpOrHttps(url);
    }

    /**
     * Returns {@link BookmarkModel#getDefaultReadingListFolder()} when {@code bookmarkModel} is
     * available and loaded, falling back to the local Reading List folder ID ({@code id = 0})
     * otherwise.
     */
    public static BookmarkId getDefaultReadingListFolder(@Nullable BookmarkModel bookmarkModel) {
        BookmarkId folderId =
                bookmarkModel != null && bookmarkModel.isBookmarkModelLoaded()
                        ? bookmarkModel.getDefaultReadingListFolder()
                        : null;
        return folderId != null ? folderId : new BookmarkId(/* id= */ 0, BookmarkType.READING_LIST);
    }

    /**
     * Gets the full list of top-level desktop BookmarkIds. This combines all account desktop
     * bookmarks followed by the local desktop bookmarks, as both should be surfaced together in
     * desktop-aligned UI surfaces.
     *
     * @param bookmarkModel The bookmark model to query.
     * @return A list of BookmarkIds combining account and local desktop folders.
     */
    public static List<BookmarkId> getDesktopBookmarkIds(BookmarkModel bookmarkModel) {
        List<BookmarkId> bookmarkIds = new ArrayList<>();

        BookmarkId accountDesktopFolderId = bookmarkModel.getAccountDesktopFolderId();
        if (accountDesktopFolderId != null) {
            bookmarkIds.addAll(bookmarkModel.getChildIds(accountDesktopFolderId));
        }

        BookmarkId localFolderId = bookmarkModel.getDesktopFolderId();
        if (localFolderId != null) {
            bookmarkIds.addAll(bookmarkModel.getChildIds(localFolderId));
        }

        return bookmarkIds;
    }

    /** Returns whether the desktop bookmarks dialog is enabled. */
    public static boolean isDesktopBookmarksDialogEnabled() {
        return ChromeFeatureList.isEnabled(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_DIALOG);
    }

    /**
     * Returns whether a bookmark activity uses the desktop dialog presentation: the desktop dialog
     * flag is on and the activity's window floats (see {@link #isBookmarkDialog}). Otherwise it
     * uses the full-screen presentation, e.g. on a folded foldable.
     */
    public static boolean shouldShowDesktopBookmarkDialog(Context context) {
        return isDesktopBookmarksDialogEnabled() && isBookmarkDialog(context);
    }

    /**
     * Returns whether the live display is tablet-width. Unlike {@link #isBookmarkDialog}, this is
     * not affected by a smallestScreenWidthDp pinned for the activity's lifetime, so it detects a
     * fold/unfold that should switch between the dialog and full-screen presentation. Mirrors
     * {@code ChromeActivity#getTabletMode}.
     */
    public static boolean isCurrentDisplayTabletWidth(Context context) {
        return DisplayUtil.getCurrentSmallestScreenWidth(context)
                >= DeviceFormFactor.MINIMUM_TABLET_WIDTH_DP;
    }

    /** Returns whether the desktop bookmarks layout is enabled. */
    public static boolean isDesktopBookmarksLayoutEnabled() {
        return ChromeFeatureList.isEnabled(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_LAYOUT);
    }

    /**
     * Returns whether a bookmark activity's {@code Theme.Chromium.DialogWhenLarge} window floats as
     * a dialog ({@code values-large}, {@link Configuration#SCREENLAYOUT_SIZE_LARGE}) rather than
     * filling the window.
     */
    public static boolean isBookmarkDialog(Context context) {
        return context.getResources()
                .getConfiguration()
                .isLayoutSizeAtLeast(Configuration.SCREENLAYOUT_SIZE_LARGE);
    }

    /**
     * Makes a bookmark activity translucent when its {@code Theme.Chromium.DialogWhenLarge} window
     * floats ({@code values-large}), so the activity behind it stays visible under the scrim. In
     * split-screen multi-window, {@code smallestScreenWidthDp} can remain pinned to {@code >= 600}
     * while {@code screenLayout} is normal and the window does not float.
     *
     * <p>The theme already declares {@code windowIsTranslucent} under {@code values-large}, but on
     * foldables the system can cache the theme as resolved for the posture at the first launch
     * after an install. If that launch was folded, the floating dialog is later treated as opaque,
     * the activity behind it is stopped and the scrim is drawn over black. Setting translucency at
     * runtime corrects that for every instance, including ones recreated after a fold/unfold.
     *
     * <p>{@link Activity#setTranslucent} requires Android R. That excludes no foldable Chrome
     * supports: Chrome only treats a device as foldable on Android R+ as well, since that is when
     * the hinge angle sensor was added (see {@code DeviceInfo#isFoldable}).
     *
     * @param activity The bookmark activity to update.
     */
    public static void makeTranslucentIfFloating(Activity activity) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) return;
        if (!isBookmarkDialog(activity)) return;
        activity.setTranslucent(/* translucent= */ true);
    }

    /**
     * Returns whether the anchored bookmark popup should be used instead of the bottom sheet save
     * flow and the bookmark edit activity. Tablet-sized displays are the ones that host the tab
     * strip (desktop, tablets, unfolded foldables); phone-sized displays keep the mobile
     * experience.
     */
    static boolean shouldUseBookmarkPopup(Context context) {
        return ChromeFeatureList.isEnabled(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_POPUP)
                && DeviceFormFactor.isNonMultiDisplayContextOnTablet(context);
    }

    /**
     * Returns the 0-based display order index for top-level bookmark folders. Lower indices appear
     * earlier in UI surfaces.
     *
     * @param bookmarkModel The bookmark model.
     * @param id The ID of the folder.
     * @return The 0-based display order index.
     */
    public static int getTopLevelFolderDisplayOrderIndex(
            BookmarkModel bookmarkModel, BookmarkId id) {
        // Check both local and account folder IDs. We can use the same index logic if we match
        // either the local or account version of the folder.
        if (Objects.equals(id, bookmarkModel.getDesktopFolderId())
                || Objects.equals(id, bookmarkModel.getAccountDesktopFolderId())) {
            return 0;
        } else if (Objects.equals(id, bookmarkModel.getOtherFolderId())
                || Objects.equals(id, bookmarkModel.getAccountOtherFolderId())) {
            return 1;
        } else if (Objects.equals(id, bookmarkModel.getLocalOrSyncableReadingListFolder())
                || Objects.equals(id, bookmarkModel.getAccountReadingListFolder())) {
            return 2;
        } else if (Objects.equals(id, bookmarkModel.getMobileFolderId())
                || Objects.equals(id, bookmarkModel.getAccountMobileFolderId())) {
            return 3;
        }
        return 4;
    }

    private static Locale getLocale(Activity activity) {
        LocaleList locales = activity.getResources().getConfiguration().getLocales();
        if (locales.size() > 0) {
            return locales.get(0);
        }
        @SuppressWarnings("deprecation")
        Locale locale = activity.getResources().getConfiguration().locale;
        return locale;
    }

    public static void setReadingListSupportedForTesting(Boolean supported) {
        sReadingListSupportedForTesting = supported;
        ResettersForTesting.register(() -> sReadingListSupportedForTesting = null);
    }

    /** Returns whether the given bookmark item is a javascript: bookmarklet. */
    @Contract("null -> false")
    public static boolean isJavascriptBookmark(@Nullable BookmarkItem item) {
        return item != null
                && !item.isFolder()
                && !GURL.isEmptyOrInvalid(item.getUrl())
                && UrlConstants.JAVASCRIPT_SCHEME.equals(item.getUrl().getScheme());
    }

    /** Returns whether the given bookmark item can be opened in a new tab, window, or group. */
    @Contract("null -> false")
    public static boolean canOpenBookmarkInNewTab(@Nullable BookmarkItem item) {
        return item != null
                && !item.isFolder()
                && !GURL.isEmptyOrInvalid(item.getUrl())
                && !isJavascriptBookmark(item);
    }

    /** Returns the number of bookmarks that can be opened in a new tab in the given list of IDs. */
    public static int getOpenableInNewTabBookmarkCount(
            BookmarkModel bookmarkModel, List<BookmarkId> ids) {
        int count = 0;
        for (BookmarkId id : ids) {
            BookmarkItem item = bookmarkModel.getBookmarkById(id);
            if (canOpenBookmarkInNewTab(item)) {
                count++;
            }
        }
        return count;
    }

    /**
     * Returns the number of bookmarks that can be opened in a new tab that are direct children of
     * the given folder.
     */
    public static int getChildOpenableInNewTabBookmarkCountForFolder(
            BookmarkModel bookmarkModel, BookmarkId folderId) {
        return getOpenableInNewTabBookmarkCount(bookmarkModel, bookmarkModel.getChildIds(folderId));
    }

    /**
     * Returns {@code anchorView} if it is attached and shown, otherwise falls back to the bookmark
     * button, then the 3-dot menu, then the content view.
     */
    private static View resolvePopupAnchorView(Activity activity, @Nullable View anchorView) {
        if (anchorView != null && anchorView.isAttachedToWindow() && anchorView.isShown()) {
            return anchorView;
        }

        View decorView = getDecorView(activity);
        View anchor = findFirstShownView(decorView, R.id.bookmark_button);

        // When the bookmark button isn't visible, fallback to the 3-dot menu.
        if (anchor == null) {
            anchor = findFirstShownView(decorView, R.id.menu_button_wrapper);
        }

        // As a last resort, anchor to the content view. This should be rare/never happen.
        if (anchor == null) {
            anchor = activity.findViewById(android.R.id.content);
        }
        assert anchor != null && anchor.isShown() : "Unable to find anchor for bookmark popup.";
        return anchor;
    }

    /**
     * Returns the omnibox to align the popup with, or null when {@code anchor} is the content view
     * fallback or belongs to a different window, which keeps default positioning.
     */
    private static @Nullable View resolveOmniboxView(Activity activity, View anchor) {
        if (anchor.getId() == android.R.id.content) {
            return null;
        }
        View omnibox = findFirstShownView(getDecorView(activity), R.id.location_bar);
        if (omnibox == null || anchor.getRootView() != omnibox.getRootView()) {
            return null;
        }
        return omnibox;
    }

    private static @Nullable View getDecorView(Activity activity) {
        return activity.getWindow() != null
                ? activity.getWindow().getDecorView()
                : activity.findViewById(android.R.id.content);
    }

    /**
     * Finds the first view with the given resource ID that is currently shown in the view
     * hierarchy. Prunes non-visible subtrees for efficiency.
     */
    private static @Nullable View findFirstShownView(@Nullable View root, @IdRes int id) {
        if (root == null || root.getVisibility() != View.VISIBLE) {
            return null;
        }
        if (root.getId() == id && root.isShown()) {
            return root;
        }
        if (root instanceof ViewGroup viewGroup) {
            for (int i = 0; i < viewGroup.getChildCount(); i++) {
                View found = findFirstShownView(viewGroup.getChildAt(i), id);
                if (found != null) {
                    return found;
                }
            }
        }
        return null;
    }
}
