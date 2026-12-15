// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import android.app.Activity;
import android.content.ComponentName;
import android.content.Intent;
import android.content.IntentFilter;
import android.graphics.Rect;
import android.view.ActionMode;
import android.view.Menu;
import android.view.MenuItem;
import android.view.View;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.fakes.RoboMenu;
import org.robolectric.shadows.ShadowPackageManager;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.enterprise.util.DataProtectionBridge;
import org.chromium.chrome.browser.firstrun.FirstRunStatus;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.locale.LocaleManager;
import org.chromium.chrome.browser.locale.LocaleManagerDelegate;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.readaloud.ReadAloudController;
import org.chromium.chrome.browser.selection.GlicSelectionMenuTracker;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.share.ShareDelegate.ShareOrigin;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.content.R;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.selection.ActionModeCallbackHelper;
import org.chromium.content_public.browser.selection.SelectionMenuItem;
import org.chromium.ui.base.WindowAndroid;

import java.lang.ref.WeakReference;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Random;
import java.util.function.BooleanSupplier;

/** Unit tests for the {@link ChromeActionModeHandler}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ChromeActionModeHandlerUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Tab mTab;
    @Mock private ActionModeCallbackHelper mActionModeCallbackHelper;
    @Mock private ActionMode mActionMode;
    @Mock private Menu mMenu;
    @Mock private ShareDelegate mShareDelegate;
    @Mock private ReadAloudController mReadAloudController;
    @Mock private BrowserControlsStateProvider mControlsState;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private WebContents mWebContents;
    @Mock private WeakReference<Activity> mWeakActivityRef;
    @Mock private DataProtectionBridge.Natives mDataProtectionBridgeJniMock;
    @Mock private GlicSelectionMenuTracker mGlicSelectionMenuTracker;
    @Mock private Profile mProfile;
    @Mock private Profile mOriginalProfile;

    private class TestChromeActionModeCallback
            extends ChromeActionModeHandler.ChromeActionModeCallback {
        TestChromeActionModeCallback(
                Tab tab,
                ActionModeCallbackHelper helper,
                GlicSelectionMenuTracker glicSelectionMenuTracker) {
            super(
                    tab,
                    null,
                    urlParams -> {},
                    true,
                    () -> mShareDelegate,
                    mControlsState,
                    () -> mReadAloudController,
                    glicSelectionMenuTracker);
        }

        @Override
        public ActionModeCallbackHelper getActionModeCallbackHelper(WebContents webContents) {
            return mActionModeCallbackHelper;
        }
    }

    private TestChromeActionModeCallback mActionModeCallback;

    @Before
    public void setUp() {
        DataProtectionBridge.setInstanceForTesting(mDataProtectionBridgeJniMock);

        mActionModeCallback =
                Mockito.spy(
                        new TestChromeActionModeCallback(
                                mTab, mActionModeCallbackHelper, mGlicSelectionMenuTracker));
    }

    @After
    public void tearDown() {
        DataProtectionBridge.setInstanceForTesting(null);
        FirstRunStatus.setFirstRunFlowComplete(false);
    }

    @Test
    public void testDestroyRemovesActivityTabObserver() {
        ActivityTabProvider activityTabProvider = new ActivityTabProvider();
        ChromeActionModeHandler handler =
                new ChromeActionModeHandler(
                        activityTabProvider,
                        (query) -> {},
                        /* showWebSearch= */ true,
                        () -> mShareDelegate,
                        mControlsState,
                        () -> mReadAloudController);

        assertTrue(activityTabProvider.asObservable().hasObservers());

        handler.destroy();

        assertFalse(activityTabProvider.asObservable().hasObservers());
    }

    @Test
    public void testOptionsBeforeFre() {
        FirstRunStatus.setFirstRunFlowComplete(false);

        mActionModeCallback.onCreateActionMode(mActionMode, mMenu);

        Mockito.verify(mActionModeCallbackHelper)
                .setAllowedMenuItems(
                        ActionModeCallbackHelper.MENU_ITEM_PROCESS_TEXT
                                | ActionModeCallbackHelper.MENU_ITEM_SHARE);
    }

    @Test
    @Features.DisableFeatures(ChromeFeatureList.DATA_CONTROLS_SEARCH_WITH)
    public void testOptionsAfterFre() {
        FirstRunStatus.setFirstRunFlowComplete(true);
        Mockito.when(mTab.getWebContents()).thenReturn(mWebContents);

        mActionModeCallback.onCreateActionMode(mActionMode, mMenu);

        Mockito.verify(mActionModeCallbackHelper)
                .setAllowedMenuItems(
                        ActionModeCallbackHelper.MENU_ITEM_PROCESS_TEXT
                                | ActionModeCallbackHelper.MENU_ITEM_SHARE
                                | ActionModeCallbackHelper.MENU_ITEM_WEB_SEARCH);
    }

    @Test
    @Features.EnableFeatures(ChromeFeatureList.DATA_CONTROLS_SEARCH_WITH)
    public void testOptionsAfterFre_SearchBlocked() {
        FirstRunStatus.setFirstRunFlowComplete(true);
        Mockito.when(mTab.getWebContents()).thenReturn(mWebContents);
        Mockito.when(mDataProtectionBridgeJniMock.isSearchWithAllowed(any())).thenReturn(false);

        mActionModeCallback.onCreateActionMode(mActionMode, mMenu);

        Mockito.verify(mActionModeCallbackHelper)
                .setAllowedMenuItems(
                        ActionModeCallbackHelper.MENU_ITEM_PROCESS_TEXT
                                | ActionModeCallbackHelper.MENU_ITEM_SHARE);
    }

    @Test
    public void testShareTriggersSearchPromo() {
        FirstRunStatus.setFirstRunFlowComplete(true);

        Activity activity = Robolectric.buildActivity(Activity.class).get();
        Mockito.when(mTab.getWebContents()).thenReturn(mWebContents);
        Mockito.when(mTab.getProfile()).thenReturn(mProfile);
        Mockito.when(mProfile.getOriginalProfile()).thenReturn(mOriginalProfile);
        Mockito.when(mWebContents.isDestroyed()).thenReturn(false);
        Mockito.when(mWebContents.getTopLevelNativeWindow()).thenReturn(mWindowAndroid);
        Mockito.when(mWindowAndroid.getActivity()).thenReturn(mWeakActivityRef);
        Mockito.when(mWeakActivityRef.get()).thenReturn(activity);
        Mockito.when(mActionModeCallbackHelper.isActionModeValid()).thenReturn(true);
        Mockito.when(mActionModeCallbackHelper.getSelectedText()).thenReturn("OhHai");

        LocaleManagerDelegate delegate =
                Mockito.spy(
                        new LocaleManagerDelegate() {
                            @Override
                            public void showSearchEnginePromoIfNeeded(
                                    Activity activity,
                                    Profile profile,
                                    @Nullable Callback<Boolean> onSearchEngineFinalized) {
                                if (onSearchEngineFinalized != null) {
                                    onSearchEngineFinalized.onResult(true);
                                }
                            }
                        });

        LocaleManager.getInstance().setDelegateForTest(delegate);

        MenuItem shareItem = Mockito.mock(MenuItem.class);
        Mockito.when(shareItem.getItemId()).thenReturn(R.id.select_action_menu_web_search);
        mActionModeCallback.onActionItemClicked(mActionMode, shareItem);

        Mockito.verify(delegate)
                .showSearchEnginePromoIfNeeded(Mockito.any(), eq(mOriginalProfile), Mockito.any());
    }

    @Test
    public void testSelectActionMenuTextProcessingMenus() {
        ShadowPackageManager packageManager =
                Shadows.shadowOf(RuntimeEnvironment.getApplication().getPackageManager());
        List<String> browserPackageNames = new ArrayList<>();
        List<String> launcherPackageNames = new ArrayList<>();
        List<String> otherPackageNames = new ArrayList<>();
        for (int i = 0; i < 5; i++) {
            browserPackageNames.add("foo " + i);
            launcherPackageNames.add("bar " + i);
            otherPackageNames.add("baz " + i);
        }

        // Install web browsers. The browser query uses MATCH_DEFAULT_ONLY, so the filter needs
        // CATEGORY_DEFAULT.
        IntentFilter browserFilter = new IntentFilter(Intent.ACTION_VIEW);
        browserFilter.addCategory(Intent.CATEGORY_BROWSABLE);
        browserFilter.addCategory(Intent.CATEGORY_DEFAULT);
        browserFilter.addDataScheme("http");
        for (String packageName : browserPackageNames) {
            addActivityWithIntentFilter(packageManager, packageName, browserFilter);
        }

        // Install home launchers.
        IntentFilter launcherFilter = new IntentFilter(Intent.ACTION_MAIN);
        launcherFilter.addCategory(Intent.CATEGORY_HOME);
        launcherFilter.addCategory(Intent.CATEGORY_DEFAULT);
        for (String packageName : launcherPackageNames) {
            addActivityWithIntentFilter(packageManager, packageName, launcherFilter);
        }

        RoboMenu menu = new RoboMenu(RuntimeEnvironment.getApplication());

        List<String> allNames = new ArrayList<>();
        allNames.addAll(browserPackageNames);
        allNames.addAll(launcherPackageNames);
        allNames.addAll(otherPackageNames);
        // Shuffle the list to get it closer to the reality.
        Collections.shuffle(allNames, new Random(42));
        for (int i = 0; i < allNames.size(); i++) {
            addMenuItem(menu, i, allNames.get(i));
        }

        mActionModeCallback.onPrepareActionMode(mActionMode, menu);

        // Verify that some menu items have been made invisible.
        for (int i = 0; i < menu.size(); i++) {
            MenuItem item = menu.getItem(i);
            if (item.getIntent() == null || item.getIntent().getComponent() == null) continue;
            String packageName = item.getIntent().getComponent().getPackageName();
            if (browserPackageNames.contains(packageName)
                    || launcherPackageNames.contains(packageName)) {
                Assert.assertFalse(
                        "Browser or home launcher application should be filtered out",
                        item.isVisible());
            } else {
                Assert.assertTrue(
                        "Actions other than browsers or home launchers should not be filtered out",
                        item.isVisible());
            }
        }
    }

    @Test
    public void testShare() {
        Mockito.when(mTab.getWindowAndroid()).thenReturn(mWindowAndroid);
        Mockito.when(mActionModeCallbackHelper.isActionModeValid()).thenReturn(true);
        MenuItem shareItem = Mockito.mock(MenuItem.class);
        Mockito.when(shareItem.getItemId()).thenReturn(R.id.select_action_menu_share);
        mActionModeCallback.onActionItemClicked(mActionMode, shareItem);

        Mockito.verify(mShareDelegate).share(any(), any(), eq(ShareOrigin.MOBILE_ACTION_MODE));
        Mockito.verify(mActionModeCallbackHelper, times(0)).onActionItemClicked(any(), any());
    }

    @Test
    public void testShareWithoutShareDelegate() {
        mShareDelegate = null;

        Mockito.when(mActionModeCallbackHelper.isActionModeValid()).thenReturn(true);
        MenuItem shareItem = Mockito.mock(MenuItem.class);
        Mockito.when(shareItem.getItemId()).thenReturn(R.id.select_action_menu_share);
        mActionModeCallback.onActionItemClicked(mActionMode, shareItem);

        Mockito.verify(mActionModeCallbackHelper).onActionItemClicked(any(), eq(shareItem));
    }

    @Test
    public void testMaybePauseReadAloudOnActionItemClicked() {
        Mockito.when(mActionModeCallbackHelper.isActionModeValid()).thenReturn(true);
        MenuItem item = Mockito.mock(MenuItem.class);
        Intent intent = new Intent();
        doReturn(intent).when(item).getIntent();

        mActionModeCallback.onActionItemClicked(mActionMode, item);
        verify(mReadAloudController).maybePauseForOutgoingIntent(eq(intent));
    }

    @Test
    public void testAvoidOverlapWithTopControls() {
        setUpTopVisibleContentOffset();
        final int topControlsHeight = 150;
        final int height = 80;
        final int viewHeight = 2000;
        View view = createView(viewHeight);
        Mockito.when(mControlsState.getTopControlsHeight()).thenReturn(topControlsHeight);

        // Set up for the case where top controls are hidden.
        Mockito.when(mControlsState.getTopControlHiddenRatio()).thenReturn(1.f);

        // If there's enough space between the selected text and the top of the content view for
        // action mode, the content rect is left untouched.
        int top = topControlsHeight * 3;
        Rect outRect = new Rect(20, top, 500, top + height);
        mActionModeCallback.onGetContentRect(mActionMode, view, outRect);
        Assert.assertEquals(top, outRect.top);
        Assert.assertEquals(height, outRect.height());

        // Top controls are hidden, so content rect is left untouched.
        top = topControlsHeight;
        outRect = new Rect(20, top, 500, top + height);
        mActionModeCallback.onGetContentRect(mActionMode, view, outRect);
        Assert.assertEquals(top, outRect.top);
        Assert.assertEquals(height, outRect.height());

        // Set up for the case where top controls are visible.
        Mockito.when(mControlsState.getTopControlHiddenRatio()).thenReturn(0.f);
        Mockito.when(mControlsState.getTopControlOffset()).thenReturn(0);

        // We have enough space for action mode to fit in. The content rect is left untouched.
        top = topControlsHeight * 3;
        outRect = new Rect(20, top, 500, top + height);
        mActionModeCallback.onGetContentRect(mActionMode, view, outRect);
        Assert.assertEquals(top, outRect.top);
        Assert.assertEquals(height, outRect.height());

        // Not enough space for action mode to fit in above text. Verify that |onGetContentRect|
        // sets top to 0 so the framework places the action mode below the text.
        top = topControlsHeight;
        outRect = new Rect(20, top, 500, top + height);
        mActionModeCallback.onGetContentRect(mActionMode, view, outRect);
        Assert.assertEquals(0, outRect.top);
        Assert.assertEquals(top + height, outRect.bottom);
    }

    @Test
    public void testAvoidOverlapWithTopControls_LargeSelection() {
        setUpTopVisibleContentOffset();
        final int topControlsHeight = 150;
        final int viewHeight = 2000;
        Mockito.when(mControlsState.getTopControlsHeight()).thenReturn(topControlsHeight);
        Mockito.when(mControlsState.getTopControlHiddenRatio()).thenReturn(0.f);
        Mockito.when(mControlsState.getTopControlOffset()).thenReturn(0);

        View view = createView(viewHeight);

        // Large selection extending beyond the viewport.
        int top = topControlsHeight;
        int bottom = 10000;
        Rect outRect = new Rect(20, top, 500, bottom);
        mActionModeCallback.onGetContentRect(mActionMode, view, outRect);
        Assert.assertEquals(0, outRect.top);
        Assert.assertEquals(topControlsHeight, outRect.bottom);
    }

    @Test
    public void testAvoidOverlapWithTopControls_SelectionUnderTopControls() {
        setUpTopVisibleContentOffset();
        final int topControlsHeight = 150;
        final int viewHeight = 2000;
        Mockito.when(mControlsState.getTopControlsHeight()).thenReturn(topControlsHeight);
        Mockito.when(mControlsState.getTopControlHiddenRatio()).thenReturn(0.f);
        Mockito.when(mControlsState.getTopControlOffset()).thenReturn(0);

        View view = createView(viewHeight);

        // Selection is partially scrolled under top controls.
        int top = -50;
        int bottom = 100;
        Rect outRect = new Rect(20, top, 500, bottom);
        mActionModeCallback.onGetContentRect(mActionMode, view, outRect);
        Assert.assertEquals(0, outRect.top);
        Assert.assertEquals(topControlsHeight, outRect.bottom);
    }

    @Test
    public void testAvoidOverlapWithBottomControls() {
        setUpTopVisibleContentOffset();
        final int topControlsHeight = 150;
        final int bottomControlsHeight = 100;
        final int viewHeight = 2000;
        Mockito.when(mControlsState.getTopControlsHeight()).thenReturn(topControlsHeight);
        Mockito.when(mControlsState.getTopControlHiddenRatio()).thenReturn(0.f);
        Mockito.when(mControlsState.getTopControlOffset()).thenReturn(0);
        Mockito.when(mControlsState.getBottomControlsHeight()).thenReturn(bottomControlsHeight);
        Mockito.when(mControlsState.getBottomControlHiddenRatio()).thenReturn(0.f);
        Mockito.when(mControlsState.getBottomControlOffset()).thenReturn(0);

        View view = createView(viewHeight);

        // Selection near bottom where placing below would overlap bottom controls.
        // Bottom is extended to the view edge so the framework sees no free space below and places
        // the action mode above the selection instead of over the bottom controls.
        int top = 1800;
        int bottom = 1950;
        Rect outRect = new Rect(20, top, 500, bottom);
        mActionModeCallback.onGetContentRect(mActionMode, view, outRect);
        Assert.assertEquals(top, outRect.top);
        Assert.assertEquals(viewHeight, outRect.bottom);
    }

    @Test
    public void testAvoidOverlapWithBottomControls_TopControlsHidden() {
        final int bottomControlsHeight = 100;
        final int viewHeight = 2000;
        Mockito.when(mControlsState.getTopControlHiddenRatio()).thenReturn(1.f);
        Mockito.when(mControlsState.getBottomControlsHeight()).thenReturn(bottomControlsHeight);
        Mockito.when(mControlsState.getBottomControlHiddenRatio()).thenReturn(0.f);
        Mockito.when(mControlsState.getBottomControlOffset()).thenReturn(0);

        View view = createView(viewHeight);

        // Selection near the top of the viewport when top controls are hidden.
        // Content rect must NOT be collapsed or have top forced to 0.
        int top = 50;
        int bottom = 120;
        Rect outRect = new Rect(20, top, 500, bottom);
        mActionModeCallback.onGetContentRect(mActionMode, view, outRect);
        Assert.assertEquals(top, outRect.top);
        Assert.assertEquals(bottom, outRect.bottom);
    }

    @Test
    public void testAvoidOverlapWithBottomControls_LargeSelectionWithTopControlsHidden() {
        final int bottomControlsHeight = 100;
        final int viewHeight = 2000;
        Mockito.when(mControlsState.getTopControlHiddenRatio()).thenReturn(1.f);
        Mockito.when(mControlsState.getBottomControlsHeight()).thenReturn(bottomControlsHeight);
        Mockito.when(mControlsState.getBottomControlHiddenRatio()).thenReturn(0.f);
        Mockito.when(mControlsState.getBottomControlOffset()).thenReturn(0);

        View view = createView(viewHeight);

        // Large selection spanning towards the bottom controls when top controls are hidden.
        // Top must NOT be collapsed to 0; bottom should be extended to report no free space below
        // so the framework falls back to the top of the viewport instead of over bottom controls.
        int top = 50;
        int bottom = 1950;
        Rect outRect = new Rect(20, top, 500, bottom);
        mActionModeCallback.onGetContentRect(mActionMode, view, outRect);
        Assert.assertEquals(top, outRect.top);
        Assert.assertEquals(viewHeight, outRect.bottom);
    }

    @Test
    public void testAvoidOverlapWithTopControls_FrameworkToolbarHeightBudget() {
        setUpTopVisibleContentOffset();
        // Default Robolectric density is mdpi (1dp == 1px), so framework toolbar height with
        // vertical margins is 48 + 2 * 8 = 64px.
        final int statusBarHeight = 24;
        final int topControlsHeight = 56;
        final int bottomChinHeight = 48;
        final int viewHeight = 1000;
        final int viewportBottom = viewHeight - bottomChinHeight; // 952
        Mockito.when(mControlsState.getTopControlsHeight()).thenReturn(topControlsHeight);
        Mockito.when(mControlsState.getTopControlHiddenRatio()).thenReturn(0.f);
        Mockito.when(mControlsState.getTopControlOffset()).thenReturn(0);
        Mockito.when(mControlsState.getBottomControlsHeight()).thenReturn(bottomChinHeight);
        Mockito.when(mControlsState.getBottomControlHiddenRatio()).thenReturn(0.f);
        Mockito.when(mControlsState.getBottomControlOffset()).thenReturn(0);

        View view =
                createView(
                        viewHeight,
                        new Rect(0, statusBarHeight, 500, statusBarHeight + viewportBottom),
                        statusBarHeight);

        // 60px free below (inside the old 56dp..64dp gap): must collapse bottom to top controls
        // edge so an overflowing toolbar does not fall back to the viewport top over the omnibox.
        Rect outRect = new Rect(20, topControlsHeight, 400, viewportBottom - 60);
        mActionModeCallback.onGetContentRect(mActionMode, view, outRect);
        Assert.assertEquals(0, outRect.top);
        Assert.assertEquals(topControlsHeight, outRect.bottom);

        // Exactly 64px free below: framework has enough room below the selection.
        outRect = new Rect(20, topControlsHeight, 400, viewportBottom - 64);
        mActionModeCallback.onGetContentRect(mActionMode, view, outRect);
        Assert.assertEquals(0, outRect.top);
        Assert.assertEquals(viewportBottom - 64, outRect.bottom);

        // 60px free between top controls and selection top (< 64px): must zero top so toolbar is
        // placed below selection rather than overlapping top controls.
        outRect = new Rect(20, topControlsHeight + 60, 400, topControlsHeight + 120);
        mActionModeCallback.onGetContentRect(mActionMode, view, outRect);
        Assert.assertEquals(0, outRect.top);
        Assert.assertEquals(topControlsHeight + 120, outRect.bottom);
    }

    @Test
    public void testAvoidOverlapWithTopControls_ViewportFitCoverNavBarInset() {
        setUpTopVisibleContentOffset();
        // Simulates edge-to-edge with viewport-fit=cover: bottom chin is hidden
        // (visibleBottomControlsHeight == 0), while getWindowVisibleDisplayFrame still excludes the
        // navigation bar inset.
        final int statusBarHeight = 24;
        final int navBarInset = 42;
        final int topControlsHeight = 56;
        final int viewHeight = 1000;
        final int viewportBottom = viewHeight - navBarInset; // 958
        Mockito.when(mControlsState.getTopControlsHeight()).thenReturn(topControlsHeight);
        Mockito.when(mControlsState.getTopControlHiddenRatio()).thenReturn(0.f);
        Mockito.when(mControlsState.getTopControlOffset()).thenReturn(0);
        Mockito.when(mControlsState.getBottomControlHiddenRatio()).thenReturn(1.f);

        View view =
                createView(
                        viewHeight,
                        new Rect(0, statusBarHeight, 500, statusBarHeight + viewportBottom),
                        statusBarHeight);

        // 64px above viewHeight (936), which only leaves 22px above viewportBottom (958):
        // must collapse bottom to topControlsHeight.
        Rect outRect = new Rect(20, topControlsHeight, 400, viewHeight - 64);
        mActionModeCallback.onGetContentRect(mActionMode, view, outRect);
        Assert.assertEquals(0, outRect.top);
        Assert.assertEquals(topControlsHeight, outRect.bottom);

        // Exactly 64px above viewportBottom: fits below the selection.
        outRect = new Rect(20, topControlsHeight, 400, viewportBottom - 64);
        mActionModeCallback.onGetContentRect(mActionMode, view, outRect);
        Assert.assertEquals(0, outRect.top);
        Assert.assertEquals(viewportBottom - 64, outRect.bottom);
    }

    @Test
    public void testAvoidOverlapWithBottomControls_BottomOmnibox() {
        // Bottom-anchored address bar (56px) + gesture nav bar (24px) = 80px bottom controls.
        final int statusBarHeight = 24;
        final int navBarInset = 24;
        final int bottomToolbarHeight = 56;
        final int bottomControlsHeight = bottomToolbarHeight + navBarInset; // 80
        final int viewHeight = 1000;
        final int viewportBottom = viewHeight - navBarInset; // 976
        final int bottomControlsTop = viewHeight - bottomControlsHeight; // 920
        Mockito.when(mControlsState.getTopControlHiddenRatio()).thenReturn(1.f);
        Mockito.when(mControlsState.getBottomControlsHeight()).thenReturn(bottomControlsHeight);
        Mockito.when(mControlsState.getBottomControlHiddenRatio()).thenReturn(0.f);
        Mockito.when(mControlsState.getBottomControlOffset()).thenReturn(0);

        View view =
                createView(
                        viewHeight,
                        new Rect(0, statusBarHeight, 500, statusBarHeight + viewportBottom),
                        statusBarHeight);

        // Selection extending near bottom controls: must report no free space below rather than
        // shrinking bottom onto bottomControlsTop (which would let the framework place the toolbar
        // inside the bottom omnibox band).
        Rect outRect = new Rect(20, 20, 400, bottomControlsTop - 10);
        mActionModeCallback.onGetContentRect(mActionMode, view, outRect);
        Assert.assertEquals(20, outRect.top);
        Assert.assertEquals(viewHeight, outRect.bottom);

        // Selection starting inside the bottom controls: top is clamped to bottomControlsTop so
        // placing above the selection stays clear of the bottom omnibox.
        outRect = new Rect(20, bottomControlsTop + 20, 400, bottomControlsTop + 50);
        mActionModeCallback.onGetContentRect(mActionMode, view, outRect);
        Assert.assertEquals(bottomControlsTop, outRect.top);
        Assert.assertEquals(viewHeight, outRect.bottom);

        // Selection with >= 64px free above bottomControlsTop: left untouched.
        outRect = new Rect(20, 20, 400, bottomControlsTop - 64);
        mActionModeCallback.onGetContentRect(mActionMode, view, outRect);
        Assert.assertEquals(20, outRect.top);
        Assert.assertEquals(bottomControlsTop - 64, outRect.bottom);
    }

    @Test
    public void testAvoidOverlapWithTopControls_ShortViewportOverflowFallback() {
        setUpTopVisibleContentOffset();
        // Short viewport (e.g. landscape or IME visible): 288px tall at mdpi.
        // With topControlsHeight = 56, toolbarHeight = 64, maxMinOverflowHeight = 184:
        // a selection at [170, 240] has top >= 56 + 64 = 120, yet fails both above-overflow
        // checks (170 < 184 and 288 - 170 + 64 = 182 < 184) and below check (288 - 240 < 64).
        final int topControlsHeight = 56;
        final int viewHeight = 1000;
        final int viewportBottom = 288;
        Mockito.when(mControlsState.getTopControlsHeight()).thenReturn(topControlsHeight);
        Mockito.when(mControlsState.getTopControlHiddenRatio()).thenReturn(0.f);
        Mockito.when(mControlsState.getTopControlOffset()).thenReturn(0);

        View view = createView(viewHeight, new Rect(0, 0, 1000, viewportBottom), 0);

        Rect outRect = new Rect(20, 170, 400, 240);
        mActionModeCallback.onGetContentRect(mActionMode, view, outRect);
        Assert.assertEquals(0, outRect.top);
        Assert.assertEquals(topControlsHeight, outRect.bottom);

        // If there is >= 64px free below the selection, leave untouched.
        outRect = new Rect(20, 170, 400, viewportBottom - 64);
        mActionModeCallback.onGetContentRect(mActionMode, view, outRect);
        Assert.assertEquals(170, outRect.top);
        Assert.assertEquals(viewportBottom - 64, outRect.bottom);
    }

    @Test
    public void testAvoidOverlapWithControls_OutOfBoundsSelectionUntouched() {
        setUpTopVisibleContentOffset();
        final int topControlsHeight = 150;
        final int bottomControlsHeight = 100;
        final int viewHeight = 2000;
        Mockito.when(mControlsState.getTopControlsHeight()).thenReturn(topControlsHeight);
        Mockito.when(mControlsState.getTopControlHiddenRatio()).thenReturn(0.f);
        Mockito.when(mControlsState.getTopControlOffset()).thenReturn(0);
        Mockito.when(mControlsState.getBottomControlsHeight()).thenReturn(bottomControlsHeight);
        Mockito.when(mControlsState.getBottomControlHiddenRatio()).thenReturn(0.f);
        Mockito.when(mControlsState.getBottomControlOffset()).thenReturn(0);

        View view = createView(viewHeight);

        // Completely above the view.
        Rect outRect = new Rect(20, -100, 500, -20);
        mActionModeCallback.onGetContentRect(mActionMode, view, outRect);
        Assert.assertEquals(-100, outRect.top);
        Assert.assertEquals(-20, outRect.bottom);

        // Completely below the view.
        outRect = new Rect(20, viewHeight + 20, 500, viewHeight + 100);
        mActionModeCallback.onGetContentRect(mActionMode, view, outRect);
        Assert.assertEquals(viewHeight + 20, outRect.top);
        Assert.assertEquals(viewHeight + 100, outRect.bottom);
    }

    @Test
    @Config(qualifiers = "xxhdpi")
    public void testAvoidOverlapWithTopControls_HighDensityFrameworkBudget() {
        setUpTopVisibleContentOffset();
        // At xxhdpi (3x density), 64dp = 192px (48dp = 144px, 8dp = 24px), while 56dp = 168px.
        final int topControlsHeight = 168;
        final int viewHeight = 2000;
        Mockito.when(mControlsState.getTopControlsHeight()).thenReturn(topControlsHeight);
        Mockito.when(mControlsState.getTopControlHiddenRatio()).thenReturn(0.f);
        Mockito.when(mControlsState.getTopControlOffset()).thenReturn(0);

        View view = createView(viewHeight);

        // 180px (60dp) free below: inside the old 56dp..64dp gap -> must collapse.
        Rect outRect = new Rect(20, topControlsHeight, 500, viewHeight - 180);
        mActionModeCallback.onGetContentRect(mActionMode, view, outRect);
        Assert.assertEquals(0, outRect.top);
        Assert.assertEquals(topControlsHeight, outRect.bottom);

        // 192px (64dp) free below: fits below selection.
        outRect = new Rect(20, topControlsHeight, 500, viewHeight - 192);
        mActionModeCallback.onGetContentRect(mActionMode, view, outRect);
        Assert.assertEquals(0, outRect.top);
        Assert.assertEquals(viewHeight - 192, outRect.bottom);
    }

    @Test
    public void testAvoidOverlapWithControls_PartialTopControlsScroll() {
        setUpTopVisibleContentOffset();
        final int topControlsHeight = 150;
        final int viewHeight = 2000;
        Mockito.when(mControlsState.getTopControlsHeight()).thenReturn(topControlsHeight);
        // 50% scrolled: hiddenRatio = 0.5f, offset = -75, visibleTopControlsHeight = 75.
        Mockito.when(mControlsState.getTopControlHiddenRatio()).thenReturn(0.5f);
        Mockito.when(mControlsState.getTopControlOffset()).thenReturn(-75);

        View view = createView(viewHeight);

        // Selection has plenty of room below the partially scrolled top controls (75px).
        int top = 300;
        int height = 50;
        Rect outRect = new Rect(20, top, 500, top + height);
        mActionModeCallback.onGetContentRect(mActionMode, view, outRect);
        Assert.assertEquals(top, outRect.top);
        Assert.assertEquals(top + height, outRect.bottom);

        // Selection too close to the partially scrolled top controls (75px).
        top = 80;
        outRect = new Rect(20, top, 500, top + height);
        mActionModeCallback.onGetContentRect(mActionMode, view, outRect);
        Assert.assertEquals(0, outRect.top);
        Assert.assertEquals(top + height, outRect.bottom);
    }

    @SuppressWarnings("DirectInvocationOnMock")
    private void setUpTopVisibleContentOffset() {
        Mockito.doAnswer(
                        invocation ->
                                (float)
                                        (mControlsState.getTopControlsHeight()
                                                + mControlsState.getTopControlOffset()))
                .when(mControlsState)
                .getTopVisibleContentOffset();
    }

    private View createView(int height) {
        return createView(height, new Rect(0, 0, 1000, height), 0);
    }

    private View createView(int height, Rect visibleDisplayFrame, int topOnScreen) {
        View view =
                new View(ContextUtils.getApplicationContext()) {
                    @Override
                    public void getWindowVisibleDisplayFrame(Rect outRect) {
                        outRect.set(visibleDisplayFrame);
                    }

                    @Override
                    public void getLocationOnScreen(int[] outLocation) {
                        outLocation[0] = 0;
                        outLocation[1] = topOnScreen;
                    }
                };
        view.layout(0, 0, 0, height);
        return view;
    }

    private void addActivityWithIntentFilter(
            ShadowPackageManager packageManager, String packageName, IntentFilter filter) {
        ComponentName activity = new ComponentName(packageName, "MainActivity");
        packageManager.addActivityIfNotPresent(activity);
        packageManager.addIntentFilterForActivity(activity, filter);
    }

    private void addMenuItem(Menu menu, int order, String packageName) {
        menu.add(R.id.select_action_menu_text_processing_items, Menu.NONE, order, "title")
                .setIntent(
                        new Intent()
                                .setAction(Intent.ACTION_PROCESS_TEXT)
                                .setType("text/plain")
                                .putExtra(Intent.EXTRA_PROCESS_TEXT_READONLY, true)
                                .setClassName(packageName, "foo"));
    }

    @Test
    public void testOnPrepareActionMode_forwardsMenuToGlicSelectionMenuTracker() {
        mActionModeCallback.onPrepareActionMode(mActionMode, mMenu);
        verify(mGlicSelectionMenuTracker).onFloatingMenuPrepared(mMenu);
    }

    @Test
    public void testOnActionItemClicked_forwardsIdToGlicSelectionMenuTracker() {
        MenuItem menuItem = Mockito.mock(MenuItem.class);
        Mockito.when(menuItem.getItemId()).thenReturn(12345);
        Mockito.when(mActionModeCallbackHelper.isActionModeValid()).thenReturn(true);

        mActionModeCallback.onActionItemClicked(mActionMode, menuItem);
        verify(mGlicSelectionMenuTracker).onFloatingItemClicked(12345);
    }

    @Test
    public void testOnDropdownItemClicked_doesNotNotifyGlicSelectionMenuTracker() {
        SelectionMenuItem item = new SelectionMenuItem.Builder("title").setId(54321).build();

        mActionModeCallback.onDropdownItemClicked(item, /* closeMenu= */ true);
        Mockito.verifyNoInteractions(mGlicSelectionMenuTracker);
    }

    @Test
    public void testOnDestroyActionMode_passesActionModeStateToGlicSelectionMenuTracker() {
        mActionModeCallback.onDestroyActionMode(mActionMode);

        ArgumentCaptor<BooleanSupplier> captor = ArgumentCaptor.forClass(BooleanSupplier.class);
        verify(mGlicSelectionMenuTracker).onFloatingMenuDestroyed(captor.capture());
        BooleanSupplier supplier = captor.getValue();

        Mockito.when(mActionModeCallbackHelper.isActionModeValid()).thenReturn(true);
        Assert.assertTrue(supplier.getAsBoolean());

        Mockito.when(mActionModeCallbackHelper.isActionModeValid()).thenReturn(false);
        Assert.assertFalse(supplier.getAsBoolean());
    }
}
