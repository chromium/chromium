// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks.bar;

import static org.chromium.build.NullUtil.assertNonNull;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.content.res.Resources;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Point;
import android.graphics.drawable.Drawable;
import android.text.TextUtils;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewParent;
import android.widget.ListView;

import androidx.annotation.ColorRes;
import androidx.annotation.DrawableRes;
import androidx.annotation.IntDef;
import androidx.annotation.StyleRes;
import androidx.appcompat.content.res.AppCompatResources;
import androidx.recyclerview.widget.RecyclerView;

import org.chromium.base.Callback;
import org.chromium.base.CallbackController;
import org.chromium.base.supplier.LazyOneshotSupplier;
import org.chromium.base.supplier.LazyOneshotSupplierImpl;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.bookmark_bar_api.mojom.BookmarkBarUiControllerBridge;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.bookmarks.BookmarkAddNewFolderCoordinator;
import org.chromium.chrome.browser.bookmarks.BookmarkImageFetcher;
import org.chromium.chrome.browser.bookmarks.BookmarkManagerOpener;
import org.chromium.chrome.browser.bookmarks.BookmarkModel;
import org.chromium.chrome.browser.bookmarks.BookmarkOpener;
import org.chromium.chrome.browser.bookmarks.BookmarkUiPrefs.BookmarkRowDisplayPref;
import org.chromium.chrome.browser.bookmarks.BookmarkUndoController;
import org.chromium.chrome.browser.bookmarks.BookmarkUtils;
import org.chromium.chrome.browser.bookmarks.BookmarkViewUtils;
import org.chromium.chrome.browser.bookmarks.R;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarContextMenuMetrics.BookmarkBarContextMenuEntrypoint;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarContextMenuMetrics.BookmarkBarContextMenuGesture;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarUtils.BookmarkBarClickType;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarUtils.BookmarkBarSettingChangeOrigin;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.theme.ThemeUtils;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTask;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTaskFeatureKey;
import org.chromium.chrome.browser.ui.favicon.FaviconUtils;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.components.bookmarks.BookmarkBarVisibilityState;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkItem;
import org.chromium.components.browser_ui.util.GlobalDiscardableReferencePool;
import org.chromium.components.image_fetcher.ImageFetcherConfig;
import org.chromium.components.image_fetcher.ImageFetcherFactory;
import org.chromium.components.url_formatter.UrlFormatter;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.base.KeyNavigationUtil;
import org.chromium.ui.listmenu.ListItemType;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.listmenu.ListMenuSubmenuItemProperties;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.url.GURL;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.List;
import java.util.Objects;
import java.util.function.BiConsumer;
import java.util.function.Supplier;

