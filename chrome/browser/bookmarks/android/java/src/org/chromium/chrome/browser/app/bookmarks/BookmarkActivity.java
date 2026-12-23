// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.bookmarks;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.ComponentName;
import android.content.Intent;
import android.content.res.Configuration;
import android.text.TextUtils;
import android.view.KeyEvent;
import android.view.ViewGroup;

import androidx.annotation.ColorInt;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.IntentUtils;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.SnackbarActivity;
import org.chromium.chrome.browser.back_press.BackPressHelper;
import org.chromium.chrome.browser.back_press.BackPressHelper.OnKeyDownHandler;
import org.chromium.chrome.browser.bookmarks.BookmarkManagerCoordinator;
import org.chromium.chrome.browser.bookmarks.BookmarkManagerOpenerImpl;
import org.chromium.chrome.browser.bookmarks.BookmarkOpener;
import org.chromium.chrome.browser.bookmarks.BookmarkOpenerImpl;
import org.chromium.chrome.browser.bookmarks.BookmarkPage;
import org.chromium.chrome.browser.bookmarks.BookmarkUiPrefs;
import org.chromium.chrome.browser.bookmarks.BookmarkUtils;
import org.chromium.chrome.browser.bookmarks.R;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.price_tracking.PriceDropNotificationManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeControllerFactory;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncActivityLauncher;
import org.chromium.chrome.browser.url_constants.UrlConstantResolver;
import org.chromium.chrome.browser.url_constants.UrlConstantResolverFactory;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerFactory;
import org.chromium.components.browser_ui.device_lock.DeviceLockActivityLauncher;
import org.chromium.components.browser_ui.modaldialog.AppModalPresenter;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager.ScrimClient;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.edge_to_edge.EdgeToEdgeSystemBarColorHelper;
import org.chromium.ui.edge_to_edge.StatusBarColorUtils;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.util.ColorUtils;

/**
 * The activity that displays the native bookmark UI on the phone, and serves as the native Reading
 * List fallback on tablets when WebUI Bookmarks is enabled. It keeps a {@link
 * BookmarkManagerCoordinator} inside of it and creates a snackbar manager. On tablets without WebUI
 * Bookmarks, the native bookmark UI is shown inside of a tab (see {@link BookmarkPage}).
 */
@NullMarked
public class BookmarkActivity extends SnackbarActivity {
    public static final int EDIT_BOOKMARK_REQUEST_CODE = 14;
    public static final String INTENT_VISIT_BOOKMARK_ID = "BookmarkEditActivity.VisitBookmarkId";

    private @Nullable BookmarkManagerCoordinator mBookmarkManagerCoordinator;
    private @Nullable BookmarkOpener mBookmarkOpener;
    private @Nullable OnKeyDownHandler mOnKeyDownHandler;
    // Nullable after activity destruction.
    private @Nullable BookmarkUiPrefs mBookmarkUiPrefs;
    private @Nullable Profile mOriginalProfile;
    private boolean mIsIncognito;
    private boolean mIsTabletDisplay;
    private boolean mIsResumed;
    private boolean mPendingSwapToTab;

