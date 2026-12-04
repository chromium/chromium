// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser;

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
import org.robolectric.Robolectric;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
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
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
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

    private Activity mActivity;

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
    @SuppressWarnings("DirectInvocationOnMock")
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).get();
        DataProtectionBridge.setInstanceForTesting(mDataProtectionBridgeJniMock);
        Mockito.when(mDataProtectionBridgeJniMock.isSearchWithAllowed(any())).thenReturn(true);

        mActionModeCallback =
                Mockito.spy(
                        new TestChromeActionModeCallback(
                                mTab, mActionModeCallbackHelper, mGlicSelectionMenuTracker));
        Mockito.when(mTab.getWindowAndroid()).thenReturn(mWindowAndroid);
        Mockito.when(mTab.getWebContents()).thenReturn(mWebContents);
        Mockito.when(mTab.getProfile()).thenReturn(mProfile);
        Mockito.when(mProfile.getOriginalProfile()).thenReturn(mOriginalProfile);
        Mockito.when(mWebContents.isDestroyed()).thenReturn(false);
        Mockito.when(mWebContents.getTopLevelNativeWindow()).thenReturn(mWindowAndroid);
        Mockito.when(mWindowAndroid.getActivity()).thenReturn(mWeakActivityRef);
        Mockito.when(mWeakActivityRef.get()).thenReturn(mActivity);
        Mockito.doAnswer(
                        invocation ->
                                (float)
                                        (mControlsState.getTopControlsHeight()
                                                + mControlsState.getTopControlOffset()))
                .when(mControlsState)
                .getTopVisibleContentOffset();
    }

    @After
    public void tearDown() {
        DataProtectionBridge.setInstanceForTesting(null);
        FirstRunStatus.setFirstRunFlowComplete(false);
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
        final int topControlsHeight = 150;
        final int height = 80;
        final int viewHeight = 2000;
        View view = createView(viewHeight);
        Mockito.when(mControlsState.getTopControlsHeight()).thenReturn(topControlsHeight);

        // Set up for the case where top controls are hidden.
        Mockito.when(mControlsState.getTopControlHiddenRatio()).thenReturn(1.f);
        Mockito.when(mControlsState.getTopControlOffset()).thenReturn(topControlsHeight);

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
        int top = 1800;
        int bottom = 1950;
        Rect outRect = new Rect(20, top, 500, bottom);
        mActionModeCallback.onGetContentRect(mActionMode, view, outRect);
        Assert.assertEquals(top, outRect.top);
        Assert.assertEquals(viewHeight - bottomControlsHeight, outRect.bottom);
    }

    @Test
    public void testAvoidOverlapWithBottomControls_TopControlsHidden() {
        final int topControlsHeight = 150;
        final int bottomControlsHeight = 100;
        final int viewHeight = 2000;
        Mockito.when(mControlsState.getTopControlsHeight()).thenReturn(topControlsHeight);
        Mockito.when(mControlsState.getTopControlHiddenRatio()).thenReturn(1.f);
        Mockito.when(mControlsState.getTopControlOffset()).thenReturn(-topControlsHeight);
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
        final int topControlsHeight = 150;
        final int bottomControlsHeight = 100;
        final int viewHeight = 2000;
        Mockito.when(mControlsState.getTopControlsHeight()).thenReturn(topControlsHeight);
        Mockito.when(mControlsState.getTopControlHiddenRatio()).thenReturn(1.f);
        Mockito.when(mControlsState.getTopControlOffset()).thenReturn(-topControlsHeight);
        Mockito.when(mControlsState.getBottomControlsHeight()).thenReturn(bottomControlsHeight);
        Mockito.when(mControlsState.getBottomControlHiddenRatio()).thenReturn(0.f);
        Mockito.when(mControlsState.getBottomControlOffset()).thenReturn(0);

        View view = createView(viewHeight);

        // Large selection spanning towards the bottom controls when top controls are hidden.
        // Top must NOT be collapsed to 0; bottom should be clamped to avoid extending into bottom
        // controls.
        int top = 50;
        int bottom = 1950;
        Rect outRect = new Rect(20, top, 500, bottom);
        mActionModeCallback.onGetContentRect(mActionMode, view, outRect);
        Assert.assertEquals(top, outRect.top);
        Assert.assertEquals(viewHeight - bottomControlsHeight, outRect.bottom);
    }

    @Test
    public void testAvoidOverlapWithControls_PartialTopControlsScroll() {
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

    private View createView(int height) {
        View view = new View(ContextUtils.getApplicationContext());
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