/** Mediator for the bookmark bar which provides users with bookmark access from top chrome. */
@NullMarked
class BookmarkBarMediator
        implements BookmarkBarItemsProvider.Observer, BookmarkBarContextMenuDelegate {

    @FunctionalInterface
    private interface BookmarkItemClickCallback {
        void onClick(BookmarkItem item, int metaState, int buttonState);
    }

    @IntDef({
        BookmarkOpenAction.CURRENT_TAB,
        BookmarkOpenAction.NEW_BACKGROUND_TAB,
        BookmarkOpenAction.NEW_FOREGROUND_TAB,
        BookmarkOpenAction.NEW_WINDOW,
        BookmarkOpenAction.EXPAND_FOLDER
    })
    @Retention(RetentionPolicy.SOURCE)
    private @interface BookmarkOpenAction {
        int CURRENT_TAB = 0;
        int NEW_BACKGROUND_TAB = 1;
        int NEW_FOREGROUND_TAB = 2;
        int NEW_WINDOW = 3;
        int EXPAND_FOLDER = 4;
    }

    private static final int INVALID_INDEX = -1;
    private static final int APPEND_INDEX = -1;
    private @Nullable Bitmap mFolderIconBitmap;
    private final Activity mActivity;
    private final ActivityWindowAndroid mWindowAndroid;
    private final OneshotSupplier<ChromeAndroidTask> mChromeAndroidTaskSupplier;
    private final PropertyModel mAllBookmarksButtonModel;

    private final ModelList mItemsModel;
    private final NonNullObservableSupplier<Boolean> mItemsOverflowSupplier;
    private final BookmarkBarItemsLayoutManager mBookmarkBarItemsLayoutManager;
    private final Callback<Boolean> mItemsOverflowSupplierObserver;
    private final PropertyModel mModel;
    private final MonotonicObservableSupplier<Profile> mProfileSupplier;
    private final Callback<Profile> mProfileSupplierObserver;
    private final Supplier<@Nullable Tab> mCurrentTabSupplier;
    private final BookmarkOpener mBookmarkOpener;
    private final MonotonicObservableSupplier<BookmarkManagerOpener> mBookmarkManagerOpenerSupplier;
    private final Supplier<@Nullable SnackbarManager> mSnackbarManagerSupplier;
    private final Supplier<ModalDialogManager> mModalDialogManagerSupplier;
    private final RecyclerView mItemsRecyclerView;
    private final BookmarkBar mBookmarkBarView;
    private @Nullable BookmarkUndoController mBookmarkUndoController;
    private @StyleRes int mCurrentTextStyleRes = R.style.TextAppearance_TextMedium_Primary_Baseline;
    private @ColorRes int mCurrentIconTintRes = R.color.default_icon_color_tint_list;
    @DrawableRes private int mCurrentBackgroundId;

    private final Point mLastTouchPoint = new Point();
    private int mLastTouchButtonState;
    private int mLastTouchMetaState;
    private boolean mIsActiveGestureSecondary;

    private BookmarkBarPopupCoordinator mPopupCoordinator;
    private final BookmarkBarContextMenuMediator mContextMenuMediator;
    private @Nullable CallbackController mCallbackController = new CallbackController();

    /**
     * Used to cancel the pending instantiation of dependencies scoped to the active profile when
     * the active profile changes or the mediator is destroyed.
     */
    private @Nullable CallbackController mProfileChangeCallbackController;

    private @Nullable BookmarkImageFetcher mImageFetcher;
    private @Nullable BookmarkBarItemsProvider mItemsProvider;
    private int mContextMenuRequestId;

    /**
     * Constructs the bookmark bar mediator.
     *
     * @param activity The activity which is hosting the bookmark bar.
     * @param windowAndroid The window of the activity which is hosting the bookmark bar.
     * @param chromeAndroidTaskSupplier Supplies the activity's task, which owns the controllers.
     * @param allBookmarksButtonModel The model for the 'All Bookmarks' button.
     * @param itemsModel The model for the items which are rendered within the bookmark bar.
     * @param bookmarkBarItemsLayoutManager The layout manager used to render the horizontal list of
     *     items within the bookmark bar.
     * @param model The model used to read/write bookmark bar properties.
     * @param profileSupplier Used to access the active user profile.
     * @param currentTabSupplier Used to observe or retrieve the active tab.
     * @param bookmarkOpener Used to open bookmarks.
     * @param bookmarkManagerOpenerSupplier Used to open the bookmark manager.
     * @param snackbarManagerSupplier Used to display snackbar notifications.
     * @param modalDialogManagerSupplier Used to display modal dialogs.
     * @param itemsRecyclerView The bookmark_bar_items_container recycler view that is inside the
     *     bookmark_bar view.
     * @param bookmarkBarView The bookmark_bar view that contains the entire bookmarks bar.
     * @param popupCoordinator The coordinator for displaying popups.
     * @param xrSpaceModeObservableSupplier Used to check if currently in XR full space mode.
     */
    BookmarkBarMediator(
            Activity activity,
            ActivityWindowAndroid windowAndroid,
            OneshotSupplier<ChromeAndroidTask> chromeAndroidTaskSupplier,
            PropertyModel allBookmarksButtonModel,
            ModelList itemsModel,
            BookmarkBarItemsLayoutManager bookmarkBarItemsLayoutManager,
            PropertyModel model,
            MonotonicObservableSupplier<Profile> profileSupplier,
            Supplier<@Nullable Tab> currentTabSupplier,
            BookmarkOpener bookmarkOpener,
            MonotonicObservableSupplier<BookmarkManagerOpener> bookmarkManagerOpenerSupplier,
            Supplier<@Nullable SnackbarManager> snackbarManagerSupplier,
            Supplier<ModalDialogManager> modalDialogManagerSupplier,
            RecyclerView itemsRecyclerView,
            BookmarkBar bookmarkBarView,
            BookmarkBarPopupCoordinator popupCoordinator,
            NonNullObservableSupplier<Boolean> xrSpaceModeObservableSupplier) {
        mActivity = activity;
        mWindowAndroid = windowAndroid;
        mChromeAndroidTaskSupplier = chromeAndroidTaskSupplier;
        mSnackbarManagerSupplier = snackbarManagerSupplier;
        mModalDialogManagerSupplier = modalDialogManagerSupplier;

        mAllBookmarksButtonModel = allBookmarksButtonModel;
        mAllBookmarksButtonModel.set(
                BookmarkBarButtonProperties.CLICK_CALLBACK, this::onAllBookmarksButtonClick);
        mAllBookmarksButtonModel.set(
                BookmarkBarButtonProperties.ICON_SUPPLIER,
                LazyOneshotSupplier.fromValue(
                        AppCompatResources.getDrawable(
                                mActivity, R.drawable.ic_all_bookmarks_icon_16dp)));
        mAllBookmarksButtonModel.set(
                BookmarkBarButtonProperties.TEXT_APPEARANCE_ID,
                R.style.TextAppearance_TextMedium_Primary_Baseline);
        mAllBookmarksButtonModel.set(
                BookmarkBarButtonProperties.TITLE,
                mActivity.getString(R.string.bookmark_bar_all_bookmarks_button_title));
        mAllBookmarksButtonModel.set(
                BookmarkBarButtonProperties.TOOLTIP,
                mActivity.getString(R.string.bookmark_bar_all_bookmarks_button_title));

        mItemsModel = itemsModel;

        mBookmarkBarItemsLayoutManager = bookmarkBarItemsLayoutManager;
        mItemsOverflowSupplier = mBookmarkBarItemsLayoutManager.getItemsOverflowSupplier();
        mItemsOverflowSupplierObserver = this::onItemsOverflowChange;
        mItemsOverflowSupplier.addSyncObserverAndPostIfNonNull(mItemsOverflowSupplierObserver);

        mModel = model;
        mModel.set(
                BookmarkBarProperties.OVERFLOW_BUTTON_CLICK_CALLBACK, this::onOverflowButtonClick);
        mModel.set(BookmarkBarProperties.OVERFLOW_BUTTON_VISIBILITY, View.INVISIBLE);

        mProfileSupplier = profileSupplier;
        mProfileSupplierObserver = this::onProfileChange;
        mProfileSupplier.addSyncObserverAndPostIfNonNull(mProfileSupplierObserver);

        mCurrentTabSupplier = currentTabSupplier;
        mBookmarkOpener = bookmarkOpener;
        mBookmarkManagerOpenerSupplier = bookmarkManagerOpenerSupplier;
        mItemsRecyclerView = itemsRecyclerView;
        mBookmarkBarView = bookmarkBarView;
        mBookmarkBarView.setContentDescription(
                mActivity.getString(R.string.bookmark_bar_content_description));
        mBookmarkBarView.setEmptySpaceContextMenuCallback(
                this::onBookmarksBarEmptySpaceContextMenuTriggered);

        mPopupCoordinator = popupCoordinator;
        mContextMenuMediator =
                new BookmarkBarContextMenuMediator(
                        activity,
                        profileSupplier,
                        currentTabSupplier,
                        this,
                        this::dismissPopupMenu,
                        xrSpaceModeObservableSupplier);
    }

    /** Destroys the bookmark bar mediator. */
    public void destroy() {
        if (mCallbackController != null) {
            mCallbackController.destroy();
            mCallbackController = null;
        }
        mBookmarkBarView.setEmptySpaceContextMenuCallback(null);
        dismissPopupMenu();
        mAllBookmarksButtonModel.set(BookmarkBarButtonProperties.CLICK_CALLBACK, null);
        mItemsOverflowSupplier.removeObserver(mItemsOverflowSupplierObserver);

        mFolderIconBitmap = null;

        destroyProfileDependencies();

        mProfileSupplier.removeObserver(mProfileSupplierObserver);
    }

    protected void setTopMargin(int newTopMargin) {
        mModel.set(BookmarkBarProperties.TOP_MARGIN, newTopMargin);
    }

    // BookmarkBarItemsProvider.Observer implementation.

    @Override
    public void onBookmarkItemAdded(
            @BookmarkBarItemsProvider.ObservationId int observationId,
            BookmarkItem item,
            int index) {
        mItemsModel.add(
                index,
                createListItemFor(
                        this::onBookmarkItemClick,
                        mImageFetcher,
                        item,
                        mCurrentIconTintRes,
                        mCurrentTextStyleRes,
                        mCurrentBackgroundId));
    }

    @Override
    public void onBookmarkItemMoved(
            @BookmarkBarItemsProvider.ObservationId int observationId, int index, int oldIndex) {
        mItemsModel.move(oldIndex, index);
    }

    @Override
    public void onBookmarkItemRemoved(
            @BookmarkBarItemsProvider.ObservationId int observationId, int index) {
        mItemsModel.removeAt(index);
    }

    @Override
    public void onBookmarkItemUpdated(
            @BookmarkBarItemsProvider.ObservationId int observationId,
            BookmarkItem item,
            int index) {
        mItemsModel.update(
                index,
                createListItemFor(
                        this::onBookmarkItemClick,
                        mImageFetcher,
                        item,
                        mCurrentIconTintRes,
                        mCurrentTextStyleRes,
                        mCurrentBackgroundId));
    }

    @Override
    public void onBookmarkItemsAdded(
            @BookmarkBarItemsProvider.ObservationId int observationId,
            List<BookmarkItem> items,
            int index) {
        final List<ListItem> batch = new ArrayList<>();
        for (int i = 0; i < items.size(); i++) {
            batch.add(
                    createListItemFor(
                            this::onBookmarkItemClick,
                            mImageFetcher,
                            items.get(i),
                            mCurrentIconTintRes,
                            mCurrentTextStyleRes,
                            mCurrentBackgroundId));
        }
        mItemsModel.addAll(batch, index);
    }

    @Override
    public void onBookmarkItemsRemoved(
            @BookmarkBarItemsProvider.ObservationId int observationId, int index, int count) {
        mItemsModel.removeRange(index, count);
    }

    // Private methods.

    private boolean isAnchorStillValid(View anchorView) {
        return !mActivity.isFinishing()
                && !mActivity.isDestroyed()
                && anchorView.isAttachedToWindow();
    }

    private static @Nullable BookmarkId resolveContextMenuParentId(
            BookmarkModel model, @Nullable BookmarkId itemId) {
        if (itemId == null) {
            return BookmarkBarContextMenuMediator.getBookmarksBarParentId(model);
        }
        BookmarkItem item = model.getBookmarkById(itemId);
        if (item == null) return null;
        return item.isFolder() ? item.getId() : item.getParentId();
    }

    private @Nullable ModelList buildContextMenuModel(
            BookmarkModel model,
            @Nullable BookmarkId itemId,
            @BookmarkBarContextMenuEntrypoint int entrypoint,
            boolean canPaste) {
        if (itemId == null) {
            return mContextMenuMediator.buildBookmarksBarEmptySpaceContextMenuModelList(
                    model, canPaste);
        }
        BookmarkItem currentItem = model.getBookmarkById(itemId);
        if (currentItem == null) return null;
        return mContextMenuMediator.buildContextMenuModelList(
                currentItem, model, entrypoint, canPaste);
    }

    private void showContextMenuAsync(
            @Nullable BookmarkId itemId,
            @BookmarkBarContextMenuEntrypoint int entrypoint,
            @BookmarkBarContextMenuGesture int gesture,
            @Nullable View anchorView,
            Point offset) {
        if (!ChromeFeatureList.sBookmarksBarContextMenu.isEnabled()
                || anchorView == null
                || !isAnchorStillValid(anchorView)) {
            return;
        }
        final int requestId = ++mContextMenuRequestId;
        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                (profile, model) -> {
                    if (requestId != mContextMenuRequestId || !isAnchorStillValid(anchorView)) {
                        return;
                    }
                    BookmarkId parentId = resolveContextMenuParentId(model, itemId);
                    if (parentId == null) return;
                    Callback<Boolean> onCanPaste =
                            (canPaste) -> {
                                if (requestId != mContextMenuRequestId
                                        || !model.isBookmarkModelLoaded()
                                        || !isAnchorStillValid(anchorView)) {
                                    return;
                                }
                                ModelList menuModel =
                                        buildContextMenuModel(model, itemId, entrypoint, canPaste);
                                if (menuModel == null || menuModel.isEmpty()) return;
                                BookmarkBarContextMenuMetrics.recordOpened(entrypoint, gesture);
                                mPopupCoordinator.showContextMenuPopup(
                                        menuModel, anchorView, offset, profile.isOffTheRecord());
                            };
                    if (!ChromeFeatureList.sBookmarksBarCutCopyPaste.isEnabled()) {
                        onCanPaste.onResult(/* result= */ false);
                        return;
                    }
                    if (mCallbackController == null) return;
                    model.canPasteFromClipboard(
                            parentId, mCallbackController.makeCancelable(onCanPaste));
                });
    }

    private void showFolderItemsPopup(
            View anchorView, ModelList menuModel, boolean isOffTheRecord) {
        mContextMenuRequestId++;
        mPopupCoordinator.showFolderItemsPopup(anchorView, menuModel, isOffTheRecord);
    }

    // TODO(crbug.com/394614779): Open in popup window instead of bookmark manager.
    private void onAllBookmarksButtonClick(int metaState, int buttonState) {
        if ((buttonState & MotionEvent.BUTTON_SECONDARY) != 0) {
            return;
        }

        // Open the manager iff the active profile and model are unchanged to prevent accidentally
        // opening the manager for the wrong profile/model. We will only record the click event if
        // this guard passes, so the data shows only actions that resulted in a change.
        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                (profile, model) -> {
                    BookmarkBarUtils.recordClick(BookmarkBarClickType.ALL_BOOKMARKS);
                    assertNonNull(mBookmarkManagerOpenerSupplier.get())
                            .showBookmarkManager(
                                    mActivity,
                                    mCurrentTabSupplier.get(),
                                    profile,
                                    model.getDefaultFolderViewLocation());
                });
    }

    private void onBookmarksBarEmptySpaceContextMenuTriggered(
            float x, float y, @BookmarkBarContextMenuGesture int gesture) {
        showContextMenuAsync(
                /* itemId= */ null,
                BookmarkBarContextMenuEntrypoint.EMPTY_SPACE,
                gesture,
                mBookmarkBarView,
                new Point((int) x, (int) y));
    }

    private void onBookmarkItemClick(BookmarkItem item, int metaState, int buttonState) {
        final boolean isRightClick = (buttonState & MotionEvent.BUTTON_SECONDARY) != 0;
        if (isRightClick) {
            showContextMenuForBookmarkItem(item, BookmarkBarContextMenuGesture.RIGHT_CLICK);
            return;
        }

        final boolean isCtrlPressed = (metaState & KeyEvent.META_CTRL_ON) != 0;
        final boolean isShiftPressed = (metaState & KeyEvent.META_SHIFT_ON) != 0;
        final boolean isMiddleClick = (buttonState & MotionEvent.BUTTON_TERTIARY) != 0;

        if (item.isFolder()) {
            if (openBookmarkItem(item, isCtrlPressed, isShiftPressed, isMiddleClick)) {
                BookmarkBarUtils.recordClick(BookmarkBarClickType.BOOKMARK_BAR_FOLDER);
                BookmarkBarUtils.recordClickModifier(isCtrlPressed, isShiftPressed, isMiddleClick);
                return;
            }
            // Get the view of the folder that was clicked.
            View anchorView = getAnchorViewForBookmark(item);
            if (anchorView == null) return;
            runIfStillRelevantAfterFinishLoadingBookmarkModel(
                    (profileAfterLoading, model) -> {
                        // Build the direct children of this folder. Each child folder builds its
                        // own children when its submenu opens (see SUBMENU_PROVIDER).
                        ModelList menuModel = buildMenuModelListForFolder(model, item.getId());
                        BookmarkBarUtils.recordClick(BookmarkBarClickType.BOOKMARK_BAR_FOLDER);
                        BookmarkBarUtils.recordClickModifier(
                                isCtrlPressed, isShiftPressed, isMiddleClick);
                        showFolderItemsPopup(
                                anchorView, menuModel, profileAfterLoading.isOffTheRecord());
                    });
            return;
        }

        BookmarkBarUtils.recordClick(BookmarkBarClickType.BOOKMARK_BAR_URL);
        BookmarkBarUtils.recordClickModifier(isCtrlPressed, isShiftPressed, isMiddleClick);
        if (ChromeFeatureList.sAndroidBookmarkBarUiController.isEnabled()) {
            getController()
                    .onBookmarkPressed(
                            item.getId().getId(),
                            BookmarkBarControllerFeature.toEventFlags(metaState, buttonState));
            return;
        }
        openBookmarkItem(item, isCtrlPressed, isShiftPressed, isMiddleClick);
    }

    /** Returns the controller of the active profile's window. */
    private BookmarkBarUiControllerBridge getController() {
        final ChromeAndroidTask task = assertNonNull(mChromeAndroidTaskSupplier.get());
        final Profile profile = assertNonNull(mProfileSupplier.get());
        final var feature =
                (BookmarkBarControllerFeature)
                        task.addFeature(
                                new ChromeAndroidTaskFeatureKey(
                                        BookmarkBarControllerFeature.class,
                                        profile,
                                        mWindowAndroid),
                                BookmarkBarControllerFeature::new);
        return assertNonNull(feature).getControllerBridge();
    }

    /**
     * Resolves how a bookmark item should open for the given modifier state, matching desktop's
     * {@code ui::DispositionFromClick} except Alt (save-to-disk / split view) is ignored until
     * Android supports those dispositions.
     */
    private static @BookmarkOpenAction int resolveOpenAction(
            boolean isFolder,
            boolean isCtrlPressed,
            boolean isShiftPressed,
            boolean isMiddleClick) {
        if (isCtrlPressed || isMiddleClick) {
            return isShiftPressed
                    ? BookmarkOpenAction.NEW_FOREGROUND_TAB
                    : BookmarkOpenAction.NEW_BACKGROUND_TAB;
        }
        if (isFolder) {
            // For folders, Shift has no special open effect and triggers standard folder expansion.
            return BookmarkOpenAction.EXPAND_FOLDER;
        }
        if (isShiftPressed) {
            return BookmarkOpenAction.NEW_WINDOW;
        }
        return BookmarkOpenAction.CURRENT_TAB;
    }

    /**
     * Handles opening a bookmark item (URL or folder) according to modifier keys.
     *
     * @return True if an open action was performed (in current tab, new tab, or new window); false
     *     if the item is a folder and no modifier action was taken (meaning standard folder
     *     expansion should proceed).
     */
    private boolean openBookmarkItem(
            BookmarkItem item,
            boolean isCtrlPressed,
            boolean isShiftPressed,
            boolean isMiddleClick) {
        final Profile profile = assertNonNull(mProfileSupplier.get());
        final boolean isOffTheRecord = profile.isOffTheRecord();

        switch (resolveOpenAction(item.isFolder(), isCtrlPressed, isShiftPressed, isMiddleClick)) {
            case BookmarkOpenAction.NEW_FOREGROUND_TAB:
                openBookmarkItemInNewTabs(item, isOffTheRecord, TabLaunchType.FROM_CHROME_UI);
                return true;
            case BookmarkOpenAction.NEW_BACKGROUND_TAB:
                openBookmarkItemInNewTabs(
                        item, isOffTheRecord, TabLaunchType.FROM_BOOKMARK_BAR_BACKGROUND);
                return true;
            case BookmarkOpenAction.NEW_WINDOW:
                mBookmarkOpener.openBookmarksInNewWindow(List.of(item.getId()), isOffTheRecord);
                return true;
            case BookmarkOpenAction.CURRENT_TAB:
                mBookmarkOpener.openBookmarkInCurrentTab(item.getId(), isOffTheRecord);
                return true;
            case BookmarkOpenAction.EXPAND_FOLDER:
                return false;
        }
        return false;
    }

    private void onBookmarkItemLongClick(BookmarkItem item) {
        showContextMenuForBookmarkItem(item, BookmarkBarContextMenuGesture.LONG_PRESS);
    }

    private void showContextMenuForBookmarkItem(
            BookmarkItem item, @BookmarkBarContextMenuGesture int gesture) {
        if (!ChromeFeatureList.sBookmarksBarContextMenu.isEnabled()) {
            return;
        }
        View anchorView = getAnchorViewForBookmark(item);
        if (anchorView == null) return;
        int entrypoint =
                item.isFolder()
                        ? BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_FOLDER
                        : BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_ITEM;
        showContextMenuAsync(
                item.getId(), entrypoint, gesture, anchorView, new Point(mLastTouchPoint));
    }

    private void onItemsOverflowChange(boolean itemsOverflow) {
        mModel.set(
                BookmarkBarProperties.OVERFLOW_BUTTON_VISIBILITY,
                itemsOverflow ? View.VISIBLE : View.INVISIBLE);
    }

    private void onOverflowButtonClick() {
        // Open the overflow popup iff the active profile and model are unchanged to prevent
        // accidentally opening the popup for the wrong profile/model. We will only record the click
        // event if this guard passes, so the data shows only actions that resulted in a change.
        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                (profile, model) -> {
                    // Get an ordered list of all the children (both folders and web pages) of the
                    // bookmarks bar.
                    List<BookmarkId> allBookmarkItems = BookmarkUtils.getDesktopBookmarkIds(model);

                    // Get the index of the first hidden item from the LayoutManager.
                    int firstHiddenIndex =
                            mBookmarkBarItemsLayoutManager.getFirstHiddenItemPosition();

                    // Create a new list containing only the hidden items.
                    List<BookmarkId> hiddenItems = new ArrayList<>();
                    if (firstHiddenIndex < allBookmarkItems.size()) {
                        hiddenItems =
                                allBookmarkItems.subList(firstHiddenIndex, allBookmarkItems.size());
                    }

                    // Build the menu model using only the hidden items.
                    ModelList hiddenItemsModelList = buildMenuModelListFromIds(model, hiddenItems);

                    // Get the anchor view, which is bookmark_bar_overflow_button.
                    View anchorView = mBookmarkBarView.getOverflowButton();
                    if (anchorView == null) return;

                    // Show the popup with the filtered model. Notice that when we call
                    // mPopupCoordinator.showFolderItemsPopup inside #onBookmarkItemClick, we are
                    // calling it for one specific folder in the bookmarks bar, whereas here it is
                    // for all the hidden items in the entire bookmarks bar ("desktopFolder").
                    BookmarkBarUtils.recordClick(BookmarkBarClickType.OVERFLOW_MENU);
                    showFolderItemsPopup(
                            anchorView, hiddenItemsModelList, profile.isOffTheRecord());
                });
    }

    private void onProfileChange(@Nullable Profile newProfile) {
        // NOTE: This also cancels any pending instantiation of dependencies for a previously
        // active profile. Otherwise, if the active profile changes more than once before the
        // bookmark model finishes loading (e.g. A -> B -> A), multiple callbacks could pass the
        // relevance check below and all but the last set of dependencies would be leaked.
        destroyProfileDependencies();

        mItemsModel.clear();

        dismissPopupMenu();

        if (newProfile == null || mCallbackController == null) {
            return;
        }

        // Instantiate dependencies iff the active profile and model are unchanged to prevent
        // accidentally instantiating dependencies for the wrong profile/model.
        mProfileChangeCallbackController = new CallbackController();
        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                mProfileChangeCallbackController,
                (profile, model) -> {
                    mImageFetcher =
                            new BookmarkImageFetcher(
                                    profile,
                                    mActivity,
                                    model,
                                    ImageFetcherFactory.createImageFetcher(
                                            ImageFetcherConfig.IN_MEMORY_WITH_DISK_CACHE,
                                            profile.getProfileKey(),
                                            GlobalDiscardableReferencePool.getReferencePool()),
                                    FaviconUtils.createCircularIconGenerator(mActivity));

                    mItemsProvider = new BookmarkBarItemsProvider(model, this);

                    if (mSnackbarManagerSupplier.get() != null) {
                        mBookmarkUndoController =
                                new BookmarkUndoController(
                                        mActivity, model, mSnackbarManagerSupplier.get());
                    }
                });
    }

    /**
     * Destroys dependencies scoped to the active profile and cancels their pending instantiation,
     * if any.
     */
    private void destroyProfileDependencies() {
        if (mProfileChangeCallbackController != null) {
            mProfileChangeCallbackController.destroy();
            mProfileChangeCallbackController = null;
        }

        if (mImageFetcher != null) {
            mImageFetcher.destroy();
            mImageFetcher = null;
        }

        if (mItemsProvider != null) {
            mItemsProvider.destroy();
            mItemsProvider = null;
        }

        if (mBookmarkUndoController != null) {
            mBookmarkUndoController.destroy();
            mBookmarkUndoController = null;
        }
    }

    private void runIfStillRelevantAfterFinishLoadingBookmarkModel(
            BiConsumer<Profile, BookmarkModel> callback) {
        if (mCallbackController == null) return;
        runIfStillRelevantAfterFinishLoadingBookmarkModel(mCallbackController, callback);
    }

    private void runIfStillRelevantAfterFinishLoadingBookmarkModel(
            CallbackController callbackController, BiConsumer<Profile, BookmarkModel> callback) {
        final var profile = mProfileSupplier.get();
        if (profile == null) return;

        final var model = BookmarkModel.getForProfile(profile);
        model.finishLoadingBookmarkModel(
                callbackController.makeCancelable(
                        () -> {
                            // Ensure the active profile hasn't changed while loading the model.
                            final var profileAfterLoading = assertNonNull(mProfileSupplier.get());
                            if (!Objects.equals(profile, profileAfterLoading)) return;

                            // Ensure the active model hasn't changed while loading the model.
                            final var modelAfterLoading =
                                    BookmarkModel.getForProfile(profileAfterLoading);
                            if (!Objects.equals(model, modelAfterLoading)) return;

                            // Run the callback iff the active profile and model are unchanged to
                            // avoid running the callback for the wrong profile/model.
                            callback.accept(profileAfterLoading, modelAfterLoading);
                        }));
    }

    // BookmarkBarContextMenuDelegate implementation.

    @Override
    public void openInNewTab(BookmarkId id) {
        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                (Profile profile, BookmarkModel model) ->
                        mBookmarkOpener.openBookmarksInNewTabs(
                                List.of(id),
                                profile.isOffTheRecord(),
                                TabLaunchType.FROM_BOOKMARK_BAR_BACKGROUND));
    }

    @Override
    public void openInNewWindow(BookmarkId id) {
        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                (Profile profile, BookmarkModel _) ->
                        mBookmarkOpener.openBookmarksInNewWindow(
                                List.of(id), profile.isOffTheRecord()));
    }

    @Override
    public void openInIncognitoWindow(BookmarkId id) {
        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                (_, _) ->
                        mBookmarkOpener.openBookmarksInNewWindow(
                                List.of(id), /* incognito= */ true));
    }

    @Override
    public void openBookmarksInNewTabs(List<BookmarkId> ids) {
        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                (Profile profile, BookmarkModel _) ->
                        mBookmarkOpener.openBookmarksInNewTabs(
                                ids,
                                profile.isOffTheRecord(),
                                TabLaunchType.FROM_BOOKMARK_BAR_BACKGROUND));
    }

    @Override
    public void openBookmarksInNewWindow(List<BookmarkId> ids) {
        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                (Profile profile, BookmarkModel _) ->
                        mBookmarkOpener.openBookmarksInNewWindow(ids, profile.isOffTheRecord()));
    }

    @Override
    public void openBookmarksInIncognitoWindow(List<BookmarkId> ids) {
        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                (_, _) -> mBookmarkOpener.openBookmarksInNewWindow(ids, /* incognito= */ true));
    }

    @Override
    public void openBookmarksInNewTabGroup(List<BookmarkId> ids, @Nullable String title) {
        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                (Profile profile, BookmarkModel _) ->
                        mBookmarkOpener.openBookmarksInNewTabGroup(
                                ids, profile.isOffTheRecord(), title));
    }

    @Override
    public void openFolderInNewTabs(BookmarkId folderId) {
        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                (profile, model) -> {
                    mBookmarkOpener.openFolderBookmarksInNewTabs(
                            folderId,
                            profile.isOffTheRecord(),
                            TabLaunchType.FROM_BOOKMARK_BAR_BACKGROUND);
                });
    }

    @Override
    public void openFolderInNewWindow(BookmarkId folderId) {
        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                (profile, model) ->
                        mBookmarkOpener.openFolderBookmarksInNewWindow(
                                folderId, profile.isOffTheRecord()));
    }

    @Override
    public void openFolderInIncognitoWindow(BookmarkId folderId) {
        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                (profile, model) -> {
                    mBookmarkOpener.openFolderBookmarksInNewWindow(folderId, /* incognito= */ true);
                });
    }

    @Override
    public void openFolderInNewTabGroup(BookmarkId folderId, @Nullable String title) {
        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                (profile, model) -> {
                    mBookmarkOpener.openFolderBookmarksInNewTabGroup(
                            folderId, profile.isOffTheRecord(), title);
                });
    }

    @Override
    public void editBookmark(BookmarkId id) {
        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                (Profile profile, BookmarkModel _) ->
                        assertNonNull(mBookmarkManagerOpenerSupplier.get())
                                .startEditActivity(mActivity, profile, id));
    }

    @Override
    public void moveBookmark(BookmarkId id) {
        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                (Profile profile, BookmarkModel _) ->
                        assertNonNull(mBookmarkManagerOpenerSupplier.get())
                                .startFolderPickerActivity(mActivity, profile, id));
    }

    /**
     * Deletes a bookmark from the Bookmarks Bar, passing this mediator's persistent 1:1 {@link
     * BookmarkUndoController} as the originator to isolate snackbar display to this window.
     */
    @Override
    public void deleteBookmark(BookmarkId id) {
        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                (profile, model) -> model.deleteBookmarks(mBookmarkUndoController, id));
    }

    @Override
    public void cutBookmark(BookmarkId id) {
        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                (profile, model) -> model.cutToClipboard(id, profile.isOffTheRecord()));
    }

    @Override
    public void copyBookmark(BookmarkId id) {
        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                (profile, model) -> model.copyToClipboard(id, profile.isOffTheRecord()));
    }

    @Override
    public void pasteBookmark(BookmarkId parentId, @Nullable BookmarkId insertAfterId) {
        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                (profile, model) -> {
                    BookmarkItem parent = model.getBookmarkById(parentId);
                    if (parent == null || !parent.isFolder()) return;
                    int index = APPEND_INDEX;
                    if (insertAfterId != null) {
                        int anchorIndex = model.getChildIds(parentId).indexOf(insertAfterId);
                        if (anchorIndex >= 0) {
                            index = anchorIndex + 1;
                        }
                    }
                    model.pasteFromClipboard(parentId, index);
                });
    }

    @Override
    public void addPage(BookmarkId parentId) {
        Tab tab = mCurrentTabSupplier.get();
        if (tab == null) return;
        String title = tab.getTitle();
        GURL url = tab.getUrl();
        if (url == null || !url.isValid() || url.isEmpty()) return;

        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                (profile, model) -> {
                    int index = model.getChildCount(parentId);
                    BookmarkId newId = model.addBookmark(parentId, index, title, url);
                    if (newId != null) {
                        assertNonNull(mBookmarkManagerOpenerSupplier.get())
                                .startEditActivity(mActivity, profile, newId);
                    }
                });
    }

    @Override
    public void addFolder(BookmarkId parentId) {
        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                (profile, model) -> {
                    BookmarkAddNewFolderCoordinator addNewFolderCoordinator =
                            new BookmarkAddNewFolderCoordinator(
                                    mActivity, mModalDialogManagerSupplier.get(), model);
                    addNewFolderCoordinator.show(parentId);
                });
    }

    @Override
    public void openBookmarksManager(BookmarkId folderId) {
        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                (Profile profile, BookmarkModel _) ->
                        assertNonNull(mBookmarkManagerOpenerSupplier.get())
                                .showBookmarkManager(
                                        mActivity, mCurrentTabSupplier.get(), profile, folderId));
    }

    @Override
    public void toggleBookmarksBar() {
        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                (Profile profile, BookmarkModel _) ->
                        BookmarkBarUtils.toggleShowBookmarksBar(
                                profile, /* fromKeyboardShortcut= */ false));
    }

    @Override
    public void setBookmarksBarVisibilityToAlwaysHide() {
        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                (Profile profile, BookmarkModel _) ->
                        BookmarkBarUtils.setBookmarkBarVisibilityState(
                                profile,
                                BookmarkBarVisibilityState.ALWAYS_HIDE,
                                BookmarkBarSettingChangeOrigin.BOOKMARK_BAR_CONTEXT_MENU));
    }

    @Override
    public void setBookmarksBarVisibilityToAlwaysShow() {
        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                (Profile profile, BookmarkModel _) ->
                        BookmarkBarUtils.setBookmarkBarVisibilityState(
                                profile,
                                BookmarkBarVisibilityState.ALWAYS_SHOW,
                                BookmarkBarSettingChangeOrigin.BOOKMARK_BAR_CONTEXT_MENU));
    }

    @Override
    public void setBookmarksBarVisibilityToOnlyShowOnNTP() {
        runIfStillRelevantAfterFinishLoadingBookmarkModel(
                (Profile profile, BookmarkModel _) ->
                        BookmarkBarUtils.setBookmarkBarVisibilityState(
                                profile,
                                BookmarkBarVisibilityState.ONLY_SHOW_ON_NTP,
                                BookmarkBarSettingChangeOrigin.BOOKMARK_BAR_CONTEXT_MENU));
    }

    public void setVisibility(boolean isVisible) {
        if (!isVisible) {
            mContextMenuRequestId++;
        }
        mModel.set(BookmarkBarProperties.VISIBILITY, isVisible ? View.VISIBLE : View.GONE);
    }

    private int getIndexInBookmarksBar(BookmarkItem item) {
        // Get the main data model for all bookmarks for the user.
        BookmarkModel bookmarkModel =
                BookmarkModel.getForProfile(assertNonNull(mProfileSupplier.get()));
        if (bookmarkModel == null) return INVALID_INDEX;

        return BookmarkUtils.getDesktopBookmarkIds(bookmarkModel).indexOf(item.getId());
    }

    private @Nullable View getAnchorViewForBookmark(BookmarkItem item) {
        // Find the pos of the specific folder we selected.
        int index = getIndexInBookmarksBar(item);
        if (index == INVALID_INDEX) return null;

        // Get the view holder of that pos.
        RecyclerView.ViewHolder holder = mItemsRecyclerView.findViewHolderForAdapterPosition(index);
        return (holder != null) ? holder.itemView : null;
    }

    // Builds the menu model list for a clicked folder in the bookmarks bar. Only the direct
    // children are built here; each child folder builds its own children the first time its
    // submenu opens (see SUBMENU_PROVIDER in #createListItemForBookmarkFolder).
    ModelList buildMenuModelListForFolder(BookmarkModel bookmarkModel, BookmarkId folderId) {
        List<BookmarkId> childIds = bookmarkModel.getChildIds(folderId);
        return buildMenuModelListFromIds(bookmarkModel, childIds);
    }

    // A reusable method that returns the ModelList from a specific list of Ids.
    ModelList buildMenuModelListFromIds(BookmarkModel bookmarkModel, List<BookmarkId> bookmarkIds) {
        ModelList modelList = new ModelList();

        // Iterate through the ordered list of all the children (both folders and links) of this
        // folder.
        for (BookmarkId childId : bookmarkIds) {
            BookmarkItem childBookmarkItem = bookmarkModel.getBookmarkById(childId);
            if (childBookmarkItem == null) continue;
            if (childBookmarkItem.isFolder()) {
                modelList.add(createListItemForBookmarkFolder(bookmarkModel, childBookmarkItem));
            } else {
                modelList.add(createListItemForBookmarkLeaf(childBookmarkItem));
            }
        }
        if (modelList.isEmpty() && ChromeFeatureList.sFlyoutInBookmarksBar.isEnabled()) {
            modelList.add(createEmptyFolderListItem());
        }
        return modelList;
    }

    @SuppressLint("ClickableViewAccessibility")
    private PropertyModel.Builder createBasePopupMenuItemBuilder(
            PropertyKey[] keys, BookmarkItem bookmarkItem) {
        final Profile profile = mProfileSupplier.get();
        final boolean isIncognito = profile != null && profile.isOffTheRecord();
        final @StyleRes int textAppearanceId =
                isIncognito
                        ? R.style.TextAppearance_DensityAdaptive_TextLarge_Primary_Baseline_Light
                        : Resources.ID_NULL;

        return new PropertyModel.Builder(keys)
                .with(ListMenuItemProperties.TITLE, getTitle(bookmarkItem))
                .with(
                        ListMenuItemProperties.CONTENT_DESCRIPTION,
                        getContentDescription(bookmarkItem))
                .with(ListMenuItemProperties.TOOLTIP, getTooltip(bookmarkItem))
                .with(ListMenuItemProperties.IS_TEXT_ELLIPSIZED_AT_END, true)
                .with(ListMenuItemProperties.ENABLED, true)
                .with(
                        ListMenuItemProperties.LONG_CLICK_LISTENER,
                        (v) -> {
                            if (!ChromeFeatureList.sBookmarksBarContextMenu.isEnabled()) {
                                return false;
                            }
                            int entrypoint =
                                    bookmarkItem.isFolder()
                                            ? BookmarkBarContextMenuEntrypoint.POPUP_FOLDER
                                            : BookmarkBarContextMenuEntrypoint.POPUP_ITEM;
                            showContextMenuAsync(
                                    bookmarkItem.getId(),
                                    entrypoint,
                                    BookmarkBarContextMenuGesture.LONG_PRESS,
                                    v,
                                    new Point(mLastTouchPoint));
                            return true;
                        })
                .with(
                        ListMenuItemProperties.TOUCH_LISTENER,
                        (v, event) -> handlePopupItemTouch(bookmarkItem, v, event))
                .with(
                        ListMenuItemProperties.GENERIC_MOTION_LISTENER,
                        (v, event) -> handlePopupItemGenericMotion(bookmarkItem, event))
                .with(ListMenuItemProperties.TEXT_APPEARANCE_ID, textAppearanceId);
    }

    // Folders do not have urls.
    @SuppressLint("ClickableViewAccessibility")
    private ListItem createListItemForBookmarkFolder(
            BookmarkModel bookmarkModel, BookmarkItem bookmarkItem) {

        if (mFolderIconBitmap == null) {
            Drawable folderIcon =
                    BookmarkViewUtils.getFolderIcon(
                            mActivity,
                            bookmarkItem.getId(),
                            bookmarkModel,
                            BookmarkRowDisplayPref.VISUAL);
            // Cache the folder icon bitmap on the mediator instance so we only convert it once.
            mFolderIconBitmap = drawableToBitmap(folderIcon);
        }

        final Profile profile = mProfileSupplier.get();
        final boolean isIncognito = profile != null && profile.isOffTheRecord();

        // Build the children (and fetch their favicons) only when the submenu first opens, so
        // opening a folder costs O(direct children) instead of O(entire subtree).
        LazyOneshotSupplier<List<ListItem>> childrenSupplier =
                LazyOneshotSupplier.fromSupplier(
                        () -> {
                            // Ignore late submenu opens after mediator teardown or a profile swap.
                            if (mCallbackController == null
                                    || !Objects.equals(profile, mProfileSupplier.get())) {
                                return List.of();
                            }
                            List<ListItem> childrenList = new ArrayList<>();
                            // The folder may have been deleted (e.g. by sync) or the model torn
                            // down while the parent popup stayed open.
                            if (bookmarkModel.isBookmarkModelLoaded()
                                    && bookmarkModel.doesBookmarkExist(bookmarkItem.getId())) {
                                for (ListItem item :
                                        buildMenuModelListForFolder(
                                                bookmarkModel, bookmarkItem.getId())) {
                                    childrenList.add(item);
                                }
                            }
                            if (childrenList.isEmpty()) {
                                childrenList.add(createEmptyFolderListItem());
                            }
                            return childrenList;
                        });

        View.OnClickListener clickListener = (v) -> handlePopupItemClick(bookmarkItem);

        final PropertyModel model =
                createBasePopupMenuItemBuilder(ListMenuSubmenuItemProperties.ALL_KEYS, bookmarkItem)
                        .with(
                                ListMenuSubmenuItemProperties.SUBMENU_PROVIDER,
                                () -> assertNonNull(childrenSupplier.get()))
                        .with(ListMenuItemProperties.START_ICON_BITMAP, mFolderIconBitmap)
                        .with(ListMenuItemProperties.CLICK_LISTENER, clickListener)
                        .with(
                                ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID,
                                isIncognito
                                        ? R.color.default_icon_color_light
                                        : R.color.default_icon_color_tint_list)
                        .build();

        ListItem listItem = new ListItem(ListItemType.MENU_ITEM_WITH_SUBMENU, model);
        model.set(
                ListMenuItemProperties.KEY_LISTENER,
                createPopupMenuItemKeyListener(model, bookmarkItem));
        return listItem;
    }

    // Bookmark leaves are web pages and not folders. They do not have any children (sub menu
    // items).
    @SuppressLint("ClickableViewAccessibility")
    private ListItem createListItemForBookmarkLeaf(BookmarkItem bookmarkItem) {
        // When building this model, we add both a touch and click listener. This click listener is
        // to handle AccessibilityServices, which send click events rather than touch events.
        // Without the listener added here, actions performed on a leaf node in the anchored pop up
        // will have no effect. Taps, keyboard, and mice all send touch events and do not send click
        // events, so there are no cases of double events be received.
        PropertyModel model =
                createBasePopupMenuItemBuilder(ListMenuItemProperties.ALL_KEYS, bookmarkItem)
                        .with(ListMenuItemProperties.KEEP_START_ICON_SPACING_WHEN_HIDDEN, true)
                        .with(
                                ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID,
                                Resources.ID_NULL)
                        .with(
                                ListMenuItemProperties.CLICK_LISTENER,
                                (v) -> handlePopupItemClick(bookmarkItem))
                        .build();
        if (mImageFetcher != null) {
            mImageFetcher.fetchFaviconForBookmark(
                    bookmarkItem,
                    (iconDrawable) -> {
                        // Update property model once we fetch the icon.
                        model.set(ListMenuItemProperties.START_ICON_DRAWABLE, iconDrawable);
                    });
        }

        ListItem listItem = new ListItem(ListItemType.MENU_ITEM, model);
        model.set(
                ListMenuItemProperties.KEY_LISTENER,
                createPopupMenuItemKeyListener(model, bookmarkItem));
        return listItem;
    }

    private ListItem createEmptyFolderListItem() {
        PropertyModel model =
                new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                        .with(
                                ListMenuItemProperties.TITLE,
                                mActivity.getString(R.string.bookmarks_bar_empty_message))
                        .with(
                                ListMenuItemProperties.TEXT_APPEARANCE_ID,
                                R.style.TextAppearance_TextMedium_Disabled)
                        .with(ListMenuItemProperties.ENABLED, false)
                        .build();
        return new ListItem(ListItemType.MENU_ITEM, model);
    }

    // Start of popup event handlers

    /**
     * Handles the beginning of physical taps/touches and consumes synthetic callbacks (via
     * OnTouchListener).
     */
    private boolean handlePopupItemTouch(BookmarkItem bookmarkItem, View v, MotionEvent event) {
        int action = event.getActionMasked();
        int buttonState = event.getButtonState();

        if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_BUTTON_PRESS) {
            mLastTouchPoint.set((int) event.getX(), (int) event.getY());
            mLastTouchButtonState = buttonState;
            mLastTouchMetaState = event.getMetaState();

            boolean isSecondary = (buttonState & MotionEvent.BUTTON_SECONDARY) != 0;
            mIsActiveGestureSecondary =
                    isSecondary && ChromeFeatureList.sBookmarksBarContextMenu.isEnabled();
            if (mIsActiveGestureSecondary) {
                int entrypoint =
                        bookmarkItem.isFolder()
                                ? BookmarkBarContextMenuEntrypoint.POPUP_FOLDER
                                : BookmarkBarContextMenuEntrypoint.POPUP_ITEM;
                showContextMenuAsync(
                        bookmarkItem.getId(),
                        entrypoint,
                        BookmarkBarContextMenuGesture.RIGHT_CLICK,
                        v,
                        new Point(mLastTouchPoint));
                return true;
            }

            boolean isTertiary = (buttonState & MotionEvent.BUTTON_TERTIARY) != 0;
            if (isTertiary) {
                return true;
            }
        }

        if (action == MotionEvent.ACTION_UP
                || action == MotionEvent.ACTION_CANCEL
                || action == MotionEvent.ACTION_BUTTON_RELEASE) {
            if ((mLastTouchButtonState & MotionEvent.BUTTON_TERTIARY) != 0) {
                // Consume middle-click touch events to prevent accidental primary triggers.
                // Execution of these actions is safely deferred to handlePopupItemGenericMotion.
                mLastTouchButtonState = 0;
                return true;
            }

            if (mIsActiveGestureSecondary) {
                mIsActiveGestureSecondary = false;
                return true;
            }
        }
        return false;
    }

    /** Handles successfully completed taps and standard click releases (via OnClickListener). */
    private void handlePopupItemClick(BookmarkItem bookmarkItem) {
        BookmarkBarUtils.recordClick(
                bookmarkItem.isFolder()
                        ? BookmarkBarClickType.POP_UP_FOLDER
                        : BookmarkBarClickType.POP_UP_URL);

        boolean isCtrlPressed = (mLastTouchMetaState & KeyEvent.META_CTRL_ON) != 0;
        boolean isShiftPressed = (mLastTouchMetaState & KeyEvent.META_SHIFT_ON) != 0;

        BookmarkBarUtils.recordClickModifier(
                isCtrlPressed, isShiftPressed, /* isMiddleClick= */ false);

        if (openBookmarkItem(
                bookmarkItem, isCtrlPressed, isShiftPressed, /* isMiddleClick= */ false)) {
            dismissPopupMenu();
        }
    }

    /** Handles pure hardware pointer events like middle-clicks (via OnGenericMotionListener). */
    private boolean handlePopupItemGenericMotion(BookmarkItem bookmarkItem, MotionEvent event) {
        final boolean isMiddleClick =
                event.getActionMasked() == MotionEvent.ACTION_BUTTON_RELEASE
                        && event.getActionButton() == MotionEvent.BUTTON_TERTIARY;
        if (!isMiddleClick) {
            return false;
        }

        final int metaState = event.getMetaState();
        final boolean isCtrlPressed = (metaState & KeyEvent.META_CTRL_ON) != 0;
        final boolean isShiftPressed = (metaState & KeyEvent.META_SHIFT_ON) != 0;

        BookmarkBarUtils.recordClick(
                bookmarkItem.isFolder()
                        ? BookmarkBarClickType.POP_UP_FOLDER
                        : BookmarkBarClickType.POP_UP_URL);
        BookmarkBarUtils.recordClickModifier(
                isCtrlPressed, isShiftPressed, /* isMiddleClick= */ true);
        if (openBookmarkItem(
                bookmarkItem, isCtrlPressed, isShiftPressed, /* isMiddleClick= */ true)) {
            dismissPopupMenu();
        }
        return true;
    }

    // End of popup event handlers

    private void openBookmarkItemInNewTabs(
            BookmarkItem item, boolean isOffTheRecord, @TabLaunchType int tabLaunchType) {
        if (item.isFolder()) {
            runIfStillRelevantAfterFinishLoadingBookmarkModel(
                    (profile, model) ->
                            mBookmarkOpener.openFolderBookmarksInNewTabs(
                                    item.getId(), isOffTheRecord, tabLaunchType));
        } else {
            mBookmarkOpener.openBookmarksInNewTabs(
                    List.of(item.getId()), isOffTheRecord, tabLaunchType);
        }
    }

    private static Bitmap drawableToBitmap(Drawable drawable) {
        Bitmap bitmap =
                Bitmap.createBitmap(
                        drawable.getIntrinsicWidth(),
                        drawable.getIntrinsicHeight(),
                        Bitmap.Config.ARGB_8888);
        Canvas canvas = new Canvas(bitmap);
        drawable.setBounds(0, 0, canvas.getWidth(), canvas.getHeight());
        drawable.draw(canvas);
        return bitmap;
    }

    public void onBrowserControlsChanged(int topControlsHeight, int bottomControlsHeight) {
        mPopupCoordinator.onBrowserControlsChanged(topControlsHeight, bottomControlsHeight);
    }

    /**
     * Dismisses the pop up menu if it is open, used for upstream clients/owners communicating state
     * changes from external components, e.g. screen width change.
     */
    public void dismissPopupMenu() {
        mContextMenuRequestId++;
        mPopupCoordinator.dismiss();
    }

    // Builds and returns an OnKeyListener for every item in the popup menu.
    private View.OnKeyListener createPopupMenuItemKeyListener(
            PropertyModel model, BookmarkItem bookmarkItem) {
        // view is the root View object inflated from list_menu_item.xml.
        return (view, keyCode, event) -> {
            // ACTION_DOWN is used because KeyNavigationUtil#isGoBackward depends on isActionDown to
            // be true.
            if (event.getAction() == KeyEvent.ACTION_DOWN) {
                // Handle Left Arrow to go back to the parent menu.
                if (KeyNavigationUtil.isGoBackward(event)) {
                    // Directly find the submenu header, which the go back onClickListener is
                    // attached to.
                    View headerView = findMenuHeaderView(view);
                    if (headerView != null) {
                        // Calls headerBackClick.run() in ListMenuUtils.
                        headerView.performClick();
                        // We've handled the left arrow, so consume the event.
                        return true;
                    }
                }

                // Handle Right Arrow to drill-down only if the item is a folder.
                if (KeyNavigationUtil.isGoForward(event) && bookmarkItem.isFolder()) {
                    // Get the pre-made "open submenu" click listener from the model.
                    View.OnClickListener clickListener =
                            model.get(ListMenuItemProperties.CLICK_LISTENER);
                    if (clickListener != null) {
                        // Calls ListMenuUtils#onItemWithSubmenuClicked.
                        BookmarkBarUtils.recordClick(BookmarkBarClickType.POP_UP_FOLDER);
                        BookmarkBarUtils.recordClickModifier(
                                event.isCtrlPressed(),
                                event.isShiftPressed(),
                                /* isMiddleClick= */ false);
                        clickListener.onClick(view);
                    }
                    // We've handled the right arrow, so consume the event.
                    return true;
                }
            }
            // Only proceed if the user has released the Enter key.
            if (event.getAction() == KeyEvent.ACTION_UP && keyCode == KeyEvent.KEYCODE_ENTER) {
                if (bookmarkItem.isFolder()) {
                    // Get the pre-made "open submenu" click listener from the model.
                    View.OnClickListener clickListener =
                            model.get(ListMenuItemProperties.CLICK_LISTENER);
                    if (clickListener != null) {
                        // Calls ListMenuUtils#onItemWithSubmenuClicked.
                        BookmarkBarUtils.recordClick(BookmarkBarClickType.POP_UP_FOLDER);
                        BookmarkBarUtils.recordClickModifier(
                                event.isCtrlPressed(),
                                event.isShiftPressed(),
                                /* isMiddleClick= */ false);
                        clickListener.onClick(view);
                    }
                    return true;
                }

                // When not a folder, this must be a URL, which will be opened in either the current
                // tab, a new window when Shift is pressed, or a new tab when Ctrl is also pressed.
                BookmarkBarUtils.recordClick(BookmarkBarClickType.POP_UP_URL);
                BookmarkBarUtils.recordClickModifier(
                        event.isCtrlPressed(), event.isShiftPressed(), /* isMiddleClick= */ false);
                if (openBookmarkItem(
                        bookmarkItem,
                        event.isCtrlPressed(),
                        event.isShiftPressed(),
                        /* isMiddleClick= */ false)) {
                    dismissPopupMenu();
                }
                return true;
            }
            return false;
        };
    }

    /**
     * Finds the header view within the current popup menu by traversing up from a given item
     * (list_menu_item.xml). This method is used to trigger the back navigation for the left arrow
     * key.
     *
     * @param currentItemView The view of a currently focused menu item.
     * @return The menu header view if found, otherwise null.
     */
    private @Nullable View findMenuHeaderView(View currentItemView) {
        ViewParent parent = currentItemView.getParent();
        // Walk up the tree until we find a parent that contains R.id.menu_header.
        while (parent instanceof View) {
            View parentView = (View) parent;
            ListView headerListView = parentView.findViewById(R.id.menu_header);
            if (headerListView != null && headerListView.getChildCount() > 0) {
                // If headerListView is not null, there will only be one item inside it,
                // the headerView that acts as the back button.
                return headerListView.getChildAt(0);
            }
            parent = parentView.getParent();
        }
        return null;
    }

    /**
     * Creates a list item to render in the bookmark bar for the specified bookmark item.
     *
     * @param clickCallback The callback to invoke on list item click events.
     * @param imageFetcher The image fetcher to use for rendering favicons.
     * @param item The bookmark item for which to create a renderable list item.
     * @param iconTintRes The theme-aware color resource ID for the icon tint.
     * @param textStyleRes The theme-aware style resource ID for the text appearance.
     * @param backgroundResId The theme-aware drawable resource ID for the button's background.
     * @return The created list item to render in the bookmark bar.
     */
    private ListItem createListItemFor(
            BookmarkItemClickCallback clickCallback,
            @Nullable BookmarkImageFetcher imageFetcher,
            BookmarkItem item,
            @ColorRes int iconTintRes,
            @StyleRes int textStyleRes,
            @DrawableRes int backgroundResId) {
        PropertyModel.Builder modelBuilder =
                new PropertyModel.Builder(BookmarkBarButtonProperties.ALL_KEYS)
                        .with(
                                BookmarkBarButtonProperties.CLICK_CALLBACK,
                                (metaState, buttonState) ->
                                        clickCallback.onClick(item, metaState, buttonState))
                        .with(
                                BookmarkBarButtonProperties.LONG_CLICK_LISTENER,
                                v -> {
                                    if (!ChromeFeatureList.sBookmarksBarContextMenu.isEnabled()) {
                                        return false;
                                    }
                                    onBookmarkItemLongClick(item);
                                    return true;
                                })
                        .with(
                                BookmarkBarButtonProperties.POINT_CALLBACK,
                                point -> mLastTouchPoint.set(point.x, point.y))
                        .with(
                                BookmarkBarButtonProperties.ICON_TINT_LIST_ID,
                                item.isFolder() ? iconTintRes : Resources.ID_NULL)
                        .with(
                                BookmarkBarButtonProperties.CONTENT_DESCRIPTION,
                                getContentDescription(item))
                        .with(BookmarkBarButtonProperties.TITLE, getTitle(item))
                        .with(BookmarkBarButtonProperties.TOOLTIP, getTooltip(item))
                        .with(BookmarkBarButtonProperties.BOOKMARK_ITEM, item)
                        .with(BookmarkBarButtonProperties.TEXT_APPEARANCE_ID, textStyleRes)
                        .with(BookmarkBarButtonProperties.BACKGROUND_DRAWABLE_ID, backgroundResId);

        if (imageFetcher != null) {
            modelBuilder.with(
                    BookmarkBarButtonProperties.ICON_SUPPLIER,
                    createIconSupplierFor(imageFetcher, item));
        }
        return new ListItem(BookmarkBarUtils.ViewType.ITEM, modelBuilder.build());
    }

    private static String getTitle(BookmarkItem item) {
        return item.getTitle();
    }

    private @Nullable String getContentDescription(BookmarkItem item) {
        // Screen readers read the visible title when there is no content description, so one is
        // only needed when the title alone isn't enough:
        // * Unnamed folder - "Folder"
        // * Named folder - "<Name> folder"
        // * Unnamed bookmark - "<URL>"
        // * Named bookmark - null, so the title "<Name>" is read
        String title = item.getTitle();
        if (item.isFolder()) {
            if (TextUtils.isEmpty(title)) return mActivity.getString(R.string.bookmark_folder);
            return mActivity.getString(R.string.bookmark_bar_folder_content_description, title);
        }
        if (TextUtils.isEmpty(title)) {
            return UrlFormatter.formatUrlForDisplayOmitHTTPScheme(item.getUrl().getSpec());
        }
        return null;
    }

    private String getTooltip(BookmarkItem item) {
        String title = item.getTitle();
        if (item.isFolder()) {
            return TextUtils.isEmpty(title)
                    ? mActivity.getString(R.string.unnamed_bookmark_folder)
                    : title;
        }
        String urlSpec = item.getUrl().getSpec();
        String formattedUrl = UrlFormatter.formatUrlForDisplayOmitHTTPScheme(urlSpec);
        if (TextUtils.isEmpty(title)) return formattedUrl;
        if (TextUtils.isEmpty(formattedUrl)) return title;
        if (title.equals(urlSpec) || title.equals(formattedUrl)) return formattedUrl;
        return title + "\n" + formattedUrl;
    }

    private LazyOneshotSupplier<Drawable> createIconSupplierFor(
            BookmarkImageFetcher imageFetcher, BookmarkItem item) {
        if (item.isFolder()) {
            return LazyOneshotSupplier.fromSupplier(
                    () ->
                            AppCompatResources.getDrawable(
                                    mActivity, R.drawable.ic_folder_outline_24dp));
        }
        return new LazyOneshotSupplierImpl<>() {
            @Override
            public void doSet() {
                imageFetcher.fetchFaviconForBookmark(item, this::set);
            }
        };
    }

    /**
     * Called by the Coordinator when the theme changes or when the tabs are switched. Updates the
     * cached theme resources, All Bookmarks and overflow buttons, and existing {@code mItemsModel}
     * entries in place.
     *
     * @param isIncognito Whether the current theme is incognito.
     * @param brandedColorScheme The brandedColorScheme, which accounts for incognito.
     */
    public void onThemeChanged(boolean isIncognito, @BrandedColorScheme int brandedColorScheme) {

        mCurrentIconTintRes =
                ThemeUtils.getThemedToolbarIconTintResForActivityState(
                        brandedColorScheme, /* isActivityFocused= */ true);
        mCurrentTextStyleRes =
                isIncognito
                        ? R.style.TextAppearance_TextMediumThick_Secondary_Baseline_Light
                        : R.style.TextAppearance_TextMediumThick_Secondary;

        // Select the correct ripple drawable based on the theme.
        mCurrentBackgroundId =
                isIncognito
                        ? R.drawable.bookmark_bar_ripple_baseline
                        : R.drawable.bookmark_bar_ripple;

        // Update the "All Bookmarks" star icon based on the correct theme.
        mAllBookmarksButtonModel.set(
                BookmarkBarButtonProperties.ICON_TINT_LIST_ID, mCurrentIconTintRes);

        // Update the "All Bookmarks" text based on the correct theme.
        mAllBookmarksButtonModel.set(
                BookmarkBarButtonProperties.TEXT_APPEARANCE_ID, mCurrentTextStyleRes);

        mAllBookmarksButtonModel.set(
                BookmarkBarButtonProperties.BACKGROUND_DRAWABLE_ID, mCurrentBackgroundId);

        // Update the background resource of the overflow button.
        View overflowButton = mBookmarkBarView.findViewById(R.id.bookmark_bar_overflow_button);
        if (overflowButton != null) {
            overflowButton.setBackgroundResource(mCurrentBackgroundId);
        }

        // Update all of the item models in the RecyclerView.
        for (ListItem listItem : mItemsModel) {
            PropertyModel model = listItem.model;

            model.set(BookmarkBarButtonProperties.TEXT_APPEARANCE_ID, mCurrentTextStyleRes);
            model.set(BookmarkBarButtonProperties.BACKGROUND_DRAWABLE_ID, mCurrentBackgroundId);

            BookmarkItem item = model.get(BookmarkBarButtonProperties.BOOKMARK_ITEM);
            // Only update the folder icon. The bookmark favicon is not theme-dependent.
            int iconTintRes = item.isFolder() ? mCurrentIconTintRes : Resources.ID_NULL;
            model.set(BookmarkBarButtonProperties.ICON_TINT_LIST_ID, iconTintRes);
        }
    }

    @Nullable Bitmap getFolderIconBitmapForTesting() {
        return mFolderIconBitmap;
    }

    void setPopupCoordinatorForTesting(BookmarkBarPopupCoordinator popupCoordinator) {
        mPopupCoordinator = popupCoordinator;
    }
}