    @Override
    protected void onProfileAvailable(Profile profile) {
        super.onProfileAvailable(profile);
        setContentView(R.layout.bookmark_activity);
        mIsTabletDisplay = BookmarkUtils.isCurrentDisplayTabletWidth(this);
        mIsIncognito = profile.isOffTheRecord();
        mPendingSwapToTab = shouldSwapToTab(mIsTabletDisplay);

        @Nullable ComponentName parentComponent =
                IntentUtils.safeGetParcelableExtra(
                        getIntent(), BrowserIntentUtils.EXTRA_PARENT_COMPONENT);
        // Eagerly resolve the original profile: `profile` may be an OTR profile that gets
        // destroyed while this activity is still showing (e.g. last incognito tab closed),
        // zeroing its native pointer before the supplier is read.
        Profile originalProfile = profile.getOriginalProfile();
        mOriginalProfile = originalProfile;
        mBookmarkOpener =
                new BookmarkOpenerImpl(
                        () -> originalProfile,
                        /* context= */ this,
                        /* componentName= */ parentComponent,
                        /* multiInstanceManager= */ null,
                        /* currentTabSupplier= */ null);

        ScrimManager scrimManager =
                new ScrimManager(this, getContentView(), ScrimClient.BOOKMARK_ACTIVITY);
        scrimManager
                .getStatusBarColorSupplier()
                .addSyncObserverAndPostIfNonNull(this::applyScrimToStatusBar);

        ViewGroup sheetContainer = findViewById(R.id.sheet_container);
        BottomSheetController bottomSheetController =
                BottomSheetControllerFactory.createBottomSheetController(
                        () -> scrimManager,
                        getWindow(),
                        getWindowAndroid().getKeyboardDelegate(),
                        () -> sheetContainer,
                        this::getEdgeToEdgeInset,
                        /* desktopWindowStateManager= */ null,
                        getWindowAndroid().getInsetObserver(),
                        /* enableLargeFormFactorUi= */ ChromeFeatureList
                                .sBottomSheetOnDesktopWindowing
                                .isEnabled());

        PriceDropNotificationManager.Factory priceDropNotificationManagerFactory =
                ServiceLoaderUtil.maybeCreate(PriceDropNotificationManager.Factory.class);
        assert priceDropNotificationManagerFactory != null;
        SigninAndHistorySyncActivityLauncher signinAndHistorySyncActivityLauncher =
                ServiceLoaderUtil.maybeCreate(SigninAndHistorySyncActivityLauncher.class);
        assert signinAndHistorySyncActivityLauncher != null;
        DeviceLockActivityLauncher deviceLockActivityLauncher =
                ServiceLoaderUtil.maybeCreate(DeviceLockActivityLauncher.class);
        assert deviceLockActivityLauncher != null;

        mBookmarkUiPrefs = new BookmarkUiPrefs(UserPrefs.get(originalProfile));
        mBookmarkManagerCoordinator =
                new BookmarkManagerCoordinator(
                        getWindowAndroid(),
                        this,
                        /* isDialogUi= */ true,
                        getSnackbarManager(),
                        () -> bottomSheetController,
                        getActivityResultTracker(),
                        profile,
                        mBookmarkUiPrefs,
                        mBookmarkOpener,
                        new BookmarkManagerOpenerImpl(),
                        priceDropNotificationManagerFactory.create(originalProfile),
                        /* edgeToEdgePadAdjusterGenerator= */ view ->
                                EdgeToEdgeControllerFactory.createForViewAndObserveSupplier(
                                        view, getEdgeToEdgeSupplier()),
                        /* backPressManager= */ null,
                        signinAndHistorySyncActivityLauncher,
                        deviceLockActivityLauncher);
        String url = getIntent().getDataString();
        UrlConstantResolver resolver = UrlConstantResolverFactory.getForProfile(profile);
        if (TextUtils.isEmpty(url)) url = resolver.getBookmarksPageUrl();
        mBookmarkManagerCoordinator.updateForUrl(url);

        // The Bookmark view should be the lowest in the content view so the other overlays can be
        // shown on top (e.g. bottom sheet container).
        getContentView().addView(mBookmarkManagerCoordinator.getView(), 0);
        mOnKeyDownHandler =
                BackPressHelper.create(
                        this, getOnBackPressedDispatcher(), mBookmarkManagerCoordinator);
        maybeSwapToTab();
    }

    @Override
    public boolean onKeyDown(int keyCode, KeyEvent event) {
        if (mOnKeyDownHandler != null && mOnKeyDownHandler.onKeyDown(keyCode, event)) {
            return true;
        }

        return super.onKeyDown(keyCode, event);
    }

    @Override
    public void onConfigurationChanged(Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        if (mOriginalProfile == null) return;
        // Size changes don't relaunch this activity. When an unfold crosses the tablet width, move
        // the manager into a tab, which is how tablets host it. Folding back is a no-op since a
        // phone-width bookmarks tab is supported. Reads the live width as smallestScreenWidthDp
        // may be pinned.
        boolean isTabletDisplay = BookmarkUtils.isCurrentDisplayTabletWidth(this);
        if (isTabletDisplay == mIsTabletDisplay) return;
        mIsTabletDisplay = isTabletDisplay;
        mPendingSwapToTab = shouldSwapToTab(isTabletDisplay);
        maybeSwapToTab();
    }

