// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.layouts.phone;

import static com.google.common.truth.Truth.assertThat;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyFloat;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.ui.test.util.MockitoHelper.doCallback;

import android.app.Activity;
import android.graphics.Color;
import android.graphics.Point;
import android.graphics.Rect;
import android.os.Build;
import android.view.View;
import android.widget.FrameLayout;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.jni_zero.JniRawPtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;

import org.chromium.base.MathUtils;
import org.chromium.base.UserDataHost;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.browser_controls.BrowserStateBrowserControlsVisibilityDelegate;
import org.chromium.chrome.browser.compositor.CompositorViewHolder;
import org.chromium.chrome.browser.compositor.layouts.Layout.ViewportMode;
import org.chromium.chrome.browser.compositor.layouts.LayoutRenderHost;
import org.chromium.chrome.browser.compositor.layouts.LayoutUpdateHost;
import org.chromium.chrome.browser.compositor.layouts.components.LayoutTab;
import org.chromium.chrome.browser.compositor.layouts.eventfilter.BlackHoleEventFilter;
import org.chromium.chrome.browser.compositor.scene_layer.StaticTabSceneLayer;
import org.chromium.chrome.browser.compositor.scene_layer.StaticTabSceneLayerJni;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.fullscreen.BrowserControlsManager;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.layouts.scene_layer.SceneLayer;
import org.chromium.chrome.browser.layouts.scene_layer.SceneLayerJni;
import org.chromium.chrome.browser.ntp.NewTabPage;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.OverridableTabCount;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.toolbar.ToolbarManager;
import org.chromium.chrome.browser.toolbar.ToolbarPositionController;
import org.chromium.chrome.browser.toolbar.ToolbarPositionController.ToolbarPositionAndSource;
import org.chromium.chrome.browser.ui.bottombar.BottomBarUtils;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.edge_to_edge.TopInsetProvider;
import org.chromium.chrome.browser.ui.edge_to_edge.TransitiveTopInsetProvider;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.edge_to_edge.EdgeToEdgeSupplier;
import org.chromium.url.GURL;

import java.util.List;

