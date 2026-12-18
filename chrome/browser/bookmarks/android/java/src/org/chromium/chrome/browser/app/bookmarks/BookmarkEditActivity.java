// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.bookmarks;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Intent;
import android.content.res.Configuration;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.os.Bundle;
import android.text.TextUtils;
import android.view.Menu;
import android.view.MenuItem;
import android.view.View;
import android.view.ViewGroup.MarginLayoutParams;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import androidx.annotation.VisibleForTesting;
import androidx.appcompat.widget.Toolbar;
import androidx.core.content.ContextCompat;

import org.chromium.base.CallbackController;
import org.chromium.base.task.DebouncedTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.SnackbarActivity;
import org.chromium.chrome.browser.bookmarks.BookmarkEditMetrics;
import org.chromium.chrome.browser.bookmarks.BookmarkEditMetrics.BookmarkEditOutcome;
import org.chromium.chrome.browser.bookmarks.BookmarkImageFetcher;
import org.chromium.chrome.browser.bookmarks.BookmarkManagerOpener;
import org.chromium.chrome.browser.bookmarks.BookmarkManagerOpenerImpl;
import org.chromium.chrome.browser.bookmarks.BookmarkModel;
import org.chromium.chrome.browser.bookmarks.BookmarkModelObserver;
import org.chromium.chrome.browser.bookmarks.BookmarkTextInputLayout;
import org.chromium.chrome.browser.bookmarks.BookmarkUiPrefs;
import org.chromium.chrome.browser.bookmarks.BookmarkUiPrefs.BookmarkRowDisplayPref;
import org.chromium.chrome.browser.bookmarks.BookmarkUtils;
import org.chromium.chrome.browser.bookmarks.BookmarkViewUtils;
import org.chromium.chrome.browser.bookmarks.ImprovedBookmarkRow;
import org.chromium.chrome.browser.bookmarks.ImprovedBookmarkRowCoordinator;
import org.chromium.chrome.browser.bookmarks.ImprovedBookmarkRowProperties;
import org.chromium.chrome.browser.bookmarks.ImprovedBookmarkRowProperties.ImageVisibility;
import org.chromium.chrome.browser.bookmarks.ImprovedBookmarkRowViewBinder;
import org.chromium.chrome.browser.bookmarks.R;
import org.chromium.chrome.browser.commerce.ShoppingServiceFactory;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeControllerFactory;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkItem;
import org.chromium.components.image_fetcher.ImageFetcherConfig;
import org.chromium.components.image_fetcher.ImageFetcherFactory;
import org.chromium.components.url_formatter.UrlFormatter;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.UiUtils;
import org.chromium.ui.edge_to_edge.EdgeToEdgePadAdjuster;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;
import org.chromium.url.GURL;

import java.util.Objects;

/** The activity that enables the user to modify the title, url and parent folder of a bookmark. */
// TODO(crbug.com/40269559): Separate the activity from its view.
// TODO(crbug.com/40269559): Add a coordinator/mediator for business logic.
@NullMarked
public class BookmarkEditActivity extends SnackbarActivity {
    /** The intent extra specifying the ID of the bookmark to be edited. */
    public static final String INTENT_BOOKMARK_ID = "BookmarkEditActivity.BookmarkId";

    public static final int FOLDER_PICKER_REQUEST_CODE = 101;

    private static final String STATE_TITLE = "BookmarkEditActivity.Title";
    private static final String STATE_URL = "BookmarkEditActivity.Url";
    private static final String STATE_INITIAL_TITLE = "BookmarkEditActivity.InitialTitle";
    private static final String STATE_INITIAL_URL = "BookmarkEditActivity.InitialUrl";
    private static final String STATE_INITIAL_PARENT_ID = "BookmarkEditActivity.InitialParentId";
    private static final String STATE_FOLDER_PICKER_ACTIVE =
            "BookmarkEditActivity.FolderPickerActive";

    private BookmarkModel mModel;
    private Profile mProfile;
    private BookmarkManagerOpener mBookmarkManagerOpener;
    private BookmarkId mBookmarkId;
    private PropertyModel mFolderSelectRowModel;

