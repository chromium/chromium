// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.pm.ResolveInfo;
import android.graphics.Rect;
import android.os.Handler;
import android.text.TextUtils;
import android.view.ActionMode;
import android.view.Menu;
import android.view.MenuItem;
import android.view.View;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.Callback;
import org.chromium.base.PackageManagerUtils;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsUtils;
import org.chromium.chrome.browser.enterprise.util.DataProtectionBridge;
import org.chromium.chrome.browser.firstrun.FirstRunStatus;
import org.chromium.chrome.browser.locale.LocaleManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.readaloud.ReadAloudController;
import org.chromium.chrome.browser.selection.ChromeSelectionDropdownMenuDelegate;
import org.chromium.chrome.browser.selection.GlicSelectionMenuTracker;
import org.chromium.chrome.browser.share.ChromeShareExtras;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.share.ShareDelegate.ShareOrigin;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabUtils;
import org.chromium.chrome.browser.tab.TabWebContentsObserver;
import org.chromium.chrome.browser.user_education.IphCommandBuilder;
import org.chromium.chrome.browser.user_education.UserEducationHelper;
import org.chromium.components.browser_ui.share.ShareParams;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.selection.ActionModeCallback;
import org.chromium.content_public.browser.selection.ActionModeCallbackHelper;
import org.chromium.content_public.browser.selection.SelectionMenuItem;
import org.chromium.content_public.browser.selection.SelectionPopupController;
import org.chromium.ui.base.ViewUtils;
import org.chromium.url.GURL;

import java.util.HashSet;
import java.util.List;
import java.util.Set;
import java.util.function.Supplier;

/** A class that handles selection action mode for the active {@link Tab}. */
@NullMarked
public class ChromeActionModeHandler {
    /** Observes the active WebContents being initialized into a Tab. */
    private final Callback<WebContents> mInitWebContentsObserver;

    private final ActivityTabProvider.ActivityTabTabObserver mActivityTabObserver;

    private @Nullable Tab mActiveTab;

    /**
     * @param activityTabProvider {@link ActivityTabProvider} instance.
     * @param showWebSearch Whether 'Web Search' option will be shown.
     * @param searchCallback Callback to run when search action is selected in the action mode.
     * @param shareDelegateSupplier The {@link Supplier} of the {@link ShareDelegate} that will be
     *     notified when a share action is performed.
     * @param controlsState Provides browser controls visibility state.
     * @param readAloudControllerSupplier Supplies {@link ReadAloudController}.
     */
    public ChromeActionModeHandler(
            ActivityTabProvider activityTabProvider,
            Callback<String> searchCallback,
            boolean showWebSearch,
            Supplier<@Nullable ShareDelegate> shareDelegateSupplier,
            BrowserControlsStateProvider controlsState,
            Supplier<@Nullable ReadAloudController> readAloudControllerSupplier) {
        mInitWebContentsObserver =
                (webContents) -> {
                    Tab tab = assertNonNull(mActiveTab);
                    Supplier<@Nullable Profile> profileSupplier =
                            () -> !tab.isDestroyed() ? tab.getProfile() : null;
                    SelectionPopupController spc =
                            SelectionPopupController.fromWebContents(webContents);
                    spc.setActionModeCallback(
                            new ChromeActionModeCallback(
                                    tab,
                                    webContents,
                                    searchCallback,
                                    showWebSearch,
                                    shareDelegateSupplier,
                                    controlsState,
                                    readAloudControllerSupplier,
                                    new GlicSelectionMenuTracker(profileSupplier)));
                    spc.setDropdownMenuDelegate(
                            new ChromeSelectionDropdownMenuDelegate(
                                    tab.getContext(),
                                    new GlicSelectionMenuTracker(profileSupplier)));
                };

        mActivityTabObserver =
                new ActivityTabProvider.ActivityTabTabObserver(activityTabProvider) {
                    @Override
                    public void onObservingDifferentTab(@Nullable Tab tab) {
                        // ActivityTabProvider passes null for a non-interactive tab, such as when
                        // entering the TabSwitcher. Keep using the most recently selected tab.
                        if (tab == null || tab == mActiveTab) return;
                        if (mActiveTab != null && !mActiveTab.isDestroyed()) {
                            TabWebContentsObserver.from(mActiveTab)
                                    .removeInitWebContentsObserver(mInitWebContentsObserver);
                        }
                        mActiveTab = tab;
                        TabWebContentsObserver.from(tab)
                                .addInitWebContentsObserver(mInitWebContentsObserver);
                    }

                    @Override
                    public void onPageLoadStarted(Tab tab, GURL url) {
                        SelectionPopupController.fromWebContents(
                                        assertNonNull(tab.getWebContents()))
                                .clearSelection();
                    }

                    @Override
                    public void onContentChanged(Tab tab) {
                        SelectionPopupController.fromWebContents(
                                        assertNonNull(tab.getWebContents()))
                                .clearSelection();
                    }
                };
    }