/** Unit tests for {@link NewTabAnimationLayout}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(sdk = Build.VERSION_CODES.VANILLA_ICE_CREAM)
@EnableFeatures({
    ChromeFeatureList.SENSITIVE_CONTENT,
    ChromeFeatureList.SENSITIVE_CONTENT_WHILE_SWITCHING_TABS
})
public class NewTabAnimationLayoutUnitTest {
    private static class FakeBrowserStateBrowserControlsVisibilityDelegate
            extends BrowserStateBrowserControlsVisibilityDelegate {
        public int showControlsPersistentCallCount;
        public int releasePersistentShowingTokenCallCount;

        public FakeBrowserStateBrowserControlsVisibilityDelegate(
                NonNullObservableSupplier<Boolean> persistentFullscreenMode) {
            super(persistentFullscreenMode);
        }

        @Override
        public int showControlsPersistent() {
            showControlsPersistentCallCount++;
            return super.showControlsPersistent();
        }

        @Override
        public void releasePersistentShowingToken(int token) {
            releasePersistentShowingTokenCallCount++;
            super.releasePersistentShowingToken(token);
        }
    }

    private static final long FAKE_TIME = 0;
    private static final @TabId int CURRENT_TAB_ID = 321;
    private static final @TabId int NEW_TAB_ID = 123;
    private static final long FAKE_NATIVE_ADDRESS_1 = 498723734L;
    private static final long FAKE_NATIVE_ADDRESS_2 = 123210L;
    private static final Point sPoint = new Point(-1, -1);

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock private ToolbarManager mToolbarManager;
    @Mock private OverridableTabCount mOverridableTabCount;
    @Mock private BrowserControlsManager mBrowserControlsManager;
    @Mock private SceneLayer.Natives mSceneLayerJni;
    @Mock private StaticTabSceneLayer.Natives mStaticTabSceneLayerJni;
    @Mock private LayoutUpdateHost mUpdateHost;
    @Mock private LayoutRenderHost mRenderHost;
    @Mock private LayoutStateProvider mLayoutStateProvider;
    @Mock private TabContentManager mTabContentManager;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabModel mTabModel;
    @Mock private Tab mCurrentTab;
    @Mock private Tab mNewTab;
    @Mock private NewTabPage mNtp;
    @Mock private TopInsetProvider mTopInsetProvider;
    @Mock private EdgeToEdgeController mEdgeToEdgeController;
    private SceneLayer mSceneLayer;

    private final SettableNullableObservableSupplier<Tab> mCurrentTabSupplier =
            ObservableSuppliers.createNullable();
    private final SettableNonNullObservableSupplier<Boolean> mScrimVisibilitySupplier =
            ObservableSuppliers.createNonNull(false);
    private final TransitiveTopInsetProvider mTransitiveTopInsetProvider =
            new TransitiveTopInsetProvider();
    private final SettableMonotonicObservableSupplier<EdgeToEdgeController>
            mEdgeToEdgeControllerSupplier = ObservableSuppliers.createMonotonic();
    private final SettableNonNullObservableSupplier<Float>
            mNtpSearchBoxTransitionPercentageSupplier = ObservableSuppliers.createNonNull(0f);
    private final FakeBrowserStateBrowserControlsVisibilityDelegate mBrowserVisibilityDelegate =
            new FakeBrowserStateBrowserControlsVisibilityDelegate(
                    ObservableSuppliers.alwaysFalse());
    private Activity mActivity;
    private NewTabAnimationLayout mNewTabAnimationLayout;
    private FrameLayout mContentContainer;
    private FrameLayout mAnimationHostView;
    private CompositorViewHolder mCompositorViewHolder;
    private UserDataHost mUserDataHost;

    @Before
    public void setUp() {
        SceneLayerJni.setInstanceForTesting(mSceneLayerJni);
        StaticTabSceneLayerJni.setInstanceForTesting(mStaticTabSceneLayerJni);
        when(mSceneLayerJni.init(any()))
                .thenReturn(FAKE_NATIVE_ADDRESS_1)
                .thenReturn(FAKE_NATIVE_ADDRESS_2);
        doAnswer(
                        invocation -> {
                            mSceneLayer = (SceneLayer) invocation.getArguments()[0];
                            mSceneLayer.setNativePtr(FAKE_NATIVE_ADDRESS_1);
                            return JniRawPtr.createForTesting(FAKE_NATIVE_ADDRESS_1);
                        })
                .when(mStaticTabSceneLayerJni)
                .init(any(), eq(true));
        doCallback(/* index= */ 0, (Long nativePointer) -> mSceneLayer.setNativePtr(0L))
                .when(mSceneLayerJni)
                .destroy(anyLong());

        when(mTabModelSelector.getCurrentTabSupplier()).thenReturn(mCurrentTabSupplier);
        when(mTabModelSelector.getModelForTabId(anyInt())).thenReturn(mTabModel);
        when(mTabModelSelector.getModel(anyBoolean())).thenReturn(mTabModel);
        when(mTabModelSelector.getTabById(CURRENT_TAB_ID)).thenReturn(mCurrentTab);
        when(mTabModelSelector.getTabById(NEW_TAB_ID)).thenReturn(mNewTab);
        when(mTabModel.iterator())
                .thenAnswer(invocation -> List.of(mCurrentTab, mNewTab).iterator());
        when(mTabModel.getCount()).thenReturn(2);
        when(mTabModel.getTabAt(0)).thenReturn(mCurrentTab);
        when(mTabModel.getTabAt(1)).thenReturn(mNewTab);
        when(mTabModel.getTabById(CURRENT_TAB_ID)).thenReturn(mCurrentTab);
        when(mTabModel.getTabById(NEW_TAB_ID)).thenReturn(mNewTab);
        when(mTabModel.indexOf(mCurrentTab)).thenReturn(0);
        when(mTabModel.indexOf(mNewTab)).thenReturn(1);
        when(mCurrentTab.getId()).thenReturn(CURRENT_TAB_ID);
        mUserDataHost = new UserDataHost();
        when(mCurrentTab.getUserDataHost()).thenReturn(mUserDataHost);
        when(mNewTab.getUserDataHost()).thenReturn(mUserDataHost);
        when(mNewTab.getId()).thenReturn(NEW_TAB_ID);
        when(mNtp.getLastTouchPosition()).thenReturn(sPoint);
        when(mBrowserControlsManager.getBrowserVisibilityDelegate())
                .thenReturn(mBrowserVisibilityDelegate);
        when(mToolbarManager.getOverridableTabCount()).thenReturn(mOverridableTabCount);
        when(mToolbarManager.getNtpSearchBoxTransitionPercentageSupplier())
                .thenReturn(mNtpSearchBoxTransitionPercentageSupplier);
        mTransitiveTopInsetProvider.set(mTopInsetProvider);
        when(mEdgeToEdgeController.getSystemTopInsetPx()).thenReturn(100);
        mEdgeToEdgeControllerSupplier.set(mEdgeToEdgeController);
        mScrimVisibilitySupplier.set(false);
        doAnswer(
                        invocation -> {
                            var args = invocation.getArguments();
                            return new LayoutTab((Integer) args[0], -1, -1);
                        })
                .when(mUpdateHost)
                .createLayoutTab(anyInt());
        // Mock TopInsetProvider to trigger observer callback when addObserver is called
        doAnswer(
                        invocation -> {
                            TopInsetProvider.Observer observer = invocation.getArgument(0);
                            // Trigger the callback immediately with systemTopInset=100
                            observer.onToEdgeChange(100, true, LayoutType.BROWSING);
                            return null;
                        })
                .when(mTopInsetProvider)
                .addObserver(any(TopInsetProvider.Observer.class));

        mActivityScenarioRule.getScenario().onActivity(this::onActivity);
    }

    public void onActivity(Activity activity) {
        mActivity = activity;
        mContentContainer = new FrameLayout(activity);
        mAnimationHostView = new FrameLayout(activity);
        mCompositorViewHolder = new CompositorViewHolder(activity, /* attrs= */ null);
        FrameLayout toolbar = new FrameLayout(activity);
        toolbar.setId(R.id.toolbar);
        View tabSwitcherButton = new View(activity);
        tabSwitcherButton.setId(R.id.tab_switcher_button);
        toolbar.addView(tabSwitcherButton);
        FrameLayout bottomBar = new FrameLayout(activity);
        bottomBar.setId(org.chromium.chrome.browser.ui.bottombar.R.id.bottom_bar_container);
        View bottomBarTabSwitcherButton = new View(activity);
        bottomBarTabSwitcherButton.setId(R.id.tab_switcher_button);
        bottomBar.addView(bottomBarTabSwitcherButton);
        mAnimationHostView.addView(toolbar);
        mAnimationHostView.addView(bottomBar);
        RobolectricUtil.measureAndLayout(mAnimationHostView, 1080, 1920);
        mNewTabAnimationLayout =
                spy(
                        new NewTabAnimationLayout(
                                activity,
                                mUpdateHost,
                                mRenderHost,
                                mLayoutStateProvider,
                                mContentContainer,
                                mCompositorViewHolder,
                                mAnimationHostView,
                                mToolbarManager,
                                mBrowserControlsManager,
                                mScrimVisibilitySupplier,
                                mTransitiveTopInsetProvider,
                                mEdgeToEdgeControllerSupplier));
        mNewTabAnimationLayout.setTabModelSelector(mTabModelSelector);
        mNewTabAnimationLayout.setTabContentManager(mTabContentManager);
        mNewTabAnimationLayout.onFinishNativeInitialization();
        mNewTabAnimationLayout.setRunOnNextLayoutImmediatelyForTesting(true);
    }

    @After
    public void tearDown() {
        mNewTabAnimationLayout.destroy();
        ChromeSharedPreferences.getInstance().removeKey(ChromePreferenceKeys.TOOLBAR_TOP_ANCHORED);
        ToolbarPositionController.resetCachedToolbarConfigurationForTesting();
    }

    @Test
    public void testConstants() {
        assertEquals(
                ViewportMode.USE_PREVIOUS_BROWSER_CONTROLS_STATE,
                mNewTabAnimationLayout.getViewportMode());
        assertTrue(mNewTabAnimationLayout.handlesTabCreating());
        assertThat(mNewTabAnimationLayout.getEventFilter())
                .isInstanceOf(BlackHoleEventFilter.class);
        assertThat(mNewTabAnimationLayout.getSceneLayer()).isInstanceOf(StaticTabSceneLayer.class);
        verify(mStaticTabSceneLayerJni).init(any(), eq(true));
        assertEquals(LayoutType.SIMPLE_ANIMATION, mNewTabAnimationLayout.getLayoutType());
    }

    @Test
    public void testShowWithNativePage() {
        when(mTabModelSelector.getCurrentTab()).thenReturn(mCurrentTab);
        when(mCurrentTab.isNativePage()).thenReturn(true);

        mNewTabAnimationLayout.show(FAKE_TIME, /* animate= */ true);
        verify(mTabContentManager).cacheTabThumbnail(mCurrentTab, /* deferUntilNextFrame= */ false);
    }

    @Test
    public void testShowWithoutNativePage() {
        // No tab.
        mNewTabAnimationLayout.show(FAKE_TIME, /* animate= */ true);

        // Tab is not native page.
        when(mTabModelSelector.getCurrentTab()).thenReturn(mCurrentTab);
        mNewTabAnimationLayout.show(FAKE_TIME, /* animate= */ true);

        verify(mTabContentManager, never()).cacheTabThumbnail(any(), anyBoolean());
    }

    @Test
    public void testDoneHiding() {
        mContentContainer.setContentSensitivity(View.CONTENT_SENSITIVITY_SENSITIVE);
        mNewTabAnimationLayout.setNextTabIdForTesting(NEW_TAB_ID);

        mNewTabAnimationLayout.doneHiding();
        verify(mTabModel).setIndex(1, TabSelectionType.FROM_USER);

        assertEquals(
                View.CONTENT_SENSITIVITY_NOT_SENSITIVE, mContentContainer.getContentSensitivity());
    }

    @Test
    public void testOnTabCreating_ContentSensitivity() {
        when(mCurrentTab.getTabHasSensitiveContent()).thenReturn(true);

        mNewTabAnimationLayout.onTabCreating(CURRENT_TAB_ID);
        assertEquals(View.CONTENT_SENSITIVITY_SENSITIVE, mContentContainer.getContentSensitivity());
    }

    @Test
    public void testOnTabCreated_ContentSensitivity() {
        when(mCurrentTab.getTabHasSensitiveContent()).thenReturn(true);

        mNewTabAnimationLayout.onTabCreated(
                FAKE_TIME,
                NEW_TAB_ID,
                /* index= */ 1,
                CURRENT_TAB_ID,
                /* newIsIncognito= */ false,
                /* background= */ false,
                /* originX= */ 0f,
                /* originY= */ 0f);
        assertEquals(View.CONTENT_SENSITIVITY_SENSITIVE, mContentContainer.getContentSensitivity());
        assertFalse(mNewTabAnimationLayout.isStartingToHide());
    }

    @Test
    public void testOnTabCreated_FromCollaborationBackgroundInGroup() {
        when(mNewTab.getLaunchType())
                .thenReturn(TabLaunchType.FROM_COLLABORATION_BACKGROUND_IN_GROUP);

        mNewTabAnimationLayout.onTabCreated(
                FAKE_TIME,
                NEW_TAB_ID,
                /* index= */ 1,
                CURRENT_TAB_ID,
                /* newIsIncognito= */ false,
                /* background= */ true,
                /* originX= */ 0f,
                /* originY= */ 0f);
        assertTrue(mNewTabAnimationLayout.isStartingToHide());

        mNewTabAnimationLayout.doneHiding();
        verify(mTabModel, never()).setIndex(anyInt(), anyInt());
    }

    @Test
    public void testOnTabCreated_tabCreatedInForeground() {
        LayoutTab[] layoutTabs = mNewTabAnimationLayout.getLayoutTabsToRender();
        assertNull(layoutTabs);
        assertNull(findChildView(NewForegroundTabAnimationHostView.class));

        mNewTabAnimationLayout.onTabCreated(
                FAKE_TIME,
                NEW_TAB_ID,
                /* index= */ 1,
                CURRENT_TAB_ID,
                /* newIsIncognito= */ false,
                /* background= */ false,
                /* originX= */ 0f,
                /* originY= */ 0f);

        layoutTabs = mNewTabAnimationLayout.getLayoutTabsToRender();
        assertEquals(2, layoutTabs.length);
        assertEquals(CURRENT_TAB_ID, layoutTabs[0].getId());
        assertEquals(NEW_TAB_ID, layoutTabs[1].getId());
        verify(mNewTabAnimationLayout, times(1)).forceAnimationToFinish();
        assertTrue(mNewTabAnimationLayout.isRunningAnimations());
        assertNotNull(findChildView(NewForegroundTabAnimationHostView.class));

        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(mNewTabAnimationLayout.isRunningAnimations());
        assertNull(findChildView(NewForegroundTabAnimationHostView.class));
        verify(mTabModelSelector).selectModel(false);
        assertTrue(mNewTabAnimationLayout.isStartingToHide());
    }

    @Test
    public void testOnTabCreated_tabCreatedInForeground_tabRemovedBeforeAnimationFinished() {
        mNewTabAnimationLayout.setNextTabIdForTesting(CURRENT_TAB_ID);
        mNewTabAnimationLayout.onTabCreated(
                FAKE_TIME,
                NEW_TAB_ID,
                /* index= */ 1,
                CURRENT_TAB_ID,
                /* newIsIncognito= */ true,
                /* background= */ false,
                /* originX= */ 0f,
                /* originY= */ 0f);

        assertTrue(mNewTabAnimationLayout.isRunningAnimations());
        assertNotNull(findChildView(NewForegroundTabAnimationHostView.class));

        // Simulate the new tab being closed/removed while the expand animation is in flight.
        when(mTabModel.getTabById(NEW_TAB_ID)).thenReturn(null);

        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(mNewTabAnimationLayout.isRunningAnimations());
        assertNull(findChildView(NewForegroundTabAnimationHostView.class));
        verify(mTabModelSelector, never()).selectModel(anyBoolean());
        assertTrue(mNewTabAnimationLayout.isStartingToHide());

        mNewTabAnimationLayout.doneHiding();
        verify(mTabModel, never()).setIndex(anyInt(), anyInt());
    }

    @Test
    public void testOnTabCreated_tabCreatedInForeground_topPadding() {
        when(mNewTab.isNativePage()).thenReturn(true);
        when(mNewTab.getNativePage()).thenReturn(mNtp);
        when(mNtp.supportsEdgeToEdgeOnTop()).thenReturn(true);
        when(mBrowserControlsManager.getContentOffset()).thenReturn(50);

        mNewTabAnimationLayout.onTabCreated(
                FAKE_TIME,
                NEW_TAB_ID,
                /* index= */ 1,
                CURRENT_TAB_ID,
                /* newIsIncognito= */ false,
                /* background= */ false,
                /* originX= */ 0f,
                /* originY= */ 0f);

        mNewTabAnimationLayout.updateSceneLayer(null, null, null, null, mBrowserControlsManager);

        assertEquals(
                "Top padding should be applied.", 150, getLastContentOffsetY(), MathUtils.EPSILON);
    }

    @Test
    @Config(qualifiers = "xhdpi")
    public void testUpdateSceneLayer_AddsRenderPosition() {
        // Arrange: a tab is created in the foreground, and the LayoutTab has a render position.
        // The render position is scaled with the density of the display.
        LayoutTab.resetDimensionConstants(mActivity);
        when(mBrowserControlsManager.getContentOffset()).thenReturn(50);
        mNewTabAnimationLayout.onTabCreated(
                FAKE_TIME,
                NEW_TAB_ID,
                /* index= */ 1,
                CURRENT_TAB_ID,
                /* newIsIncognito= */ false,
                /* background= */ false,
                /* originX= */ 0f,
                /* originY= */ 0f);
        LayoutTab layoutTab = mNewTabAnimationLayout.getLayoutTabsToRender()[0];
        layoutTab.set(LayoutTab.RENDER_X, 5);
        layoutTab.set(LayoutTab.RENDER_Y, 7);

        // Act: update the scene layer.
        mNewTabAnimationLayout.updateSceneLayer(
                /* viewport= */ null,
                /* contentViewport= */ null,
                /* tabContentManager= */ null,
                /* resourceManager= */ null,
                mBrowserControlsManager);

        // Assert: the live texture state and the background color of the layout tab are used for
        // the tab. The render position is added to the offsets of the tab.
        float dpToPx = mActivity.getResources().getDisplayMetrics().density;
        verify(mStaticTabSceneLayerJni)
                .updateTabLayer(
                        /* self= */ any(),
                        /* id= */ anyInt(),
                        /* canUseLiveLayer= */ eq(true),
                        /* backgroundColor= */ eq(Color.WHITE),
                        /* x= */ eq(5 * dpToPx),
                        /* y= */ eq(50 + 7 * dpToPx),
                        /* contentLayerOffsetToken= */ isNull());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testOnTabCreated_tabCreatedInForeground_bottomBarEnabled() {
        LayoutTab[] layoutTabs = mNewTabAnimationLayout.getLayoutTabsToRender();
        assertNull(layoutTabs);
        assertNull(findChildView(NewForegroundTabAnimationHostView.class));

        mNewTabAnimationLayout.onTabCreated(
                FAKE_TIME,
                NEW_TAB_ID,
                /* index= */ 1,
                CURRENT_TAB_ID,
                /* newIsIncognito= */ false,
                /* background= */ false,
                /* originX= */ 0f,
                /* originY= */ 0f);

        layoutTabs = mNewTabAnimationLayout.getLayoutTabsToRender();
        assertEquals(2, layoutTabs.length);
        assertEquals(CURRENT_TAB_ID, layoutTabs[0].getId());
        assertEquals(NEW_TAB_ID, layoutTabs[1].getId());
        verify(mNewTabAnimationLayout, times(1)).forceAnimationToFinish();
        assertTrue(mNewTabAnimationLayout.isRunningAnimations());
        assertNotNull(findChildView(NewForegroundTabAnimationHostView.class));

        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(mNewTabAnimationLayout.isRunningAnimations());
        assertNull(findChildView(NewForegroundTabAnimationHostView.class));
        verify(mTabModelSelector).selectModel(false);
        assertTrue(mNewTabAnimationLayout.isStartingToHide());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testOnTabCreated_NtpToWebPage_bottomToolbarCoordination() {
        // Configure bottom toolbar preference
        setToolbarPosition(/* onTop= */ false);

        // Transition: NTP (no bottom controls) -> Web (has bottom toolbar)
        // Setup old tab as regular NTP (toolbar is top)
        when(mCurrentTab.getUrl()).thenReturn(new GURL("chrome://newtab"));
        when(mCurrentTab.isIncognitoBranded()).thenReturn(false);

        // Setup new tab as regular web page (has bottom toolbar)
        when(mNewTab.getUrl()).thenReturn(new GURL("https://google.com"));
        when(mNewTab.isIncognitoBranded()).thenReturn(false);

        // Viewport of NTP is full screen
        mCompositorViewHolder.layout(0, 0, 1080, 1920);

        mNewTabAnimationLayout.onTabCreated(
                FAKE_TIME,
                NEW_TAB_ID,
                /* index= */ 1,
                CURRENT_TAB_ID,
                /* newIsIncognito= */ false,
                /* background= */ false,
                /* originX= */ 0f,
                /* originY= */ 0f);

        NewForegroundTabAnimationHostView hostView =
                findChildView(NewForegroundTabAnimationHostView.class);
        assertNotNull(hostView);

        Rect initialRect = hostView.getInitialRectForTesting();

        // Corner-anchored checks (107 due to left=-1, width=216 in test config)
        assertEquals(107, initialRect.centerX());
        // Starts at the top edge of the screen (-1 overlap)
        assertEquals(-1, initialRect.top);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testOnTabCreated_WebPageToNtp_bottomToolbarCoordination() {
        // Configure bottom toolbar preference
        setToolbarPosition(/* onTop= */ false);

        // Transition: Web (has bottom toolbar) -> NTP (no bottom controls)
        // Setup old tab as regular web page (has bottom toolbar)
        when(mCurrentTab.getUrl()).thenReturn(new GURL("https://google.com"));
        when(mCurrentTab.isIncognitoBranded()).thenReturn(false);

        // Setup new tab as regular NTP (toolbar is top)
        when(mNewTab.getUrl()).thenReturn(new GURL("chrome://newtab"));
        when(mNewTab.isIncognitoBranded()).thenReturn(false);

        int controlContainerHeight =
                mNewTabAnimationLayout
                        .getContext()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.control_container_height);

        // Viewport of Web page excludes bottom controls
        mCompositorViewHolder.layout(0, 0, 1080, 1920 - controlContainerHeight);

        mNewTabAnimationLayout.onTabCreated(
                FAKE_TIME,
                NEW_TAB_ID,
                /* index= */ 1,
                CURRENT_TAB_ID,
                /* newIsIncognito= */ false,
                /* background= */ false,
                /* originX= */ 0f,
                /* originY= */ 0f);

        NewForegroundTabAnimationHostView hostView =
                findChildView(NewForegroundTabAnimationHostView.class);
        assertNotNull(hostView);

        Rect initialRect = hostView.getInitialRectForTesting();

        // Corner-anchored checks (107 due to left=-1, width=216 in test config)
        assertEquals(107, initialRect.centerX());
        // Bottom of initialRect should start sitting on top of the bottom toolbar (1921 -
        // controlContainerHeight overlap)
        assertEquals(1921 - controlContainerHeight, initialRect.bottom);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testOnTabCreated_WebPageToNtp_bottomBarEnabledOnNtp_noViewportMismatch()
            throws Exception {
        // Transition: Web (has bottom bar + chin) -> NTP (has bottom bar + chin)
        // Setup old tab as regular web page (has bottom bar, does NOT support E2E)
        when(mCurrentTab.getUrl()).thenReturn(new GURL("https://google.com"));
        when(mCurrentTab.isIncognitoBranded()).thenReturn(false);
        when(mCurrentTab.isNativePage()).thenReturn(false);

        // Setup new tab as regular NTP (also has bottom bar, supports E2E)
        when(mNewTab.getUrl()).thenReturn(new GURL("chrome://newtab"));
        when(mNewTab.isIncognitoBranded()).thenReturn(false);
        when(mNewTab.isNativePage()).thenReturn(true);
        when(mNewTab.getNativePage()).thenReturn(mNtp);
        when(mNtp.supportsEdgeToEdgeOnBottom()).thenReturn(true);

        when(mEdgeToEdgeController.isDrawingToEdge()).thenReturn(true);
        int bottomChinHeight = 60;
        when(mEdgeToEdgeController.getSystemBottomInsetPx()).thenReturn(bottomChinHeight);

        int bottomBarHeight =
                BottomBarUtils.getBottomBarHeight(
                        mNewTabAnimationLayout.getContext(), /* isBottomOmniboxPresent= */ false);

        // Viewport of Web page excludes bottom controls and bottom chin
        mCompositorViewHolder.layout(0, 0, 1080, 1920 - bottomBarHeight - bottomChinHeight);

        mNewTabAnimationLayout.onTabCreated(
                FAKE_TIME,
                NEW_TAB_ID,
                /* index= */ 1,
                CURRENT_TAB_ID,
                /* newIsIncognito= */ false,
                /* background= */ false,
                /* originX= */ 0f,
                /* originY= */ 0f);

        NewForegroundTabAnimationHostView hostView =
                findChildView(NewForegroundTabAnimationHostView.class);
        assertNotNull(hostView);

        Rect initialRect = hostView.getInitialRectForTesting();

        // Symmetrical centering checks (539 due to -1px LTR left adjustment)
        assertEquals(539, initialRect.centerX());
        // Since both old and new tabs have bottom bar and bottom chin, no coordinate shifts are
        // applied (Diff = 0)
        assertEquals(1921 - bottomBarHeight - bottomChinHeight, initialRect.bottom);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testOnTabCreated_WebPageToNtp_bottomBarAndBottomToolbar() {
        // Configure bottom toolbar preference
        setToolbarPosition(/* onTop= */ false);

        // Transition: Web (has bottom bar with top padding removed + bottom toolbar) -> NTP (has
        // bottom bar with top padding restored, no bottom toolbar)
        when(mCurrentTab.getUrl()).thenReturn(new GURL("https://google.com"));
        when(mCurrentTab.isIncognitoBranded()).thenReturn(false);

        when(mNewTab.getUrl()).thenReturn(new GURL("chrome://newtab"));
        when(mNewTab.isIncognitoBranded()).thenReturn(false);

        int bottomBarHeightWithBottomOmnibox =
                BottomBarUtils.getBottomBarHeight(
                        mNewTabAnimationLayout.getContext(), /* isBottomOmniboxPresent= */ true);
        int controlContainerHeight =
                mNewTabAnimationLayout
                        .getContext()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.control_container_height);
        int totalBottomControlsHeight = bottomBarHeightWithBottomOmnibox + controlContainerHeight;

        mCompositorViewHolder.layout(0, 0, 1080, 1920 - totalBottomControlsHeight);

        mNewTabAnimationLayout.onTabCreated(
                FAKE_TIME,
                NEW_TAB_ID,
                /* index= */ 1,
                CURRENT_TAB_ID,
                /* newIsIncognito= */ false,
                /* background= */ false,
                /* originX= */ 0f,
                /* originY= */ 0f);

        NewForegroundTabAnimationHostView hostView =
                findChildView(NewForegroundTabAnimationHostView.class);
        assertNotNull(hostView);

        Rect initialRect = hostView.getInitialRectForTesting();

        assertEquals(1921 - totalBottomControlsHeight, initialRect.bottom);
    }

    @Test
    public void testOnTabCreated_tabCreatedInBackground() {
        LayoutTab[] layoutTabs = mNewTabAnimationLayout.getLayoutTabsToRender();
        assertNull(layoutTabs);
        assertNull(findChildView(NewBackgroundTabAnimationHostView.class));

        mNewTabAnimationLayout.onTabCreated(
                FAKE_TIME,
                NEW_TAB_ID,
                /* index= */ 1,
                CURRENT_TAB_ID,
                /* newIsIncognito= */ false,
                /* background= */ true,
                /* originX= */ 0f,
                /* originY= */ 0f);

        layoutTabs = mNewTabAnimationLayout.getLayoutTabsToRender();
        assertEquals(1, layoutTabs.length);
        assertEquals(CURRENT_TAB_ID, layoutTabs[0].getId());
        verify(mNewTabAnimationLayout, times(1)).forceAnimationToFinish();
        assertTrue(mNewTabAnimationLayout.isStartingToHide());
        assertEquals(1, mBrowserVisibilityDelegate.showControlsPersistentCallCount);
        assertThat(mBrowserVisibilityDelegate.get()).isEqualTo(BrowserControlsState.SHOWN);
        assertNotNull(findChildView(NewBackgroundTabAnimationHostView.class));

        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(findChildView(NewBackgroundTabAnimationHostView.class));
        verify(mTabModelSelector, never()).selectModel(false);
        assertEquals(1, mBrowserVisibilityDelegate.releasePersistentShowingTokenCallCount);
        assertThat(mBrowserVisibilityDelegate.get()).isEqualTo(BrowserControlsState.BOTH);
    }

    @Test
    public void testOnTabCreated_tabCreatedInBackground_forceHidingImmediatelyIfNeeded() {
        mNewTabAnimationLayout.onTabCreated(
                FAKE_TIME,
                NEW_TAB_ID,
                /* index= */ 1,
                CURRENT_TAB_ID,
                /* newIsIncognito= */ false,
                /* background= */ true,
                /* originX= */ 0f,
                /* originY= */ 0f);
        assertTrue(
                "Layout should be starting to hide, but not hidden.",
                mNewTabAnimationLayout.isStartingToHide());

        setNtp();
        mNewTabAnimationLayout.onTabCreated(
                FAKE_TIME,
                NEW_TAB_ID,
                /* index= */ 1,
                CURRENT_TAB_ID,
                /* newIsIncognito= */ false,
                /* background= */ true,
                /* originX= */ 0f,
                /* originY= */ 0f);
        assertFalse(
                "Layout should have immediately hidden.",
                mNewTabAnimationLayout.isStartingToHide());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testOnTabCreated_tabCreatedInBackground_ntpToken() {
        setNtp();
        mNewTabAnimationLayout.onTabCreated(
                FAKE_TIME,
                NEW_TAB_ID,
                /* index= */ 1,
                CURRENT_TAB_ID,
                /* newIsIncognito= */ false,
                /* background= */ true,
                /* originX= */ 0f,
                /* originY= */ 0f);

        assertEquals(0, mBrowserVisibilityDelegate.showControlsPersistentCallCount);

        RobolectricUtil.runAllBackgroundAndUi();

        assertThat(mBrowserVisibilityDelegate.get()).isEqualTo(BrowserControlsState.BOTH);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testOnTabCreated_tabCreatedInBackground_ntp_bottomBarEnabled() {
        setNtp();
        when(mNtp.supportsEdgeToEdgeOnTop()).thenReturn(true);
        mNewTabAnimationLayout.onTabCreated(
                FAKE_TIME,
                NEW_TAB_ID,
                /* index= */ 1,
                CURRENT_TAB_ID,
                /* newIsIncognito= */ false,
                /* background= */ true,
                /* originX= */ 0f,
                /* originY= */ 0f);

        assertEquals(1, mBrowserVisibilityDelegate.showControlsPersistentCallCount);
        verify(mBrowserControlsManager).showAndroidControls(false);
        assertThat(mBrowserVisibilityDelegate.get()).isEqualTo(BrowserControlsState.SHOWN);

        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(1, mBrowserVisibilityDelegate.releasePersistentShowingTokenCallCount);
        assertThat(mBrowserVisibilityDelegate.get()).isEqualTo(BrowserControlsState.BOTH);
    }

    @Test
    public void testOnTabCreated_tabCreatedInBackground_animationHaltToken() {
        mNewTabAnimationLayout.onTabCreated(
                FAKE_TIME,
                NEW_TAB_ID,
                /* index= */ 1,
                CURRENT_TAB_ID,
                /* newIsIncognito= */ false,
                /* background= */ true,
                /* originX= */ 0f,
                /* originY= */ 0f);

        assertThat(mBrowserVisibilityDelegate.get()).isEqualTo(BrowserControlsState.SHOWN);

        // Halt animation with second animation
        mNewTabAnimationLayout.onTabCreated(
                FAKE_TIME,
                NEW_TAB_ID,
                /* index= */ 1,
                CURRENT_TAB_ID,
                /* newIsIncognito= */ false,
                /* background= */ true,
                /* originX= */ 0f,
                /* originY= */ 0f);

        assertThat(mBrowserVisibilityDelegate.get()).isEqualTo(BrowserControlsState.SHOWN);

        RobolectricUtil.runAllBackgroundAndUi();

        assertThat(mBrowserVisibilityDelegate.get()).isEqualTo(BrowserControlsState.BOTH);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testTopInsetObserverRegistrationAndDestroy() {
        createUnspiedLayout();
        verify(mTopInsetProvider, never()).addObserver(any());
        ArgumentCaptor<EdgeToEdgeSupplier.ChangeObserver> captor =
                ArgumentCaptor.forClass(EdgeToEdgeSupplier.ChangeObserver.class);
        verify(mEdgeToEdgeController).registerObserver(captor.capture());
        assertTrue(mEdgeToEdgeControllerSupplier.hasObservers());

        EdgeToEdgeController newController = mock(EdgeToEdgeController.class);
        when(newController.getSystemTopInsetPx()).thenReturn(120);
        mEdgeToEdgeControllerSupplier.set(newController);

        verify(mEdgeToEdgeController).unregisterObserver(captor.getValue());
        verify(newController).registerObserver(captor.getValue());
        verify(newController).getSystemTopInsetPx();

        mNewTabAnimationLayout.destroy();

        verify(newController).unregisterObserver(captor.getValue());
        assertFalse(mEdgeToEdgeControllerSupplier.hasObservers());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testTopInsetObserverRegistrationAndDestroy_refactorDisabled() {
        verify(mEdgeToEdgeController, never()).registerObserver(any());
        assertFalse(mEdgeToEdgeControllerSupplier.hasObservers());
        ArgumentCaptor<TopInsetProvider.Observer> captor =
                ArgumentCaptor.forClass(TopInsetProvider.Observer.class);
        verify(mTopInsetProvider).addObserver(captor.capture());

        mNewTabAnimationLayout.destroy();

        verify(mTopInsetProvider).removeObserver(captor.getValue());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testOnTabCreated_tabCreatedInForeground_dynamicTopInsetUpdate() {
        NewTabAnimationLayout layout = createUnspiedLayout();
        when(mNewTab.isNativePage()).thenReturn(true);
        when(mNewTab.getNativePage()).thenReturn(mNtp);
        when(mNtp.supportsEdgeToEdgeOnTop()).thenReturn(true);
        when(mBrowserControlsManager.getContentOffset()).thenReturn(50);

        notifyTopInsetChange(/* newInset= */ 64, /* isDrawingToEdge= */ false);

        layout.onTabCreated(
                FAKE_TIME,
                NEW_TAB_ID,
                /* index= */ 1,
                CURRENT_TAB_ID,
                /* newIsIncognito= */ false,
                /* background= */ false,
                /* originX= */ 0f,
                /* originY= */ 0f);
        layout.updateSceneLayer(null, null, null, null, mBrowserControlsManager);

        assertEquals(
                "Updated top inset (64) should be added to content offset (50).",
                114,
                getLastContentOffsetY(),
                MathUtils.EPSILON);

        RobolectricUtil.runAllBackgroundAndUi();

        notifyTopInsetChange(/* newInset= */ 0, /* isDrawingToEdge= */ false);

        layout.onTabCreated(
                FAKE_TIME,
                NEW_TAB_ID,
                /* index= */ 1,
                CURRENT_TAB_ID,
                /* newIsIncognito= */ false,
                /* background= */ false,
                /* originX= */ 0f,
                /* originY= */ 0f);
        layout.updateSceneLayer(null, null, null, null, mBrowserControlsManager);

        assertEquals(
                "Zero top inset should leave content offset unchanged.",
                50,
                getLastContentOffsetY(),
                MathUtils.EPSILON);

        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testOnTabCreated_tabCreatedInForeground_e2eToNonE2eAdjustsFinalRectBottom() {
        setToolbarPosition(/* onTop= */ true);
        NewTabAnimationLayout layout = createUnspiedLayout();

        // Setup old tab as customized E2E NTP.
        when(mCurrentTab.getUrl()).thenReturn(new GURL("chrome://newtab"));
        when(mCurrentTab.isIncognitoBranded()).thenReturn(false);
        when(mCurrentTab.isNativePage()).thenReturn(true);
        when(mCurrentTab.getNativePage()).thenReturn(mNtp);
        when(mNtp.supportsEdgeToEdgeOnTop()).thenReturn(true);

        // Setup new tab as a regular non-E2E web page.
        when(mNewTab.getUrl()).thenReturn(new GURL("https://google.com"));
        when(mNewTab.isIncognitoBranded()).thenReturn(false);
        when(mNewTab.isNativePage()).thenReturn(false);

        // Even when not actively drawing/consuming top edge, updated raw systemTopInset (80) must
        // be retained for E2E -> non-E2E rect calculations.
        notifyTopInsetChange(/* newInset= */ 80, /* isDrawingToEdge= */ false);

        mCompositorViewHolder.layout(0, 0, 1080, 1920);

        layout.onTabCreated(
                FAKE_TIME,
                NEW_TAB_ID,
                /* index= */ 1,
                CURRENT_TAB_ID,
                /* newIsIncognito= */ false,
                /* background= */ false,
                /* originX= */ 0f,
                /* originY= */ 0f);

        NewForegroundTabAnimationHostView hostView =
                findChildView(NewForegroundTabAnimationHostView.class);
        assertNotNull(hostView);

        Rect initialRect = hostView.getInitialRectForTesting();
        assertEquals(-1, initialRect.top);
        // finalRect starts as (-1, -1, 1080, 1920); E2E -> non-E2E subtracts mSystemTopInset (80)
        // from finalRect.bottom -> (-1, -1, 1080, 1840), giving height = 1841 and initialHeight =
        // Math.round(1841 * 0.2f) = 368 (vs 364 for initial 100, or 384 if unadjusted).
        assertEquals(368, initialRect.height());
        assertEquals(367, initialRect.bottom);

        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testOnTabCreated_noTopInsetProviderOrController_noAdjustmentUntilSupplied() {
        TransitiveTopInsetProvider lateTopInsetProvider = new TransitiveTopInsetProvider();
        SettableMonotonicObservableSupplier<EdgeToEdgeController> lateControllerSupplier =
                ObservableSuppliers.createMonotonic();
        NewTabAnimationLayout layout =
                createUnspiedLayout(lateTopInsetProvider, lateControllerSupplier);

        when(mNewTab.isNativePage()).thenReturn(true);
        when(mNewTab.getNativePage()).thenReturn(mNtp);
        when(mNtp.supportsEdgeToEdgeOnTop()).thenReturn(true);
        when(mBrowserControlsManager.getContentOffset()).thenReturn(50);

        layout.onTabCreated(
                FAKE_TIME,
                NEW_TAB_ID,
                /* index= */ 1,
                CURRENT_TAB_ID,
                /* newIsIncognito= */ false,
                /* background= */ false,
                /* originX= */ 0f,
                /* originY= */ 0f);
        layout.updateSceneLayer(null, null, null, null, mBrowserControlsManager);

        assertEquals(
                "No top padding should be applied before provider/controller is available.",
                50,
                getLastContentOffsetY(),
                MathUtils.EPSILON);

        RobolectricUtil.runAllBackgroundAndUi();

        // Supply the controller asynchronously and verify initial top inset syncs.
        lateControllerSupplier.set(mEdgeToEdgeController);

        layout.onTabCreated(
                FAKE_TIME,
                NEW_TAB_ID,
                /* index= */ 1,
                CURRENT_TAB_ID,
                /* newIsIncognito= */ false,
                /* background= */ false,
                /* originX= */ 0f,
                /* originY= */ 0f);
        layout.updateSceneLayer(null, null, null, null, mBrowserControlsManager);

        assertEquals(
                "Initial system top inset (100) should sync once supplier/provider is populated.",
                150,
                getLastContentOffsetY(),
                MathUtils.EPSILON);

        RobolectricUtil.runAllBackgroundAndUi();
    }

    // Constructor-registered observer lambdas capture the pre-spy() instance, so dynamic observer
    // updates would mutate the original instance rather than the Mockito.spy shallow copy created
    // in onActivity(). Tests that dynamically update top-inset/controller observers need an
    // unspied layout.
    private NewTabAnimationLayout createUnspiedLayout() {
        return createUnspiedLayout(mTransitiveTopInsetProvider, mEdgeToEdgeControllerSupplier);
    }

    private NewTabAnimationLayout createUnspiedLayout(
            TopInsetProvider topInsetProvider,
            SettableMonotonicObservableSupplier<EdgeToEdgeController> controllerSupplier) {
        mNewTabAnimationLayout.destroy();
        clearInvocations(mTopInsetProvider, mEdgeToEdgeController);
        mNewTabAnimationLayout =
                new NewTabAnimationLayout(
                        mActivity,
                        mUpdateHost,
                        mRenderHost,
                        mLayoutStateProvider,
                        mContentContainer,
                        mCompositorViewHolder,
                        mAnimationHostView,
                        mToolbarManager,
                        mBrowserControlsManager,
                        mScrimVisibilitySupplier,
                        topInsetProvider,
                        controllerSupplier);
        mNewTabAnimationLayout.setTabModelSelector(mTabModelSelector);
        mNewTabAnimationLayout.setTabContentManager(mTabContentManager);
        mNewTabAnimationLayout.onFinishNativeInitialization();
        mNewTabAnimationLayout.setRunOnNextLayoutImmediatelyForTesting(true);
        return mNewTabAnimationLayout;
    }

    /** Returns the y-offset in px that the layout last passed to the native scene layer. */
    private float getLastContentOffsetY() {
        ArgumentCaptor<Float> yCaptor = ArgumentCaptor.forClass(Float.class);
        verify(mStaticTabSceneLayerJni, atLeastOnce())
                .updateTabLayer(
                        any(),
                        anyInt(),
                        anyBoolean(),
                        anyInt(),
                        anyFloat(),
                        yCaptor.capture(),
                        any());
        return yCaptor.getValue();
    }

    private void notifyTopInsetChange(int newInset, boolean isDrawingToEdge) {
        ArgumentCaptor<EdgeToEdgeSupplier.ChangeObserver> captor =
                ArgumentCaptor.forClass(EdgeToEdgeSupplier.ChangeObserver.class);
        verify(mEdgeToEdgeController).registerObserver(captor.capture());
        when(mEdgeToEdgeController.getSystemTopInsetPx()).thenReturn(newInset);
        captor.getValue()
                .onToEdgeChange(
                        /* bottomInset= */ 0, isDrawingToEdge, /* isPageOptInToEdge= */ false);
    }

    private <T extends View> T findChildView(Class<T> clazz) {
        for (int i = 0; i < mAnimationHostView.getChildCount(); i++) {
            View child = mAnimationHostView.getChildAt(i);
            if (clazz.isInstance(child)) {
                return clazz.cast(child);
            }
        }
        return null;
    }

    private void setNtp() {
        when(mCurrentTab.getUrl()).thenReturn(new GURL("chrome://newtab"));
        when(mCurrentTab.getNativePage()).thenReturn(mNtp);
    }

    private void setToolbarPosition(boolean onTop) {
        ChromeSharedPreferences.getInstance()
                .writeInt(
                        ChromePreferenceKeys.TOOLBAR_TOP_ANCHORED,
                        onTop
                                ? ToolbarPositionAndSource.TOP_SETTINGS
                                : ToolbarPositionAndSource.BOTTOM_SETTINGS);
        ToolbarPositionController.resetCachedToolbarConfigurationForTesting();
    }
}