    private ImprovedBookmarkRowCoordinator mFolderSelectRowCoordinator;
    private ImprovedBookmarkRow mFolderSelectRow;
    private BookmarkTextInputLayout mTitleEditText;
    private BookmarkTextInputLayout mUrlEditText;
    private @Nullable MenuItem mDeleteButton;
    private @Nullable View mCloseButton;
    private FrameLayout mFolderPickerRowContainer;

    private @Nullable String mInitialTitle;
    private @Nullable String mInitialUrl;
    private @Nullable BookmarkId mInitialParentId;
    private boolean mIsFolder;
    private boolean mOutcomeRecorded;
    private boolean mFolderPickerActive;

    /** Whether this instance uses the desktop dialog rather than the full-screen presentation. */
    private boolean mIsDesktopDialog;

    /**
     * Whether the display was tablet-width when this instance chose its presentation. With the
     * desktop dialog, a fold/unfold that changes this recreates the activity to switch
     * presentation.
     */
    private boolean mIsTabletDisplay;

    private @Nullable EdgeToEdgePadAdjuster mEdgeToEdgePadAdjuster;
    private @Nullable BookmarkUiPrefs mBookmarkUiPrefs;
    private @Nullable BookmarkImageFetcher mBookmarkImageFetcher;

    private final CallbackController mCallbackController = new CallbackController();
    private final DebouncedTask mPendingRefresh =
            new DebouncedTask(
                    TaskTraits.UI_DEFAULT,
                    /* delayMs= */ 0,
                    mCallbackController.makeCancelable(this::refresh));

    private final BookmarkUiPrefs.Observer mBookmarkUiPrefsObserver =
            new BookmarkUiPrefs.Observer() {
                @Override
                public void onBookmarkRowDisplayPrefChanged(
                        @BookmarkRowDisplayPref int displayPref) {
                    updateFolderPickerRow(displayPref);
                }
            };

    private final BookmarkModelObserver mBookmarkModelObserver =
            new BookmarkModelObserver() {
                @Override
                public void bookmarkModelChanged() {
                    // We often see/cause multiple bookmark changes at once. Route through
                    // mPendingRefresh to group the updates.
                    mPendingRefresh.trigger();
                }
            };