    /** Stops observing the activity tab and releases callbacks registered on the active tab. */
    public void destroy() {
        mActivityTabObserver.destroy();
        if (mActiveTab != null && !mActiveTab.isDestroyed()) {
            TabWebContentsObserver.from(mActiveTab)
                    .removeInitWebContentsObserver(mInitWebContentsObserver);
        }
        mActiveTab = null;
    }

    @VisibleForTesting
    static class ChromeActionModeCallback extends ActionModeCallback {
        /**
         * Android Intent size limitations prevent sending over a megabyte of data. Limit query
         * lengths to 100kB because other things may be added to the Intent.
         */
        private static final int MAX_SHARE_QUERY_LENGTH_CHARS = 100000;

        // Default Android floating toolbar dimensions (core/res/res/values/dimens.xml):
        // floating_toolbar_height (48dp) and floating_toolbar_vertical_margin (8dp).
        // LocalFloatingToolbarPopup requires mLineHeight + 2 * mMarginVertical (64dp) to place
        // the toolbar above or below the content rect without falling back to the viewport top.
        private static final float DEFAULT_FLOATING_TOOLBAR_HEIGHT_DP = 48f;
        private static final float DEFAULT_FLOATING_TOOLBAR_VERTICAL_MARGIN_DP = 8f;

        private final Tab mTab;
        private final ActionModeCallbackHelper mHelper;
        private final Callback<String> mSearchCallback;
        private final boolean mShowWebSearch;
        private final Supplier<@Nullable ShareDelegate> mShareDelegateSupplier;
        private final Supplier<@Nullable ReadAloudController> mReadAloudControllerSupplier;
        private final BrowserControlsStateProvider mControlsState;
        private final GlicSelectionMenuTracker mGlicSelectionMenuTracker;
        private final Rect mVisibleDisplayFrame = new Rect();
        private final int[] mViewLocation = new int[2];

        ChromeActionModeCallback(
                Tab tab,
                WebContents webContents,
                Callback<String> searchCallback,
                boolean showWebSearch,
                Supplier<@Nullable ShareDelegate> shareDelegateSupplier,
                BrowserControlsStateProvider controlsState,
                Supplier<@Nullable ReadAloudController> readAloudControllerSupplier,
                GlicSelectionMenuTracker glicSelectionMenuTracker) {
            mTab = tab;
            mHelper = getActionModeCallbackHelper(webContents);
            mShowWebSearch = showWebSearch;
            mSearchCallback = searchCallback;
            mShareDelegateSupplier = shareDelegateSupplier;
            mControlsState = controlsState;
            mReadAloudControllerSupplier = readAloudControllerSupplier;
            mGlicSelectionMenuTracker = glicSelectionMenuTracker;
        }

        @VisibleForTesting
        protected ActionModeCallbackHelper getActionModeCallbackHelper(WebContents webContents) {
            return SelectionPopupController.fromWebContents(webContents)
                    .getActionModeCallbackHelper();
        }

        @Override
        public boolean onCreateActionMode(ActionMode mode, Menu menu) {
            int allowedActionModes =
                    ActionModeCallbackHelper.MENU_ITEM_PROCESS_TEXT
                            | ActionModeCallbackHelper.MENU_ITEM_SHARE;
            // Disable options that expose additional Chrome functionality prior to the FRE being
            // completed (i.e. creation of a new tab).
            if (FirstRunStatus.getFirstRunFlowComplete()
                    && mShowWebSearch
                    && DataProtectionBridge.isSearchWithAllowed(mTab.getWebContents())) {
                allowedActionModes |= ActionModeCallbackHelper.MENU_ITEM_WEB_SEARCH;
            }
            mHelper.setAllowedMenuItems(allowedActionModes);

            mHelper.onCreateActionMode(mode, menu);
            return true;
        }

        @Override
        public boolean onPrepareActionMode(ActionMode mode, Menu menu) {
            recordUserAction();
            boolean res = mHelper.onPrepareActionMode(mode, menu);
            mGlicSelectionMenuTracker.onFloatingMenuPrepared(menu);
            Set<String> browsers = getPackageNames(PackageManagerUtils.queryAllWebBrowsersInfo());
            Set<String> launchers = getPackageNames(PackageManagerUtils.queryAllLaunchersInfo());
            for (int i = 0; i < menu.size(); i++) {
                MenuItem item = menu.getItem(i);
                if (item.getGroupId() != R.id.select_action_menu_text_processing_items
                        || item.getIntent() == null
                        || item.getIntent().getComponent() == null) {
                    continue;
                }
                String packageName = item.getIntent().getComponent().getPackageName();
                // Exclude actions from browsers and system launchers. https://crbug.com/41393094
                if (browsers.contains(packageName) || launchers.contains(packageName)) {
                    item.setVisible(false);
                }
            }
            if (menu.findItem(R.id.select_action_menu_share) != null
                    && mode.getType() == ActionMode.TYPE_FLOATING) {
                showShareIph();
            }
            return res;
        }