    // TODO(crbug.com/573205576): Confirm tablet/desktop Reading List presentation and
    // up-navigation behavior with UX before launch.
    /**
     * Returns whether {@link BookmarkActivity} should swap itself into a tab for the current
     * display width. When WebUI Bookmarks is enabled, {@link BookmarkActivity} is only used as a
     * native fallback for Reading List, so do not swap to a tab since {@code NativePage} disables
     * native {@link BookmarkPage} tabs.
     */
    @VisibleForTesting
    public static boolean shouldSwapToTab(boolean isTabletDisplay) {
        return isTabletDisplay
                && BookmarkUtils.isDesktopBookmarksLayoutEnabled()
                && !BookmarkManagerOpenerImpl.isWebUiBookmarksEnabled();
    }

    @Override
    protected void onPostResume() {
        super.onPostResume();
        mIsResumed = true;
        maybeSwapToTab();
    }

    @Override
    protected void onPause() {
        mIsResumed = false;
        super.onPause();
    }

    private void maybeSwapToTab() {
        // Wait until this activity is on top so bookmark dialogs above it aren't orphaned.
        if (!mPendingSwapToTab || !mIsResumed || isFinishing() || mOriginalProfile == null) return;
        mPendingSwapToTab = false;
        int parentTabId =
                IntentUtils.safeGetIntExtra(
                        getIntent(), BrowserIntentUtils.EXTRA_PARENT_TAB_ID, Tab.INVALID_TAB_ID);
        @Nullable ComponentName parentComponent =
                IntentUtils.safeGetParcelableExtra(
                        getIntent(), BrowserIntentUtils.EXTRA_PARENT_COMPONENT);
        Profile profile =
                mIsIncognito && mOriginalProfile.hasPrimaryOtrProfile()
                        ? assumeNonNull(
                                mOriginalProfile.getPrimaryOtrProfile(/* createIfNeeded= */ false))
                        : mOriginalProfile;
        new BookmarkManagerOpenerImpl()
                .showBookmarkManagerInTab(this, profile, parentTabId, parentComponent);
        finish();
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();

        if (mBookmarkManagerCoordinator != null) {
            mBookmarkManagerCoordinator.onDestroyed();
        }

        if (mBookmarkOpener != null) {
            mBookmarkOpener = null;
        }

        if (mBookmarkUiPrefs != null) {
            mBookmarkUiPrefs.destroy();
            mBookmarkUiPrefs = null;
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, @Nullable Intent data) {
        super.onActivityResult(requestCode, resultCode, data);

        if (requestCode == EDIT_BOOKMARK_REQUEST_CODE && resultCode == RESULT_OK) {
            assumeNonNull(data);
            BookmarkId bookmarkId =
                    BookmarkId.getBookmarkIdFromString(
                            data.getStringExtra(INTENT_VISIT_BOOKMARK_ID));
            assumeNonNull(mBookmarkManagerCoordinator).openBookmark(bookmarkId);
        }
    }

    @Override
    protected ModalDialogManager createModalDialogManager() {
        return new ModalDialogManager(new AppModalPresenter(this), ModalDialogType.APP);
    }

    /** Returns the {@link BookmarkManagerCoordinator} for testing purposes. */
    public @Nullable BookmarkManagerCoordinator getManagerForTesting() {
        return mBookmarkManagerCoordinator;
    }

    /** Returns the {@link KeyboardVisibilityDelegate} for testing purposes. */
    @VisibleForTesting
    KeyboardVisibilityDelegate getKeyboardDelegateForTesting() {
        return getWindowAndroid().getKeyboardDelegate();
    }

    private void applyScrimToStatusBar(@ColorInt int scrimColor) {
        @ColorInt int baseColor = SemanticColorUtils.getDefaultBgColor(this);
        @ColorInt int finalColor = ColorUtils.overlayColor(baseColor, scrimColor);
        EdgeToEdgeSystemBarColorHelper edgeToEdgeSystemBarColorHelper =
                (getEdgeToEdgeManager() != null)
                        ? getEdgeToEdgeManager().getEdgeToEdgeSystemBarColorHelper()
                        : null;
        StatusBarColorUtils.setStatusBarColor(edgeToEdgeSystemBarColorHelper, this, finalColor);
    }

    private int getEdgeToEdgeInset() {
        EdgeToEdgeController edgeToEdgeController = getEdgeToEdgeSupplier().get();
        return edgeToEdgeController == null ? 0 : edgeToEdgeController.getBottomInset();
    }
}