    @Override
    @Initializer
    protected void onProfileAvailable(Profile profile) {
        super.onProfileAvailable(profile);
        BookmarkUtils.makeTranslucentIfFloating(this);
        mProfile = profile;
        mModel = BookmarkModel.getForProfile(profile);
        mBookmarkManagerOpener = new BookmarkManagerOpenerImpl();
        mBookmarkId =
                BookmarkId.getBookmarkIdFromString(getIntent().getStringExtra(INTENT_BOOKMARK_ID));
        mModel.addObserver(mBookmarkModelObserver);
        BookmarkItem item = mModel.getBookmarkById(mBookmarkId);
        if (!mModel.doesBookmarkExist(mBookmarkId) || item == null) {
            finish();
            return;
        }

        mInitialTitle = item.getTitle();
        mInitialUrl = item.getUrl().getSpec();
        mInitialParentId = item.getParentId();
        mIsFolder = item.isFolder();

        int layoutId = mIsDesktopDialog ? R.layout.bookmark_edit_desktop : R.layout.bookmark_edit;
        setContentView(layoutId);
        mTitleEditText = findViewById(R.id.title_text);
        mUrlEditText = findViewById(R.id.url_text);

        boolean isFolder = item.isFolder();
        TextView folderTitle = findViewById(R.id.folder_title);
        folderTitle.setText(isFolder ? R.string.bookmark_parent_folder : R.string.bookmark_folder);
        mUrlEditText.setVisibility(isFolder ? View.GONE : View.VISIBLE);

        if (mIsDesktopDialog) {
            TextView titleView = findViewById(R.id.title);
            titleView.setText(isFolder ? R.string.edit_folder : R.string.edit_bookmark);
            mCloseButton = findViewById(R.id.close_button);
            if (mCloseButton != null) {
                mCloseButton.setOnClickListener(
                        (v) -> {
                            recordOutcome(BookmarkEditOutcome.CLOSED);
                            finish();
                        });
            }
        } else {
            Toolbar toolbar = findViewById(R.id.toolbar);
            setSupportActionBar(toolbar);
            assumeNonNull(getSupportActionBar()).setDisplayHomeAsUpEnabled(true);
            assumeNonNull(getSupportActionBar())
                    .setTitle(isFolder ? R.string.edit_folder : R.string.edit_bookmark);

            View shadow = findViewById(R.id.shadow);
            View scrollView = findViewById(R.id.scroll_view);
            scrollView
                    .getViewTreeObserver()
                    .addOnScrollChangedListener(
                            () ->
                                    shadow.setVisibility(
                                            scrollView.getScrollY() > 0
                                                    ? View.VISIBLE
                                                    : View.GONE));
            mEdgeToEdgePadAdjuster =
                    EdgeToEdgeControllerFactory.createForViewAndObserveSupplier(
                            scrollView, getEdgeToEdgeSupplier());
        }

        mBookmarkUiPrefs = new BookmarkUiPrefs(UserPrefs.get(profile.getOriginalProfile()));
        mBookmarkUiPrefs.addObserver(mBookmarkUiPrefsObserver);

        mBookmarkImageFetcher =
                new BookmarkImageFetcher(
                        profile,
                        this,
                        mModel,
                        ImageFetcherFactory.createImageFetcher(
                                ImageFetcherConfig.DISK_CACHE_ONLY, profile.getProfileKey()),
                        BookmarkViewUtils.getRoundedIconGenerator(
                                this, BookmarkRowDisplayPref.VISUAL));
        mFolderSelectRowCoordinator =
                new ImprovedBookmarkRowCoordinator(
                        this,
                        mBookmarkImageFetcher,
                        mModel,
                        mBookmarkUiPrefs,
                        ShoppingServiceFactory.getForProfile(profile));

        mFolderPickerRowContainer = findViewById(R.id.folder_row_container);

        if (mIsDesktopDialog) {
            View removeButton = findViewById(R.id.remove_button);
            removeButton.setOnClickListener(
                    (v) -> {
                        recordOutcome(BookmarkEditOutcome.DELETED);
                        mModel.deleteBookmark(mBookmarkId);
                        finish();
                    });
            View saveButton = findViewById(R.id.save_button);
            saveButton.setOnClickListener(
                    (v) -> {
                        saveBookmark();
                        recordOutcome(BookmarkEditOutcome.SAVED);
                        finish();
                    });
        }
        updateViewContent(false);

        if (mIsDesktopDialog) {
            setFinishOnTouchOutside(true);
            getWindow().addFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND);
            int scrimColor = ContextCompat.getColor(this, R.color.modal_dialog_scrim_color_lff);
            getWindow().setDimAmount(Color.alpha(scrimColor) / 255.0f);
            getWindow()
                    .setLayout(
                            WindowManager.LayoutParams.WRAP_CONTENT,
                            WindowManager.LayoutParams.WRAP_CONTENT);
        }
    }

    /**
     * @param modelChanged Whether this view update is due to a model change in background.
     */
    @Initializer
    private void updateViewContent(boolean modelChanged) {
        BookmarkItem bookmarkItem = assumeNonNull(mModel.getBookmarkById(mBookmarkId));
        // While the user is editing the bookmark, do not override user's input.
        if (!modelChanged) {
            assumeNonNull(mTitleEditText.getEditText()).setText(bookmarkItem.getTitle());
            assumeNonNull(mUrlEditText.getEditText()).setText(bookmarkItem.getUrl().getSpec());
        }
        mTitleEditText.setEnabled(bookmarkItem.isEditable());
        mUrlEditText.setEnabled(bookmarkItem.isUrlEditable());
        updateFolderPickerRow(assumeNonNull(mBookmarkUiPrefs).getBookmarkRowDisplayPref());
    }

    private void refresh() {
        // The save/delete click paths call finish() right after mutating the model, so skip the
        // lookup and view rebuild for a dialog that is already going away.
        if (isFinishing()) return;
        if (mModel.doesBookmarkExist(mBookmarkId)) {
            updateViewContent(/* modelChanged= */ true);
        } else {
            finish();
        }
    }

    @Override
    public boolean onCreateOptionsMenu(Menu menu) {
        if (!mIsDesktopDialog) {
            mDeleteButton =
                    menu.add(R.string.bookmark_toolbar_delete)
                            .setIcon(
                                    UiUtils.getTintedDrawable(
                                            this,
                                            R.drawable.ic_delete_24dp,
                                            R.color.default_icon_color_tint_list))
                            .setShowAsActionFlags(MenuItem.SHOW_AS_ACTION_IF_ROOM);
            return super.onCreateOptionsMenu(menu);
        }
        return false;
    }

    @Override
    public boolean onOptionsItemSelected(MenuItem item) {
        if (item == mDeleteButton) {
            recordOutcome(BookmarkEditOutcome.DELETED);
            mModel.deleteBookmark(mBookmarkId);
            finish();
            return true;
        } else if (item.getItemId() == android.R.id.home) {
            finish();
            return true;
        }
        return super.onOptionsItemSelected(item);
    }

    private void saveBookmark() {
        if (mModel.doesBookmarkExist(mBookmarkId)) {
            BookmarkItem bookmarkItem = assumeNonNull(mModel.getBookmarkById(mBookmarkId));
            final String originalTitle = bookmarkItem.getTitle();
            final GURL originalUrl = bookmarkItem.getUrl();
            final String title = mTitleEditText.getTrimmedText();
            final String url = mUrlEditText.getTrimmedText();

            if (!mTitleEditText.isEmpty() && !TextUtils.equals(title, originalTitle)) {
                mModel.setBookmarkTitle(mBookmarkId, title);
            }

            if (!mUrlEditText.isEmpty()
                    && bookmarkItem.isUrlEditable()
                    && !TextUtils.equals(url, originalUrl.getSpec())) {
                GURL fixedUrl = UrlFormatter.fixupUrl(url);
                if (fixedUrl.isValid() && !fixedUrl.equals(originalUrl)) {
                    mModel.setBookmarkUrl(mBookmarkId, fixedUrl);
                }
            }
        }
    }

    private void recordOutcome(@BookmarkEditOutcome int outcome) {
        if (mOutcomeRecorded) return;
        mOutcomeRecorded = true;
        BookmarkEditMetrics.recordOutcome(outcome, mIsFolder);
    }

    private boolean isBookmarkModified() {
        BookmarkItem item = mModel.getBookmarkById(mBookmarkId);
        if (item == null) return false;

        boolean titleChanged = !Objects.equals(mInitialTitle, mTitleEditText.getTrimmedText());
        boolean urlChanged =
                item.isUrlEditable() && !Objects.equals(mInitialUrl, mUrlEditText.getTrimmedText());
        boolean parentChanged = !Objects.equals(mInitialParentId, item.getParentId());

        return titleChanged || urlChanged || parentChanged;
    }

    @Override
    protected void onStop() {
        if (!mIsDesktopDialog) {
            if (isFinishing() && !mOutcomeRecorded) {
                recordOutcome(
                        isBookmarkModified()
                                ? BookmarkEditOutcome.SAVED
                                : BookmarkEditOutcome.DISMISSED);
            }
            // Not leaving the editor; skip while recreating (e.g. to switch presentation).
            if (!isChangingConfigurations()) {
                saveBookmark();
            }
        }

        super.onStop();
    }

    @Override
    protected void onDestroy() {
        // Not a user outcome; skip while recreating (e.g. to switch presentation).
        if (!mOutcomeRecorded && !isChangingConfigurations()) {
            recordOutcome(
                    mIsDesktopDialog
                            ? BookmarkEditOutcome.DISMISSED
                            : (isBookmarkModified()
                                    ? BookmarkEditOutcome.SAVED
                                    : BookmarkEditOutcome.DISMISSED));
        }
        mCallbackController.destroy();
        mModel.removeObserver(mBookmarkModelObserver);
        if (mBookmarkUiPrefs != null) {
            mBookmarkUiPrefs.removeObserver(mBookmarkUiPrefsObserver);
            mBookmarkUiPrefs.destroy();
            mBookmarkUiPrefs = null;
        }
        if (mBookmarkImageFetcher != null) {
            mBookmarkImageFetcher.destroy();
            mBookmarkImageFetcher = null;
        }
        if (mEdgeToEdgePadAdjuster != null) {
            mEdgeToEdgePadAdjuster.destroy();
        }
        super.onDestroy();
    }

    @VisibleForTesting
    BookmarkTextInputLayout getTitleEditText() {
        return mTitleEditText;
    }

    @VisibleForTesting
    BookmarkTextInputLayout getUrlEditText() {
        return mUrlEditText;
    }

    @VisibleForTesting
    @Nullable MenuItem getDeleteButton() {
        return mDeleteButton;
    }

    @VisibleForTesting
    @Nullable View getCloseButton() {
        return mCloseButton;
    }

    @VisibleForTesting
    @Nullable View getSaveButton() {
        return findViewById(R.id.save_button);
    }

    @VisibleForTesting
    @Nullable View getRemoveButton() {
        return findViewById(R.id.remove_button);
    }

    ScrollView getScrollViewForTesting() {
        return findViewById(R.id.scroll_view);
    }

    private void updateFolderPickerRow(@BookmarkRowDisplayPref int displayPref) {
        BookmarkItem bookmarkItem = assumeNonNull(mModel.getBookmarkById(mBookmarkId));
        mFolderSelectRowModel =
                mFolderSelectRowCoordinator.createBasePropertyModel(bookmarkItem.getParentId());

        mFolderSelectRowModel.set(
                ImprovedBookmarkRowProperties.END_IMAGE_RES, R.drawable.outline_chevron_right_24dp);
        mFolderSelectRowModel.set(
                ImprovedBookmarkRowProperties.END_IMAGE_VISIBILITY, ImageVisibility.DRAWABLE);
        mFolderSelectRowModel.set(
                ImprovedBookmarkRowProperties.ROW_CLICK_LISTENER,
                () -> {
                    BookmarkEditMetrics.recordFolderPickerOpened();
                    mFolderPickerActive = true;
                    setDialogContentVisible(false);
                    mBookmarkManagerOpener.startFolderPickerActivity(
                            /* context= */ this, mProfile, mBookmarkId);
                });

        mFolderSelectRow =
                ImprovedBookmarkRow.buildView(this, displayPref == BookmarkRowDisplayPref.VISUAL);
        // Remove the RecyclerView horizontal margin so the row container aligns with the text
        // input boxes.
        View container = mFolderSelectRow.findViewById(R.id.container);
        if (container != null
                && container.getLayoutParams() instanceof MarginLayoutParams marginParams) {
            marginParams.setMarginStart(0);
            marginParams.setMarginEnd(0);
            container.setLayoutParams(marginParams);
        }
        PropertyModelChangeProcessor.create(
                mFolderSelectRowModel, mFolderSelectRow, ImprovedBookmarkRowViewBinder::bind);

        mFolderPickerRowContainer.removeAllViews();
        mFolderPickerRowContainer.addView(mFolderSelectRow);
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (!mFolderPickerActive) {
            setDialogContentVisible(true);
        }
    }

    /**
     * Toggles the visibility of the dialog content view on desktop.
     *
     * <p>On desktop, {@link BookmarkEditActivity} and {@link BookmarkFolderPickerActivity} are
     * layered modal dialog activities. When opening the folder picker as a child dialog, we hide
     * the edit dialog content so that if both are dismissed together (via {@code
     * RESULT_DISMISS_ALL}), the edit dialog finishes without a brief visual flash.
     */
    private void setDialogContentVisible(boolean visible) {
        if (mIsDesktopDialog) {
            findViewById(android.R.id.content)
                    .setVisibility(visible ? View.VISIBLE : View.INVISIBLE);
            if (visible) {
                getWindow().setBackgroundDrawableResource(R.drawable.dialog_bg_no_shadow);
            } else {
                getWindow().setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
            }
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, @Nullable Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == FOLDER_PICKER_REQUEST_CODE) {
            mFolderPickerActive = false;
            if (resultCode == BookmarkFolderPickerActivity.RESULT_DISMISS_ALL) {
                finish();
                if (mIsDesktopDialog) {
                    overridePendingTransition(0, 0);
                }
            } else {
                setDialogContentVisible(true);
            }
        }
    }

    View getFolderSelectRowForTesting() {
        return mFolderSelectRow;
    }

    PropertyModel getFolderSelectRowPropertyModelForTesting() {
        return mFolderSelectRowModel;
    }

    @Override
    protected void onSaveInstanceState(Bundle outState) {
        super.onSaveInstanceState(outState);
        // Views aren't inflated if onProfileAvailable() exited early (e.g. missing bookmark).
        if (mTitleEditText == null) return;
        // Keep in-progress edits across recreation (e.g. to switch presentation). The inner
        // EditTexts have no IDs, so their text isn't saved automatically.
        outState.putString(
                STATE_TITLE, assumeNonNull(mTitleEditText.getEditText()).getText().toString());
        outState.putString(
                STATE_URL, assumeNonNull(mUrlEditText.getEditText()).getText().toString());
        outState.putString(STATE_INITIAL_TITLE, mInitialTitle);
        outState.putString(STATE_INITIAL_URL, mInitialUrl);
        if (mInitialParentId != null) {
            outState.putString(STATE_INITIAL_PARENT_ID, mInitialParentId.toString());
        }
        outState.putBoolean(STATE_FOLDER_PICKER_ACTIVE, mFolderPickerActive);
    }

    @Override
    protected void onRestoreInstanceState(Bundle savedInstanceState) {
        super.onRestoreInstanceState(savedInstanceState);
        String title = savedInstanceState.getString(STATE_TITLE);
        if (title != null) {
            assumeNonNull(mTitleEditText.getEditText()).setText(title);
        }
        String url = savedInstanceState.getString(STATE_URL);
        if (url != null) {
            assumeNonNull(mUrlEditText.getEditText()).setText(url);
        }
        // Keep the values from when the editor first opened; the model may already hold edits
        // (e.g. saved when the folder picker opened over the full-screen editor).
        if (savedInstanceState.containsKey(STATE_INITIAL_TITLE)) {
            mInitialTitle = savedInstanceState.getString(STATE_INITIAL_TITLE);
            mInitialUrl = savedInstanceState.getString(STATE_INITIAL_URL);
            String parentId = savedInstanceState.getString(STATE_INITIAL_PARENT_ID);
            mInitialParentId =
                    parentId == null ? null : BookmarkId.getBookmarkIdFromString(parentId);
        }
        // If the folder picker is still on top, keep the desktop dialog's content hidden under it.
        mFolderPickerActive = savedInstanceState.getBoolean(STATE_FOLDER_PICKER_ACTIVE);
        if (mFolderPickerActive) {
            setDialogContentVisible(/* visible= */ false);
        }
    }

    @Override
    public void onConfigurationChanged(Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        // Size changes don't relaunch this activity, so with the desktop dialog recreate it when a
        // fold/unfold crosses the tablet width to switch between the dialog and full-screen
        // presentation. Reads the live display width since smallestScreenWidthDp may be pinned.
        if (!isFinishing()
                && BookmarkUtils.isDesktopBookmarksDialogEnabled()
                && mIsTabletDisplay != BookmarkUtils.isCurrentDisplayTabletWidth(this)) {
            recreate();
        }
    }

    @Override
    protected void applyThemeOverlays() {
        super.applyThemeOverlays();
        mIsTabletDisplay = BookmarkUtils.isCurrentDisplayTabletWidth(this);
        mIsDesktopDialog = BookmarkUtils.shouldShowDesktopBookmarkDialog(this);
        if (mIsDesktopDialog) {
            applySingleThemeOverlay(R.style.ThemeOverlay_Chromium_DialogWhenLarge_ContentWrapping);
        }
    }

    @Override
    protected boolean shouldDrawEdgeToEdgeOnCreate() {
        // Floating modal dialogs should not draw edge-to-edge.
        return super.shouldDrawEdgeToEdgeOnCreate() && !BookmarkUtils.isBookmarkDialog(this);
    }

    @Override
    protected boolean wrapContentWithEdgeToEdgeLayout() {
        // Floating modal dialogs should not be wrapped edge-to-edge.
        return super.wrapContentWithEdgeToEdgeLayout() && !BookmarkUtils.isBookmarkDialog(this);
    }
}