        private void showShareIph() {
            View view = mTab.getView();
            assumeNonNull(view);
            int padding =
                    view.getResources()
                            .getDimensionPixelSize(R.dimen.iph_shared_highlighting_padding_top);
            Rect anchorRect = new Rect(view.getWidth() / 2, padding, view.getWidth() / 2, padding);
            UserEducationHelper userEducationHelper =
                    new UserEducationHelper(
                            assertNonNull(TabUtils.getActivity(mTab)),
                            mTab.getProfile(),
                            new Handler());
            userEducationHelper.requestShowIph(
                    new IphCommandBuilder(
                                    view.getResources(),
                                    FeatureConstants.SHARED_HIGHLIGHTING_BUILDER_FEATURE,
                                    R.string.iph_shared_highlighting_builder,
                                    R.string.iph_shared_highlighting_builder)
                            .setAnchorRect(anchorRect)
                            .setAnchorView(view)
                            .setRemoveArrow(true)
                            .build());
        }

        @Override
        public boolean onActionItemClicked(ActionMode mode, MenuItem item) {
            if (!mHelper.isActionModeValid()) return true;

            mGlicSelectionMenuTracker.onFloatingItemClicked(item.getItemId());

            ReadAloudController readAloud = mReadAloudControllerSupplier.get();
            if (readAloud != null) {
                readAloud.maybePauseForOutgoingIntent(item.getIntent());
            }

            return handleItemClick(item.getItemId()) || mHelper.onActionItemClicked(mode, item);
        }

        @Override
        public boolean onDropdownItemClicked(SelectionMenuItem item, boolean closeMenu) {
            boolean res =
                    handleItemClick(item.id) || mHelper.onDropdownItemClicked(item, closeMenu);
            if (closeMenu) mHelper.dismissMenu();
            return res;
        }

        private boolean handleItemClick(int id) {
            if (id == R.id.select_action_menu_web_search) {
                final String selectedText = mHelper.getSelectedText();
                Callback<Boolean> callback =
                        result -> {
                            if (result != null && result) search(selectedText);
                        };
                LocaleManager.getInstance()
                        .showSearchEnginePromoIfNeeded(
                                assertNonNull(TabUtils.getActivity(mTab)),
                                mTab.getProfile().getOriginalProfile(),
                                callback);
                mHelper.dismissMenu();
                return true;
            } else if (mShareDelegateSupplier.get() != null
                    && id == R.id.select_action_menu_share) {
                RecordUserAction.record(SelectionPopupController.UMA_MOBILE_ACTION_MODE_SHARE);
                mHelper.dismissMenu();
                mShareDelegateSupplier
                        .get()
                        .share(
                                new ShareParams.Builder(
                                                assertNonNull(mTab.getWindowAndroid()),
                                                /* title= */ "",
                                                /* url= */ "")
                                        .setText(sanitizeTextForShare(mHelper.getSelectedText()))
                                        .build(),
                                new ChromeShareExtras.Builder()
                                        .setSaveLastUsed(true)
                                        .setRenderFrameHost(mHelper.getRenderFrameHost())
                                        .setDetailedContentType(
                                                ChromeShareExtras.DetailedContentType
                                                        .HIGHLIGHTED_TEXT)
                                        .build(),
                                ShareOrigin.MOBILE_ACTION_MODE);
                return true;
            }
            return false;
        }

        @Override
        public void onDestroyActionMode(ActionMode mode) {
            mHelper.onDestroyActionMode();
            mGlicSelectionMenuTracker.onFloatingMenuDestroyed(mHelper::isActionModeValid);
        }

        @Override
        public void onGetContentRect(ActionMode mode, View view, Rect outRect) {
            mHelper.onGetContentRect(mode, view, outRect);
            if (mControlsState == null || view.getHeight() <= 0) return;

            int visibleTopControlsHeight =
                    mControlsState.getTopControlHiddenRatio() < 1.f
                            ? (int) Math.max(0, mControlsState.getTopVisibleContentOffset())
                            : 0;
            int visibleBottomControlsHeight =
                    mControlsState.getBottomControlHiddenRatio() < 1.f
                            ? Math.max(
                                    0, BrowserControlsUtils.getBottomContentOffset(mControlsState))
                            : 0;

            if (visibleTopControlsHeight == 0 && visibleBottomControlsHeight == 0) {
                return;
            }

            int viewHeight = view.getHeight();
            if (outRect.bottom < 0 || outRect.top > viewHeight) {
                return;
            }

            int lineHeight =
                    ViewUtils.dpToPx(view.getContext(), DEFAULT_FLOATING_TOOLBAR_HEIGHT_DP);
            int marginVertical =
                    ViewUtils.dpToPx(
                            view.getContext(), DEFAULT_FLOATING_TOOLBAR_VERTICAL_MARGIN_DP);
            // Matches LocalFloatingToolbarPopup's toolbarHeightWithVerticalMargin.
            int toolbarHeight = lineHeight + 2 * marginVertical;
            // Upper bound of LocalFloatingToolbarPopup's minimumOverflowHeightWithMargin
            // (MIN_OVERFLOW_SIZE = 2 items + overflow button + 0.5 line scroll hint + 2 * margin).
            int maxMinOverflowHeight =
                    3 * lineHeight + (int) (lineHeight * 0.5f) + 2 * marginVertical;

            // Measure available space against the window's visible display frame (excluding system
            // bars and IME), matching LocalFloatingToolbarPopup#refreshViewPort.
            mVisibleDisplayFrame.setEmpty();
            view.getWindowVisibleDisplayFrame(mVisibleDisplayFrame);
            mViewLocation[0] = 0;
            mViewLocation[1] = 0;
            view.getLocationOnScreen(mViewLocation);
            int viewportTop =
                    mVisibleDisplayFrame.isEmpty()
                            ? 0
                            : mVisibleDisplayFrame.top - mViewLocation[1];
            int viewportBottom =
                    mVisibleDisplayFrame.isEmpty()
                            ? viewHeight
                            : mVisibleDisplayFrame.bottom - mViewLocation[1];

            int bottomControlsTop = Math.max(0, viewHeight - visibleBottomControlsHeight);
            int bottomBound = Math.min(viewportBottom, bottomControlsTop);
            int maxBottom = bottomBound - toolbarHeight;

            if (visibleBottomControlsHeight > 0 && outRect.top > bottomControlsTop) {
                // Selection starts within bottom controls; clamp top to their upper edge so
                // placing above the selection does not overlap the bottom controls.
                outRect.top = bottomControlsTop;
            }

            int topControlsAnchor = Math.max(visibleTopControlsHeight, viewportTop);
            if (visibleTopControlsHeight > 0 && outRect.top < topControlsAnchor + toolbarHeight) {
                // Insufficient space between selection and top controls; prevent action mode
                // from placing above by setting top to 0.
                outRect.top = 0;
                if (outRect.bottom > maxBottom || outRect.bottom < topControlsAnchor) {
                    // Not enough space below the selection (or selection ends under top controls);
                    // anchor bottom to the visible top controls edge so the toolbar appears
                    // immediately below them.
                    outRect.bottom = topControlsAnchor;
                }
            } else if (visibleTopControlsHeight > 0
                    && outRect.bottom > maxBottom
                    && outRect.top - viewportTop < maxMinOverflowHeight
                    && viewportBottom - outRect.top + toolbarHeight < maxMinOverflowHeight) {
                // In a short viewport (e.g. landscape or IME visible) with an overflowing menu,
                // neither placing above nor below satisfies the framework's overflow height
                // thresholds, which would cause it to fall back to viewport top (over top
                // controls). Anchor directly below the top controls instead.
                outRect.top = 0;
                outRect.bottom = topControlsAnchor;
            } else if (visibleBottomControlsHeight > 0 && outRect.bottom > maxBottom) {
                // Insufficient space between selection and bottom controls; report no free space
                // below so the framework places the toolbar above the selection (or at the top of
                // the viewport when top controls are hidden).
                outRect.bottom = Math.max(outRect.bottom, Math.max(viewHeight, viewportBottom));
            }
        }

        private Set<String> getPackageNames(List<ResolveInfo> list) {
            Set<String> set = new HashSet<>();
            for (var info : list) {
                set.add(info.activityInfo.packageName);
            }
            return set;
        }

        private void search(String searchText) {
            RecordUserAction.record("MobileActionMode.WebSearch");
            mSearchCallback.onResult(searchText);
        }

        private void recordUserAction() {
            RecordUserAction.record("MobileActionBarShown.Floating");
        }

        private static String sanitizeTextForShare(String text) {
            if (TextUtils.isEmpty(text) || text.length() < MAX_SHARE_QUERY_LENGTH_CHARS) {
                return text;
            }
            return text.substring(0, MAX_SHARE_QUERY_LENGTH_CHARS) + "…";
        }
    }
}
