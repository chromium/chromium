// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.fullscreen;

import static androidx.test.espresso.matcher.ViewMatchers.assertThat;

import static org.hamcrest.Matchers.greaterThan;
import static org.hamcrest.Matchers.lessThan;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyFloat;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.argThat;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeast;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.animation.ValueAnimator;
import android.app.Activity;
import android.view.View;
import android.view.animation.PathInterpolator;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.MathUtils;
import org.chromium.base.UserDataHost;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.cc.input.BrowserControlsOffsetTags;
import org.chromium.cc.input.BrowserControlsSnapHintAction;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ActivityTabProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsOffsetTagsInfo;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.browser_controls.BrowserStateBrowserControlsVisibilityDelegate;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.multiwindow.MultiWindowModeStateDispatcher;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabBrowserControlsConstraintsHelper;
import org.chromium.chrome.browser.tab.TabBrowserControlsConstraintsHelperJni;
import org.chromium.chrome.browser.tab.TabBrowserControlsOffsetHelper;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabDelegateFactory;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tab.TabTestUtils;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.toolbar.ControlContainer;
import org.chromium.chrome.browser.ui.native_page.NativePage;
import org.chromium.components.browser_ui.util.BrowserControlsVisibilityDelegate;
import org.chromium.components.embedder_support.view.ContentView;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.BrowserControlsOffsetTagDefinitions;
import org.chromium.ui.OffsetTagConstraints;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.util.TokenHolder;

import java.util.Collections;
import java.util.concurrent.TimeUnit;

/** Unit tests for {@link BrowserControlsManager}. */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
public class BrowserControlsManagerUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    // Since these tests don't depend on the heights being pixels, we can use these as dpi directly.
    private static final int TOOLBAR_HEIGHT = 56;
    private static final int EXTRA_TOP_CONTROL_HEIGHT = 20;
    private static final int TOOLBAR_HAIRLINE_HEIGHT = 5;
    // Shorter than the toolbar, so that moving the toolbar to the top hides the bottom controls by
    // more than their height.
    private static final int BOTTOM_CHIN_HEIGHT = 20;

    @Mock private ControlContainer mControlContainer;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private BrowserControlsStateProvider.Observer mBrowserControlsStateProviderObserver;
    @Mock private Tab mTab;
    @Mock private TabModel mTabModel;
    @Mock private TabBrowserControlsOffsetHelper mTabBrowserControlsOffsetHelper;
    @Mock private MultiWindowModeStateDispatcher mMultiWindowModeStateDispatcher;
    @Mock private WebContents mWebContents;
    @Mock private TabBrowserControlsConstraintsHelper.Natives mConstraintsHelperJni;

    private @Captor ArgumentCaptor<TabModelObserver> mTabModelObserverCaptor;
    private @Captor ArgumentCaptor<TabObserver> mTabObserverCaptor;

    private Activity mActivity;
    private View mContainerView;
    private ContentView mContentView;
    private final UserDataHost mUserDataHost = new UserDataHost();
    private WindowAndroid mWindowAndroid;
    private final ActivityTabProvider mActivityTabProvider = new ActivityTabProvider();
    private BrowserControlsManager mBrowserControlsManager;
    private BrowserStateBrowserControlsVisibilityDelegate mControlsDelegate;

    private InOrder mWebContentsInOrder;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mContainerView = new View(mActivity);
        mActivity.setContentView(mContainerView);
        RobolectricUtil.runAllBackgroundAndUi();
        mContentView = ContentView.createContentView(mActivity, /* webContents= */ null);
        when(mControlContainer.getView()).thenReturn(mContainerView);

        mUserDataHost.setUserData(
                TabBrowserControlsOffsetHelper.USER_DATA_KEY, mTabBrowserControlsOffsetHelper);
        when(mTabModel.iterator()).thenAnswer(inv -> Collections.emptyList().iterator());
        when(mTabModelSelector.getModels()).thenReturn(Collections.singletonList(mTabModel));
        when(mTabModelSelector.getCurrentTabModelSupplier())
                .thenReturn(ObservableSuppliers.createMonotonic(mTabModel));
        when(mTabModel.getComprehensiveModel()).thenReturn(mTabModel);

        BrowserControlsManager browserControlsManager =
                new BrowserControlsManager(
                        mActivity,
                        BrowserControlsStateProvider.ControlsPosition.TOP,
                        mMultiWindowModeStateDispatcher);
        mBrowserControlsManager = spy(browserControlsManager);
        mBrowserControlsManager.initialize(
                mControlContainer,
                mActivityTabProvider,
                mTabModelSelector,
                R.dimen.control_container_height);
        mControlsDelegate = mBrowserControlsManager.getBrowserVisibilityDelegate();
        mBrowserControlsManager.addObserver(mBrowserControlsStateProviderObserver);
        // With CIB, moving the controls tells the renderer, which needs native.
        TabBrowserControlsConstraintsHelperJni.setInstanceForTesting(mConstraintsHelperJni);
        mWebContentsInOrder = inOrder(mWebContents);
    }

    private void remakeWithoutSpy() {
        mBrowserControlsManager.destroy();
        mBrowserControlsManager =
                new BrowserControlsManager(
                        mActivity,
                        BrowserControlsStateProvider.ControlsPosition.TOP,
                        mMultiWindowModeStateDispatcher);
        mBrowserControlsManager.initialize(
                mControlContainer,
                mActivityTabProvider,
                mTabModelSelector,
                R.dimen.control_container_height);
        mBrowserControlsManager.addObserver(mBrowserControlsStateProviderObserver);
        mControlsDelegate = mBrowserControlsManager.getBrowserVisibilityDelegate();

        // TabBrowserControlsOffsetHelper casts to TabImpl which is package private, mock instead.
        mUserDataHost.setUserData(
                TabBrowserControlsOffsetHelper.USER_DATA_KEY, mTabBrowserControlsOffsetHelper);
    }

    private void attachActiveTab() {
        when(mTab.isUserInteractable()).thenReturn(true);
        when(mTab.isInitialized()).thenReturn(true);
        when(mTab.getUserDataHost()).thenReturn(mUserDataHost);
        when(mTab.getContentView()).thenReturn(mContentView);
        notifyAddTab(mTab);
        mActivityTabProvider.setForTesting(mTab);
    }

    /**
     * Creates a tab with a real {@link TabBrowserControlsConstraintsHelper}, whose constraints come
     * from {@code constraintsDelegate}. Destroy it with {@link #destroyTab(MockTab)}.
     */
    private MockTab createTabWithConstraints(
            BrowserControlsVisibilityDelegate constraintsDelegate, boolean isUserInteractable) {
        TabTestUtils.mockTabJni();
        TabDelegateFactory delegateFactory = mock(TabDelegateFactory.class);
        when(delegateFactory.createBrowserControlsVisibilityDelegate(any()))
                .thenReturn(constraintsDelegate);
        MockTab tab =
                new MockTab(1, mock(Profile.class)) {
                    @Override
                    public ContentView getContentView() {
                        return mContentView;
                    }

                    @Override
                    public boolean isUserInteractable() {
                        return isUserInteractable;
                    }

                    @Override
                    public boolean isHidden() {
                        return false;
                    }

                    @Override
                    public void willShowBrowserControls() {}
                };
        tab.setWebContentsOverrideForTesting(mWebContents);
        // Use the mocked offsets helper, like the tests that use mTab.
        tab.getUserDataHost()
                .setUserData(
                        TabBrowserControlsOffsetHelper.USER_DATA_KEY,
                        mTabBrowserControlsOffsetHelper);
        TabBrowserControlsConstraintsHelper.createForTab(tab);
        mWindowAndroid = new WindowAndroid(mActivity, /* occlusionTrackingAllowed= */ false);
        tab.updateAttachment(mWindowAndroid, delegateFactory);
        tab.setIsInitialized(true);
        TabBrowserControlsConstraintsHelper.updateVisibilityDelegate(tab);
        return tab;
    }

    private void destroyTab(MockTab tab) {
        tab.destroy();
        mWindowAndroid.destroy();
        ShadowLooper.runUiThreadTasks();
    }

    private void stubTabWithUserData() {
        when(mBrowserControlsManager.getTab()).thenReturn(mTab);
        when(mTab.getUserDataHost()).thenReturn(mUserDataHost);
    }

    private void stubInteractableTab() {
        stubTabWithUserData();
        when(mTab.isUserInteractable()).thenReturn(true);
    }

    private void notifyAddTab(Tab tab) {
        verify(mTabModel, atLeast(1)).addObserver(mTabModelObserverCaptor.capture());
        for (TabModelObserver observer : mTabModelObserverCaptor.getAllValues()) {
            observer.didAddTab(
                    tab,
                    TabLaunchType.FROM_LINK,
                    TabCreationState.LIVE_IN_FOREGROUND,
                    /* markedForSelection= */ false);
        }
    }

    private void notifyContentViewScrollingStateChanged(boolean scrolling) {
        verify(mTab, atLeast(1)).addObserver(mTabObserverCaptor.capture());
        for (TabObserver observer : mTabObserverCaptor.getAllValues()) {
            observer.onContentViewScrollingStateChanged(scrolling);
        }
    }

    private void notifyBrowserControlsOffsetChanged(
            int topControlsOffsetY, int bottomControlsOffsetY) {
        verify(mTab, atLeast(1)).addObserver(mTabObserverCaptor.capture());
        for (TabObserver observer : mTabObserverCaptor.getAllValues()) {
            observer.onBrowserControlsOffsetChanged(
                    mTab,
                    topControlsOffsetY,
                    bottomControlsOffsetY,
                    /* contentOffsetY= */ 0,
                    /* topControlsMinHeightOffsetY= */ 0,
                    /* bottomControlsMinHeightOffsetY= */ 0);
        }
    }

    /** Simulates a renderer offset report for {@link #mTab} with no bottom controls movement. */
    private void simulateRendererOffsets(
            int topControlsOffset, int contentOffset, int topControlsMinHeightOffset) {
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsOffsetChanged(
                        mTab,
                        topControlsOffset,
                        /* bottomControlsOffsetY= */ 0,
                        contentOffset,
                        topControlsMinHeightOffset,
                        /* bottomControlsMinHeightOffsetY= */ 0);
    }

    private void assertTopControlsFullyShown(int topControlsHeight, int topControlsMinHeight) {
        assertEquals(
                "Content offset should equal the top controls height.",
                topControlsHeight,
                mBrowserControlsManager.getContentOffset());
        assertEquals(
                "Top controls should not be scrolled.",
                0,
                mBrowserControlsManager.getTopControlOffset());
        assertEquals(
                "Min-height offset should equal the min-height.",
                topControlsMinHeight,
                mBrowserControlsManager.getTopControlsMinHeightOffset());
    }

    @Test
    public void testInitialTopControlsHeight() {
        assertEquals(
                "Wrong initial top controls height.",
                TOOLBAR_HEIGHT,
                mBrowserControlsManager.getTopControlsHeight());
    }

    @Test
    public void testListenersNotifiedOfTopControlsHeightChange() {
        stubInteractableTab();
        when(mTab.isInitialized()).thenReturn(true);
        final int topControlsHeight = TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT;
        final int topControlsMinHeight = EXTRA_TOP_CONTROL_HEIGHT;
        mBrowserControlsManager.setTopControlsHeight(topControlsHeight, topControlsMinHeight);
        verify(mBrowserControlsStateProviderObserver)
                .onTopControlsHeightChanged(topControlsHeight, topControlsMinHeight);
    }

    @Test
    public void testBrowserDrivenHeightIncreaseAnimation() {
        final int topControlsHeight = TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT;
        final int topControlsMinHeight = EXTRA_TOP_CONTROL_HEIGHT;

        // Simulate that we can't animate native browser controls.
        when(mBrowserControlsManager.getTab()).thenReturn(null);
        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);
        mBrowserControlsManager.setTopControlsHeight(topControlsHeight, topControlsMinHeight);

        assertNotEquals(
                "Min-height offset shouldn't immediately change.",
                topControlsMinHeight,
                mBrowserControlsManager.getTopControlsMinHeightOffset());
        assertNotNull(
                "Animator should be initialized.",
                mBrowserControlsManager.getControlsAnimatorForTesting());

        for (long time = 50;
                time < mBrowserControlsManager.getControlsAnimationDurationMsForTesting();
                time += 50) {
            int previousMinHeightOffset = mBrowserControlsManager.getTopControlsMinHeightOffset();
            int previousContentOffset = mBrowserControlsManager.getContentOffset();
            mBrowserControlsManager.getControlsAnimatorForTesting().setCurrentPlayTime(time);
            assertThat(
                    mBrowserControlsManager.getTopControlsMinHeightOffset(),
                    greaterThan(previousMinHeightOffset));
            assertThat(
                    mBrowserControlsManager.getContentOffset(), greaterThan(previousContentOffset));
        }

        mBrowserControlsManager.getControlsAnimatorForTesting().end();
        assertEquals(
                "Min-height offset should be equal to min-height after animation.",
                topControlsMinHeight,
                mBrowserControlsManager.getTopControlsMinHeightOffset());
        assertEquals(
                "Content offset should be equal to controls height after animation.",
                topControlsHeight,
                mBrowserControlsManager.getContentOffset());
        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
    }

    @Test
    public void testBrowserDrivenHeightDecreaseAnimation() {
        // Simulate that we can't animate native browser controls.
        when(mBrowserControlsManager.getTab()).thenReturn(null);

        mBrowserControlsManager.setTopControlsHeight(
                TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT, EXTRA_TOP_CONTROL_HEIGHT);

        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);
        mBrowserControlsManager.setTopControlsHeight(TOOLBAR_HEIGHT, 0);

        assertNotEquals(
                "Min-height offset shouldn't immediately change.",
                0,
                mBrowserControlsManager.getTopControlsMinHeightOffset());
        assertNotNull(
                "Animator should be initialized.",
                mBrowserControlsManager.getControlsAnimatorForTesting());

        for (long time = 50;
                time < mBrowserControlsManager.getControlsAnimationDurationMsForTesting();
                time += 50) {
            int previousMinHeightOffset = mBrowserControlsManager.getTopControlsMinHeightOffset();
            int previousContentOffset = mBrowserControlsManager.getContentOffset();
            mBrowserControlsManager.getControlsAnimatorForTesting().setCurrentPlayTime(time);
            assertThat(
                    mBrowserControlsManager.getTopControlsMinHeightOffset(),
                    lessThan(previousMinHeightOffset));
            assertThat(mBrowserControlsManager.getContentOffset(), lessThan(previousContentOffset));
        }

        mBrowserControlsManager.getControlsAnimatorForTesting().end();
        assertEquals(
                "Min-height offset should be equal to the min-height after animation.",
                mBrowserControlsManager.getTopControlsMinHeight(),
                mBrowserControlsManager.getTopControlsMinHeightOffset());
        assertEquals(
                "Content offset should be equal to controls height after animation.",
                mBrowserControlsManager.getTopControlsHeight(),
                mBrowserControlsManager.getContentOffset());
        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
    }

    @Test
    public void testRendererDrivenHeightIncreaseAnimation() {
        remakeWithoutSpy();
        attachActiveTab();

        when(mTab.getWebContents()).thenReturn(mWebContents);
        when(mControlContainer.getToolbarHairlineHeight()).thenReturn(TOOLBAR_HAIRLINE_HEIGHT);

        final int newHeight = TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT;
        final int newMinHeight = EXTRA_TOP_CONTROL_HEIGHT;
        OffsetTagConstraints expectedTopConstraints = null;
        OffsetTagConstraints expectedContentConstraints = null;
        OffsetTagConstraints expectedBottomConstraints = null;

        // Start height increase animation for top controls
        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);
        mBrowserControlsManager.setTopControlsHeight(newHeight, newMinHeight);
        expectedTopConstraints =
                new OffsetTagConstraints(0, 0, -(newHeight + TOOLBAR_HAIRLINE_HEIGHT), 0);
        expectedContentConstraints = new OffsetTagConstraints(0, 0, -newHeight, 0);
        verifyUpdateOffsetTagDefinitions(
                expectedTopConstraints, expectedContentConstraints, expectedBottomConstraints);

        // Simulate offset update from renderer for end of animation.
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsOffsetChanged(mTab, 0, 0, 0, newMinHeight, 0);
        float scrollableHeight = newHeight - newMinHeight;
        expectedTopConstraints =
                new OffsetTagConstraints(0, 0, -(scrollableHeight + TOOLBAR_HAIRLINE_HEIGHT), 0);
        expectedContentConstraints = new OffsetTagConstraints(0, 0, -scrollableHeight, 0);
        verifyUpdateOffsetTagDefinitions(
                expectedTopConstraints, expectedContentConstraints, expectedBottomConstraints);

        // Start height increase animation for bottom controls
        mBrowserControlsManager.setBottomControlsAdditionalHeight(TOOLBAR_HAIRLINE_HEIGHT);
        mBrowserControlsManager.setBottomControlsHeight(newHeight, newMinHeight);
        expectedBottomConstraints =
                new OffsetTagConstraints(0, 0, 0, newHeight + TOOLBAR_HAIRLINE_HEIGHT);
        verifyUpdateOffsetTagDefinitions(
                expectedTopConstraints, expectedContentConstraints, expectedBottomConstraints);

        // Simulate offset update from renderer for end of animation.
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsOffsetChanged(mTab, 0, 0, 0, 0, newMinHeight);
        expectedBottomConstraints =
                new OffsetTagConstraints(0, 0, 0, scrollableHeight + TOOLBAR_HAIRLINE_HEIGHT);
        verifyUpdateOffsetTagDefinitions(
                expectedTopConstraints, expectedContentConstraints, expectedBottomConstraints);
    }

    @Test
    public void testRendererDrivenHeightDecreaseAnimation() {
        remakeWithoutSpy();
        attachActiveTab();

        when(mTab.getWebContents()).thenReturn(mWebContents);
        when(mControlContainer.getToolbarHairlineHeight()).thenReturn(TOOLBAR_HAIRLINE_HEIGHT);

        final int fullHeight = TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT;
        final int minHeight = EXTRA_TOP_CONTROL_HEIGHT;
        OffsetTagConstraints expectedTopConstraints = null;
        OffsetTagConstraints expectedContentConstraints = null;
        OffsetTagConstraints expectedBottomConstraints = null;

        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);
        mBrowserControlsManager.setBottomControlsAdditionalHeight(TOOLBAR_HAIRLINE_HEIGHT);
        mBrowserControlsManager.setTopControlsHeight(fullHeight, minHeight);
        mBrowserControlsManager.setBottomControlsHeight(fullHeight, minHeight);
        // Simulate offset update from renderer for end of animation.
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsOffsetChanged(mTab, 0, 0, 0, minHeight, minHeight);
        float scrollableHeight = fullHeight - minHeight;
        expectedTopConstraints =
                new OffsetTagConstraints(0, 0, -(scrollableHeight + TOOLBAR_HAIRLINE_HEIGHT), 0);
        expectedContentConstraints = new OffsetTagConstraints(0, 0, -scrollableHeight, 0);
        expectedBottomConstraints =
                new OffsetTagConstraints(0, 0, 0, scrollableHeight + TOOLBAR_HAIRLINE_HEIGHT);
        verifyUpdateOffsetTagDefinitions(
                expectedTopConstraints, expectedContentConstraints, expectedBottomConstraints);

        int newHeight = fullHeight - minHeight;

        // Start height decrease animation for top controls
        mBrowserControlsManager.setTopControlsHeight(newHeight, 0);
        expectedTopConstraints =
                new OffsetTagConstraints(0, 0, -(newHeight + TOOLBAR_HAIRLINE_HEIGHT), minHeight);
        expectedContentConstraints = new OffsetTagConstraints(0, 0, -newHeight, minHeight);
        verifyUpdateOffsetTagDefinitions(
                expectedTopConstraints, expectedContentConstraints, expectedBottomConstraints);

        // Simulate offset update from renderer for end of animation.
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsOffsetChanged(mTab, 0, 0, 0, 0, minHeight);
        expectedTopConstraints =
                new OffsetTagConstraints(0, 0, -(newHeight + TOOLBAR_HAIRLINE_HEIGHT), 0);
        expectedContentConstraints = new OffsetTagConstraints(0, 0, -newHeight, 0);
        verifyUpdateOffsetTagDefinitions(
                expectedTopConstraints, expectedContentConstraints, expectedBottomConstraints);

        // Start height decrease animation for bottom controls
        mBrowserControlsManager.setBottomControlsHeight(newHeight, 0);
        expectedBottomConstraints =
                new OffsetTagConstraints(0, 0, -minHeight, newHeight + TOOLBAR_HAIRLINE_HEIGHT);
        verifyUpdateOffsetTagDefinitions(
                expectedTopConstraints, expectedContentConstraints, expectedBottomConstraints);

        // Simulate offset update from renderer for end of animation.
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsOffsetChanged(mTab, 0, 0, 0, 0, 0);
        expectedBottomConstraints =
                new OffsetTagConstraints(0, 0, 0, newHeight + TOOLBAR_HAIRLINE_HEIGHT);
        verifyUpdateOffsetTagDefinitions(
                expectedTopConstraints, expectedContentConstraints, expectedBottomConstraints);
    }

    @Test
    public void testChangeTopHeightWithoutAnimation_Browser() {
        // Simulate that we can't animate native browser controls.
        when(mBrowserControlsManager.getTab()).thenReturn(null);

        // Increase the height.
        mBrowserControlsManager.setTopControlsHeight(
                TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT, EXTRA_TOP_CONTROL_HEIGHT);

        verify(mBrowserControlsManager).showAndroidControls(false);
        assertEquals(
                "Controls should be fully shown after changing the height.",
                TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT,
                mBrowserControlsManager.getContentOffset());
        assertEquals(
                "Controls should be fully shown after changing the height.",
                0,
                mBrowserControlsManager.getTopControlOffset());
        assertEquals(
                "Min-height offset should be equal to the min-height after height changes.",
                EXTRA_TOP_CONTROL_HEIGHT,
                mBrowserControlsManager.getTopControlsMinHeightOffset());

        // Decrease the height.
        mBrowserControlsManager.setTopControlsHeight(TOOLBAR_HEIGHT, 0);

        // Controls should be fully shown after changing the height.
        verify(mBrowserControlsManager, times(2)).showAndroidControls(false);
        assertEquals(
                "Controls should be fully shown after changing the height.",
                TOOLBAR_HEIGHT,
                mBrowserControlsManager.getContentOffset());
        assertEquals(
                "Controls should be fully shown after changing the height.",
                0,
                mBrowserControlsManager.getTopControlOffset());
        assertEquals(
                "Min-height offset should be equal to the min-height after height changes.",
                0,
                mBrowserControlsManager.getTopControlsMinHeightOffset());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.BROWSER_CONTROLS_SNAP_ON_HEIGHT_CHANGE)
    public void testChangeTopHeightWithoutAnimation_Native_snapDisabled() {
        stubInteractableTab();
        when(mTab.isInitialized()).thenReturn(true);
        int contentOffset = mBrowserControlsManager.getContentOffset();
        int controlOffset = mBrowserControlsManager.getTopControlOffset();
        int minHeightOffset = mBrowserControlsManager.getTopControlsMinHeightOffset();

        // Increase the height.
        mBrowserControlsManager.setTopControlsHeight(
                TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT, EXTRA_TOP_CONTROL_HEIGHT);

        // Controls visibility and offsets should be managed by native.
        verify(mBrowserControlsManager, never()).showAndroidControls(anyBoolean());
        assertEquals(
                "Content offset should have the initial value before round-trip to native.",
                contentOffset,
                mBrowserControlsManager.getContentOffset());
        assertEquals(
                "Controls offset should have the initial value before round-trip to native.",
                controlOffset,
                mBrowserControlsManager.getTopControlOffset());
        assertEquals(
                "Min-height offset should have the initial value before round-trip to native.",
                minHeightOffset,
                mBrowserControlsManager.getTopControlsMinHeightOffset());

        verify(mBrowserControlsStateProviderObserver)
                .onTopControlsHeightChanged(
                        TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT, EXTRA_TOP_CONTROL_HEIGHT);

        contentOffset = TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT;
        controlOffset = 0;
        minHeightOffset = EXTRA_TOP_CONTROL_HEIGHT;

        // Simulate the offset coming from cc::BrowserControlsOffsetManager.
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsOffsetChanged(
                        mTab, controlOffset, 0, contentOffset, minHeightOffset, 0);

        // Decrease the height.
        mBrowserControlsManager.setTopControlsHeight(TOOLBAR_HEIGHT, 0);

        // Controls visibility and offsets should be managed by native.
        verify(mBrowserControlsManager, never()).showAndroidControls(anyBoolean());
        assertEquals(
                "Controls should be fully shown after getting the offsets from native.",
                contentOffset,
                mBrowserControlsManager.getContentOffset());
        assertEquals(
                "Controls should be fully shown after getting the offsets from native.",
                controlOffset,
                mBrowserControlsManager.getTopControlOffset());
        assertEquals(
                "Min-height offset should be equal to the min-height"
                        + " after getting the offsets from native.",
                minHeightOffset,
                mBrowserControlsManager.getTopControlsMinHeightOffset());

        verify(mBrowserControlsStateProviderObserver).onTopControlsHeightChanged(TOOLBAR_HEIGHT, 0);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BROWSER_CONTROLS_SNAP_ON_HEIGHT_CHANGE)
    public void testChangeTopHeightWithoutAnimation_Native_snapsWhenFullyShown() {
        stubInteractableTab();
        when(mTab.isInitialized()).thenReturn(true);
        final int heightWithLayer = TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT;
        assertTopControlsFullyShown(TOOLBAR_HEIGHT, 0);

        // Add a non-scrollable layer above the toolbar.
        mBrowserControlsManager.setTopControlsHeight(
                heightWithLayer, /* topControlsMinHeight= */ EXTRA_TOP_CONTROL_HEIGHT);

        // Offsets are applied by the browser without a renderer round-trip.
        verify(mBrowserControlsManager).showAndroidControls(false);
        assertTopControlsFullyShown(heightWithLayer, EXTRA_TOP_CONTROL_HEIGHT);
        verify(mBrowserControlsStateProviderObserver)
                .onTopControlsHeightChanged(heightWithLayer, EXTRA_TOP_CONTROL_HEIGHT);

        // Remove the layer again.
        mBrowserControlsManager.setTopControlsHeight(TOOLBAR_HEIGHT, /* topControlsMinHeight= */ 0);

        verify(mBrowserControlsManager, times(2)).showAndroidControls(false);
        assertTopControlsFullyShown(TOOLBAR_HEIGHT, 0);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BROWSER_CONTROLS_SNAP_ON_HEIGHT_CHANGE)
    public void testChangeTopHeightWithoutAnimation_Native_partiallyScrolledFollowsRenderer() {
        stubInteractableTab();
        when(mTab.isInitialized()).thenReturn(true);
        final int heightWithLayer = TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT;
        final int scrolledOffset = -TOOLBAR_HEIGHT / 2;
        simulateRendererOffsets(
                scrolledOffset,
                /* contentOffset= */ TOOLBAR_HEIGHT + scrolledOffset,
                /* topControlsMinHeightOffset= */ 0);
        assertEquals(scrolledOffset, mBrowserControlsManager.getTopControlOffset());

        // Add a scrollable layer above the toolbar.
        mBrowserControlsManager.setTopControlsHeight(
                heightWithLayer, /* topControlsMinHeight= */ 0);

        // Not fully shown: the renderer keeps driving the offsets.
        verify(mBrowserControlsManager, never()).showAndroidControls(anyBoolean());
        assertEquals(scrolledOffset, mBrowserControlsManager.getTopControlOffset());
        assertEquals(TOOLBAR_HEIGHT + scrolledOffset, mBrowserControlsManager.getContentOffset());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BROWSER_CONTROLS_SNAP_ON_HEIGHT_CHANGE)
    public void testChangeTopHeightWithAnimation_Native_doesNotSnap() {
        stubInteractableTab();
        final int heightWithLayer = TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT;
        // Add a non-scrollable layer above the toolbar, animated.
        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);
        mBrowserControlsManager.setTopControlsHeight(
                heightWithLayer, /* topControlsMinHeight= */ EXTRA_TOP_CONTROL_HEIGHT);

        // Animated changes stay renderer-driven.
        verify(mBrowserControlsManager, never()).showAndroidControls(anyBoolean());
        assertEquals(TOOLBAR_HEIGHT, mBrowserControlsManager.getContentOffset());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BROWSER_CONTROLS_SNAP_ON_HEIGHT_CHANGE)
    public void testChangeTopHeightWithoutAnimation_Native_snapsAfterClampedTabOffsets() {
        stubInteractableTab();
        when(mTab.isInitialized()).thenReturn(true);
        // Locked controls: the min-height is the full height.
        final int lockedHeight = TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT;
        // Offsets reported for locked controls taller than the current height are clamped to it.
        simulateRendererOffsets(
                /* topControlsOffset= */ 0,
                /* contentOffset= */ lockedHeight,
                /* topControlsMinHeightOffset= */ lockedHeight);
        assertEquals(TOOLBAR_HEIGHT, mBrowserControlsManager.getContentOffset());
        assertEquals(0, mBrowserControlsManager.getTopControlOffset());

        // Lock the controls at that height. This is a no-op for the renderer, so no new report
        // follows; the browser must apply the end state itself.
        mBrowserControlsManager.setTopControlsHeight(
                lockedHeight, /* topControlsMinHeight= */ lockedHeight);

        verify(mBrowserControlsManager).showAndroidControls(false);
        assertTopControlsFullyShown(lockedHeight, lockedHeight);
    }

    @Test
    public void testShowAndroidControlsObserver() {
        remakeWithoutSpy();

        int token =
                mBrowserControlsManager.hideAndroidControlsAndClearOldToken(
                        TokenHolder.INVALID_TOKEN);
        assertEquals(View.INVISIBLE, mContainerView.getVisibility());
        verify(mBrowserControlsStateProviderObserver)
                .onAndroidControlsVisibilityChanged(View.INVISIBLE);

        mBrowserControlsManager.releaseAndroidControlsHidingToken(token);
        assertEquals(View.VISIBLE, mContainerView.getVisibility());
        verify(mBrowserControlsStateProviderObserver)
                .onAndroidControlsVisibilityChanged(View.VISIBLE);
    }

    @Test
    public void testGetAndroidControlsVisibility() {
        BrowserControlsManager browserControlsManager =
                new BrowserControlsManager(
                        mActivity,
                        BrowserControlsStateProvider.ControlsPosition.TOP,
                        mMultiWindowModeStateDispatcher);
        assertEquals(View.INVISIBLE, browserControlsManager.getAndroidControlsVisibility());

        browserControlsManager.initialize(
                mControlContainer,
                mActivityTabProvider,
                mTabModelSelector,
                R.dimen.control_container_height);
        assertEquals(View.VISIBLE, browserControlsManager.getAndroidControlsVisibility());

        mContainerView.setVisibility(View.INVISIBLE);
        assertEquals(View.INVISIBLE, browserControlsManager.getAndroidControlsVisibility());
    }

    @Test
    public void testScrollingVisibility() {
        remakeWithoutSpy();
        assertEquals(View.VISIBLE, mBrowserControlsManager.getAndroidControlsVisibility());

        // Emit tab event such that we get an active tab observer.
        attachActiveTab();

        // Wait for SHOWN otherwise the optimization doesn't take effect.
        ShadowLooper.idleMainLooper(
                BrowserStateBrowserControlsVisibilityDelegate.MINIMUM_SHOW_DURATION_MS,
                TimeUnit.MILLISECONDS);
        assertEquals(BrowserControlsState.BOTH, mControlsDelegate.get().intValue());

        // Hide should be eagerly be reacted to, regardless of scrolling or not.
        notifyContentViewScrollingStateChanged(true);
        int token =
                mBrowserControlsManager.hideAndroidControlsAndClearOldToken(
                        TokenHolder.INVALID_TOKEN);
        assertEquals(View.INVISIBLE, mBrowserControlsManager.getAndroidControlsVisibility());

        // This should not cause visibility updates because we're scrolling.
        mBrowserControlsManager.releaseAndroidControlsHidingToken(token);

        // Now stop scrolling, and the visibility should update.
        notifyContentViewScrollingStateChanged(false);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(View.VISIBLE, mBrowserControlsManager.getAndroidControlsVisibility());

        // Set up the same situation where we're scrolling and have a hidden view that wants to be
        // shown once the scroll is over.
        notifyContentViewScrollingStateChanged(true);
        token =
                mBrowserControlsManager.hideAndroidControlsAndClearOldToken(
                        TokenHolder.INVALID_TOKEN);
        mBrowserControlsManager.releaseAndroidControlsHidingToken(token);
        assertEquals(View.INVISIBLE, mBrowserControlsManager.getAndroidControlsVisibility());

        // But now switch tabs instead. The manager should clear the scrolling signal.
        mActivityTabProvider.setForTesting(Mockito.mock(Tab.class));
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(View.VISIBLE, mBrowserControlsManager.getAndroidControlsVisibility());
    }

    @Test
    public void testVisibilityOnShownConstraints() {
        remakeWithoutSpy();

        // Emit tab event such that we get an active tab observer.
        attachActiveTab();

        // Switching tabs locks the controls, advance time past this.
        assertEquals(BrowserControlsState.SHOWN, mControlsDelegate.get().intValue());
        ShadowLooper.idleMainLooper(
                BrowserStateBrowserControlsVisibilityDelegate.MINIMUM_SHOW_DURATION_MS,
                TimeUnit.MILLISECONDS);
        assertEquals(BrowserControlsState.BOTH, mControlsDelegate.get().intValue());

        // Start scrolling to enable optimizations that delay actions.
        notifyContentViewScrollingStateChanged(true);
        assertEquals(View.VISIBLE, mBrowserControlsManager.getAndroidControlsVisibility());

        // Reduce the size of the controls such that we should hide the java view.
        notifyBrowserControlsOffsetChanged(TOOLBAR_HEIGHT, 0);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(View.INVISIBLE, mBrowserControlsManager.getAndroidControlsVisibility());

        // Now scroll the controls back fully onscreen. Suppression layout optimizations should not
        // restore visibility of the java views eagerly.
        notifyBrowserControlsOffsetChanged(0, 0);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(View.INVISIBLE, mBrowserControlsManager.getAndroidControlsVisibility());

        // However when entering SHOWN state, the optimization should ignore scrolling and
        // immediately restore view visibility.
        mControlsDelegate.set(BrowserControlsState.SHOWN);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(View.VISIBLE, mBrowserControlsManager.getAndroidControlsVisibility());
    }

    @Test
    public void testSetControlsPosition() {
        remakeWithoutSpy();
        attachActiveTab();

        assertEquals(
                0.0f, mBrowserControlsManager.getBrowserControlHiddenRatio(), MathUtils.EPSILON);

        int topControlsOffset = 0;
        int bottomControlsOffset = TOOLBAR_HEIGHT;
        mBrowserControlsManager.setControlsPosition(
                ControlsPosition.BOTTOM,
                0,
                0,
                topControlsOffset,
                TOOLBAR_HEIGHT,
                10,
                bottomControlsOffset);
        verify(mBrowserControlsStateProviderObserver)
                .onControlsPositionChanged(ControlsPosition.BOTTOM);
        assertEquals(
                1.0f, mBrowserControlsManager.getBrowserControlHiddenRatio(), MathUtils.EPSILON);
        assertEquals(0, mBrowserControlsManager.getTopControlsMinHeight());
        assertEquals(10, mBrowserControlsManager.getBottomControlsMinHeight());
        assertEquals(topControlsOffset, mBrowserControlsManager.getTopControlOffset());
        assertEquals(bottomControlsOffset, mBrowserControlsManager.getBottomControlOffset());

        // Hidden ratio should reflect the bottom offset, not the top.
        notifyBrowserControlsOffsetChanged(TOOLBAR_HEIGHT / 4, TOOLBAR_HEIGHT / 2);
        assertEquals(
                0.5f, mBrowserControlsManager.getBrowserControlHiddenRatio(), MathUtils.EPSILON);

        topControlsOffset = -TOOLBAR_HEIGHT / 4;
        bottomControlsOffset = 0;
        mBrowserControlsManager.setControlsPosition(
                ControlsPosition.TOP,
                TOOLBAR_HEIGHT,
                10,
                topControlsOffset,
                0,
                0,
                bottomControlsOffset);
        verify(mBrowserControlsStateProviderObserver)
                .onControlsPositionChanged(ControlsPosition.TOP);
        assertEquals(
                0.25f, mBrowserControlsManager.getBrowserControlHiddenRatio(), MathUtils.EPSILON);
        assertEquals(10, mBrowserControlsManager.getTopControlsMinHeight());
        assertEquals(0, mBrowserControlsManager.getBottomControlsMinHeight());
        assertEquals(topControlsOffset, mBrowserControlsManager.getTopControlOffset());
        assertEquals(bottomControlsOffset, mBrowserControlsManager.getBottomControlOffset());
        assertEquals(
                TOOLBAR_HEIGHT + topControlsOffset, mBrowserControlsManager.getContentOffset());

        // Changing the bottom offset shouldn't affect hidden ratio while position is top.
        notifyBrowserControlsOffsetChanged(TOOLBAR_HEIGHT / 4, TOOLBAR_HEIGHT);
        assertEquals(
                0.25f, mBrowserControlsManager.getBrowserControlHiddenRatio(), MathUtils.EPSILON);

        RobolectricUtil.runAllBackgroundAndUi();
        mContainerView.layout(0, 0, 0, 0);
        notifyBrowserControlsOffsetChanged(0, 0);
        RobolectricUtil.runAllBackgroundAndUi();
        assertThat(mContainerView.getWidth(), greaterThan(0));
        assertEquals(View.VISIBLE, mBrowserControlsManager.getAndroidControlsVisibility());

        // For native pages, we can't run an animation so the initial offsets should be overridden
        // to 0.
        doReturn(true).when(mTab).isNativePage();
        topControlsOffset = 10;
        bottomControlsOffset = TOOLBAR_HEIGHT;
        mBrowserControlsManager.setControlsPosition(
                ControlsPosition.BOTTOM,
                0,
                0,
                topControlsOffset,
                TOOLBAR_HEIGHT,
                10,
                bottomControlsOffset);
        assertEquals(0, mBrowserControlsManager.getTopControlOffset());
        assertEquals(0, mBrowserControlsManager.getBottomControlOffset());
    }

    @Test
    public void testStartWithBottom() {
        BrowserControlsManager browserControlsManager =
                new BrowserControlsManager(
                        mActivity,
                        BrowserControlsStateProvider.ControlsPosition.BOTTOM,
                        mMultiWindowModeStateDispatcher);
        browserControlsManager.initialize(
                mControlContainer,
                mActivityTabProvider,
                mTabModelSelector,
                R.dimen.control_container_height);
        assertEquals(0, browserControlsManager.getTopControlsHeight());
        assertEquals(TOOLBAR_HEIGHT, browserControlsManager.getBottomControlsHeight());
    }

    @Test
    public void testSkipOffsetChangedIfAnimatingPositionChange() {
        remakeWithoutSpy();
        attachActiveTab();

        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);

        int topControlsOffset = 0;
        int bottomControlsOffset = TOOLBAR_HEIGHT;
        mBrowserControlsManager.setControlsPosition(
                ControlsPosition.BOTTOM,
                0,
                0,
                topControlsOffset,
                TOOLBAR_HEIGHT,
                10,
                bottomControlsOffset);

        verify(mBrowserControlsStateProviderObserver, never())
                .onControlsOffsetChanged(
                        anyInt(),
                        anyInt(),
                        anyBoolean(),
                        anyInt(),
                        anyInt(),
                        anyBoolean(),
                        anyBoolean(),
                        anyBoolean());
    }

    @Test
    public void testConstraintChangeFromTab() {
        remakeWithoutSpy();
        attachActiveTab();
        // Put the control container in a hidden state and bottom-positioned.
        mBrowserControlsManager.setControlsPosition(
                ControlsPosition.BOTTOM, 0, 0, 0, TOOLBAR_HEIGHT, 10, TOOLBAR_HEIGHT);
        RobolectricUtil.runAllBackgroundAndUi();
        mContainerView.layout(0, 0, 0, 0);
        // Locking the controls via the TabControlsObserver should check for forced relayout.
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onOffsetTagsInfoChanged(
                        mTab,
                        new BrowserControlsOffsetTagsInfo(),
                        new BrowserControlsOffsetTagsInfo(),
                        BrowserControlsState.SHOWN);
        RobolectricUtil.runAllBackgroundAndUi();
        assertThat(mContainerView.getWidth(), greaterThan(0));
    }

    @Test
    public void testBottomControlsHeightAnimation() {
        // Simulate that we can't animate native browser controls so browser-driven animation runs.
        when(mBrowserControlsManager.getTab()).thenReturn(null);
        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);

        mBrowserControlsManager.setBottomControlsHeight(TOOLBAR_HEIGHT + 10, 10);
        assertEquals(
                "Bottom controls should be animating.",
                true,
                mBrowserControlsManager.hasBottomControlsHeightAnimation());

        if (mBrowserControlsManager.getControlsAnimatorForTesting() != null) {
            mBrowserControlsManager.getControlsAnimatorForTesting().end();
        }
        assertEquals(
                "Bottom controls should not be animating after animation end.",
                false,
                mBrowserControlsManager.hasBottomControlsHeightAnimation());
        verify(mBrowserControlsStateProviderObserver).onBottomControlsHeightAnimationEnded();
    }

    @Test
    public void testTopControlsHeightAnimation() {
        when(mBrowserControlsManager.getTab()).thenReturn(null);
        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);
        Mockito.clearInvocations(mBrowserControlsStateProviderObserver);

        mBrowserControlsManager.setTopControlsHeight(TOOLBAR_HEIGHT + 10, 10);
        verify(mBrowserControlsStateProviderObserver).onTopControlsHeightAnimationStarted();

        if (mBrowserControlsManager.getControlsAnimatorForTesting() != null) {
            mBrowserControlsManager.getControlsAnimatorForTesting().end();
        }
        verify(mBrowserControlsStateProviderObserver).onTopControlsHeightAnimationEnded();
    }

    @Test
    public void testSetControlsPosition_endsRunningTopAnimationAfterUpdatingState() {
        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);
        mBrowserControlsManager.setTopControlsHeight(TOOLBAR_HEIGHT + 20, 0);
        assertTrue(mBrowserControlsManager.hasTopControlsHeightAnimationForTesting());

        simulateRendererOffsets(-20, TOOLBAR_HEIGHT, 0);
        assertEquals(-20, mBrowserControlsManager.getTopControlOffset());
        assertTrue(mBrowserControlsManager.hasTopControlsHeightAnimationForTesting());

        int[] observedPosition = new int[] {-1};
        int[] observedHeight = new int[] {-1};
        int[] observedOffset = new int[] {Integer.MIN_VALUE};
        int[] endedCount = new int[] {0};
        BrowserControlsStateProvider.Observer stateCaptureObserver =
                new BrowserControlsStateProvider.Observer() {
                    @Override
                    public void onTopControlsHeightAnimationEnded() {
                        endedCount[0]++;
                        observedPosition[0] = mBrowserControlsManager.getControlsPosition();
                        observedHeight[0] = mBrowserControlsManager.getTopControlsHeight();
                        observedOffset[0] = mBrowserControlsManager.getTopControlOffset();
                    }
                };
        mBrowserControlsManager.addObserver(stateCaptureObserver);

        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(false);
        setControlsPosition(ControlsPosition.BOTTOM, 0);

        assertEquals(1, endedCount[0]);
        assertEquals(ControlsPosition.BOTTOM, observedPosition[0]);
        assertEquals(0, observedHeight[0]);
        assertEquals(0, observedOffset[0]);
        assertFalse(mBrowserControlsManager.hasTopControlsHeightAnimationForTesting());
    }

    @Test
    public void testSetControlsPosition_visibilityForced_animationNotEndedOnFrameZero() {
        stubInteractableTab();
        setControlsPosition(ControlsPosition.BOTTOM, 0);
        doReturn(true).when(mBrowserControlsManager).isVisibilityForced();
        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);
        Mockito.clearInvocations(mBrowserControlsStateProviderObserver);

        setControlsPosition(ControlsPosition.TOP, -TOOLBAR_HEIGHT);

        verify(mBrowserControlsStateProviderObserver, never())
                .onBottomControlsHeightAnimationEnded();
        assertTrue(mBrowserControlsManager.hasBottomControlsHeightAnimation());
    }

    @Test
    public void testSetControlsPosition_withAnimation_onNativePage_animationNotTrapped() {
        stubInteractableTab();
        when(mTab.isNativePage()).thenReturn(true);
        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);
        Mockito.clearInvocations(mBrowserControlsStateProviderObserver);

        setControlsPosition(ControlsPosition.BOTTOM, TOOLBAR_HEIGHT);

        assertFalse(mBrowserControlsManager.hasBottomControlsHeightAnimation());
        verify(mBrowserControlsStateProviderObserver).onBottomControlsHeightAnimationEnded();
    }

    private void setControlsPosition(@ControlsPosition int position, int rendererOffset) {
        boolean top = position == ControlsPosition.TOP;
        mBrowserControlsManager.setControlsPosition(
                position,
                /* newTopControlsHeight= */ top ? TOOLBAR_HEIGHT : 0,
                /* newTopControlsMinHeight= */ 0,
                /* newRendererTopControlsOffset= */ top ? rendererOffset : 0,
                /* newBottomControlsHeight= */ top ? 0 : TOOLBAR_HEIGHT,
                /* newBottomControlsMinHeight= */ 0,
                /* newRendererBottomControlsOffset= */ top ? 0 : rendererOffset);
    }

    @Test
    public void testSetPositionsForTabOverridesOffsetsOnNativePage() {
        remakeWithoutSpy();
        attachActiveTab();

        // Setup mock tab as native page
        doReturn(true).when(mTab).isNativePage();

        // Setup heights
        mBrowserControlsManager.setBottomControlsHeight(TOOLBAR_HEIGHT, 0);

        // Programmatically override positions (setting bottom controls offset to 30)
        mBrowserControlsManager.setPositionsForTab(0, 30, TOOLBAR_HEIGHT, 0, 0);

        assertEquals(30, mBrowserControlsManager.getBottomControlOffset());
        assertTrue(mBrowserControlsManager.offsetOverridden());
    }

    @Test
    public void testHideAndroidControlsWithAnimation() {
        // Simulate that we can't animate native browser controls so browser-driven animation runs.
        when(mBrowserControlsManager.getTab()).thenReturn(null);

        // Set top and bottom heights
        mBrowserControlsManager.setTopControlsHeight(TOOLBAR_HEIGHT, 0);
        mBrowserControlsManager.setBottomControlsHeight(TOOLBAR_HEIGHT, 0);

        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);

        // Hide controls with animation
        mBrowserControlsManager.hideAndroidControls(true);

        // Animator should be initialized and running
        assertNotNull(
                "Animator should be initialized.",
                mBrowserControlsManager.getControlsAnimatorForTesting());

        // End animation
        mBrowserControlsManager.getControlsAnimatorForTesting().end();

        // Offsets should be at min height (fully hidden)
        assertEquals(-TOOLBAR_HEIGHT, mBrowserControlsManager.getTopControlOffset());
        assertEquals(TOOLBAR_HEIGHT, mBrowserControlsManager.getBottomControlOffset());
        assertEquals(0, mBrowserControlsManager.getContentOffset());
        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
    }

    @Test
    public void testHideAndroidControlsWithoutAnimation() {
        // Simulate that we can't animate native browser controls.
        when(mBrowserControlsManager.getTab()).thenReturn(null);

        // Set top and bottom heights
        mBrowserControlsManager.setTopControlsHeight(TOOLBAR_HEIGHT, 0);
        mBrowserControlsManager.setBottomControlsHeight(TOOLBAR_HEIGHT, 0);

        // Hide controls instantly
        mBrowserControlsManager.hideAndroidControls(false);

        // Offsets should immediately be at min height (fully hidden)
        assertEquals(-TOOLBAR_HEIGHT, mBrowserControlsManager.getTopControlOffset());
        assertEquals(TOOLBAR_HEIGHT, mBrowserControlsManager.getBottomControlOffset());
        assertEquals(0, mBrowserControlsManager.getContentOffset());
        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
    }

    @Test
    public void testHideAndroidControlsWithAnimation_BottomPosition() {
        // Simulate that we can't animate native browser controls.
        when(mBrowserControlsManager.getTab()).thenReturn(null);

        // Set position to BOTTOM, top heights to 0, bottom height to TOOLBAR_HEIGHT
        mBrowserControlsManager.setControlsPosition(
                ControlsPosition.BOTTOM, 0, 0, 0, TOOLBAR_HEIGHT, 0, 0);

        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);

        // Hide controls with animation
        mBrowserControlsManager.hideAndroidControls(true);

        // Animator should be initialized and running
        assertNotNull(
                "Animator should be initialized.",
                mBrowserControlsManager.getControlsAnimatorForTesting());

        // End animation
        mBrowserControlsManager.getControlsAnimatorForTesting().end();

        // Under BOTTOM position, top offset remains 0, bottom offset becomes TOOLBAR_HEIGHT
        // (hidden)
        assertEquals(0, mBrowserControlsManager.getTopControlOffset());
        assertEquals(TOOLBAR_HEIGHT, mBrowserControlsManager.getBottomControlOffset());
        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testShowAndroidControlsWithAnimation_BottomPosition() {
        stubInteractableTab();
        // 1. During setControlsPosition(), ensure canAnimateNativeBrowserControls() is true
        // (so it successfully saves the hidden offset TOOLBAR_HEIGHT).
        when(mTab.isNativePage()).thenReturn(false);
        mBrowserControlsManager.setControlsPosition(
                ControlsPosition.BOTTOM,
                0,
                0,
                0,
                TOOLBAR_HEIGHT,
                0,
                TOOLBAR_HEIGHT); // Start at hidden offset TOOLBAR_HEIGHT

        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);

        // Show controls with animation
        mBrowserControlsManager.showAndroidControls(true);

        // Animator should be initialized and running
        assertNotNull(
                "Animator should be initialized.",
                mBrowserControlsManager.getControlsAnimatorForTesting());

        // End animation
        mBrowserControlsManager.getControlsAnimatorForTesting().end();

        // Under BOTTOM position, top offset remains 0, bottom offset becomes 0 (fully visible)
        assertEquals(0, mBrowserControlsManager.getTopControlOffset());
        assertEquals(0, mBrowserControlsManager.getBottomControlOffset());
        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
    }

    @Test
    public void testShowAndroidControlsAnimated_alreadyShown_doesNotLatchOffsetOverridden() {
        stubInteractableTab();
        mBrowserControlsManager.setTopControlsHeight(TOOLBAR_HEIGHT, 0);
        mBrowserControlsManager.setBottomControlsHeight(TOOLBAR_HEIGHT, 0);
        assertEquals(0, mBrowserControlsManager.getTopControlOffset());
        assertEquals(0, mBrowserControlsManager.getBottomControlOffset());
        assertFalse(mBrowserControlsManager.offsetOverridden());

        mBrowserControlsManager.showAndroidControls(true);

        assertFalse(mBrowserControlsManager.offsetOverridden());
    }

    @Test
    public void
            testShowAndroidControlsAnimated_cancelsHideAtZeroOffset_doesNotLatchOffsetOverridden() {
        stubInteractableTab();
        mBrowserControlsManager.setTopControlsHeight(TOOLBAR_HEIGHT, 0);
        mBrowserControlsManager.setBottomControlsHeight(TOOLBAR_HEIGHT, 0);
        assertEquals(0, mBrowserControlsManager.getTopControlOffset());
        assertEquals(0, mBrowserControlsManager.getBottomControlOffset());

        mBrowserControlsManager.hideAndroidControls(true);
        assertTrue(mBrowserControlsManager.offsetOverridden());
        assertNotNull(mBrowserControlsManager.getControlsAnimatorForTesting());

        mBrowserControlsManager.showAndroidControls(true);

        assertFalse(mBrowserControlsManager.offsetOverridden());
        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
    }

    @Test
    public void testShowAndroidControlsAnimated_bottomHiddenTopShown_showsBottomControls() {
        stubInteractableTab();
        mBrowserControlsManager.setTopControlsHeight(TOOLBAR_HEIGHT, 0);
        mBrowserControlsManager.setBottomControlsHeight(TOOLBAR_HEIGHT, 0);
        mBrowserControlsManager.setPositionsForTab(0, TOOLBAR_HEIGHT, TOOLBAR_HEIGHT, 0, 0);
        assertEquals(0, mBrowserControlsManager.getTopControlOffset());
        assertEquals(TOOLBAR_HEIGHT, mBrowserControlsManager.getBottomControlOffset());

        mBrowserControlsManager.showAndroidControls(true);

        assertNotNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        mBrowserControlsManager.getControlsAnimatorForTesting().end();
        assertEquals(0, mBrowserControlsManager.getBottomControlOffset());
    }

    @Test
    public void testHideAndroidControlsAnimated_alreadyHidden_doesNotLatchOffsetOverridden() {
        remakeWithoutSpy();
        attachActiveTab();
        // Let the transient SHOWN constraint from the tab switch expire so the hide isn't blocked.
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        assertEquals(
                BrowserControlsState.BOTH,
                (int) mBrowserControlsManager.getBrowserVisibilityDelegate().get());

        mBrowserControlsManager.setTopControlsHeight(TOOLBAR_HEIGHT, 0);
        mBrowserControlsManager.setBottomControlsHeight(TOOLBAR_HEIGHT, 0);
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsOffsetChanged(mTab, -TOOLBAR_HEIGHT, TOOLBAR_HEIGHT, 0, 0, 0);
        assertEquals(-TOOLBAR_HEIGHT, mBrowserControlsManager.getTopControlOffset());
        assertEquals(TOOLBAR_HEIGHT, mBrowserControlsManager.getBottomControlOffset());
        assertEquals(0, mBrowserControlsManager.getContentOffset());
        assertFalse(mBrowserControlsManager.offsetOverridden());

        mBrowserControlsManager.hideAndroidControls(true);

        assertFalse(mBrowserControlsManager.offsetOverridden());
        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
    }

    @Test
    public void testHideAndroidControlsAnimated_topHiddenBottomShown_animatesBottom() {
        remakeWithoutSpy();
        attachActiveTab();
        // Let the transient SHOWN constraint from the tab switch expire so the hide isn't blocked.
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        assertEquals(
                BrowserControlsState.BOTH,
                (int) mBrowserControlsManager.getBrowserVisibilityDelegate().get());

        mBrowserControlsManager.setTopControlsHeight(TOOLBAR_HEIGHT, 0);
        mBrowserControlsManager.setBottomControlsHeight(TOOLBAR_HEIGHT, 0);
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsOffsetChanged(mTab, -TOOLBAR_HEIGHT, 0, 0, 0, 0);
        assertEquals(-TOOLBAR_HEIGHT, mBrowserControlsManager.getTopControlOffset());
        assertEquals(0, mBrowserControlsManager.getBottomControlOffset());
        assertFalse(mBrowserControlsManager.offsetOverridden());

        mBrowserControlsManager.hideAndroidControls(true);

        assertTrue(mBrowserControlsManager.offsetOverridden());
        ValueAnimator animator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(animator);
        assertTrue(animator.getDuration() > 0);

        animator.end();
        assertEquals(TOOLBAR_HEIGHT, mBrowserControlsManager.getBottomControlOffset());
        assertEquals(-TOOLBAR_HEIGHT, mBrowserControlsManager.getTopControlOffset());
    }

    @Test
    public void testOffsetTagsChanged_HiddenConstraints_UpdatesOffsetsEvenWhenOnScreen() {
        remakeWithoutSpy();
        attachActiveTab();
        mBrowserControlsManager.addObserver(mBrowserControlsStateProviderObserver);

        // Put controls on-screen at TOP position (not scrolled offscreen).
        mBrowserControlsManager.setControlsPosition(
                ControlsPosition.TOP, 0, TOOLBAR_HEIGHT, 0, 0, 0, 0);
        ShadowLooper.idleMainLooper();

        // When constraints transition to HIDDEN, shouldUpdateOffsets must be true so the
        // compositor layer does not stay drawn at y = 0.
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onOffsetTagsInfoChanged(
                        mTab,
                        new BrowserControlsOffsetTagsInfo(),
                        new BrowserControlsOffsetTagsInfo(),
                        BrowserControlsState.HIDDEN);

        verify(mBrowserControlsStateProviderObserver)
                .onOffsetTagsInfoChanged(
                        any(BrowserControlsOffsetTagsInfo.class),
                        any(BrowserControlsOffsetTagsInfo.class),
                        eq(BrowserControlsState.HIDDEN),
                        eq(true));
    }

    /**
     * Registers content-only OffsetTags (as done with Controls-in-Browser) through the tab observer
     * and returns the tags info that was passed in.
     */
    private BrowserControlsOffsetTagsInfo registerContentOnlyOffsetTags() {
        remakeWithoutSpy();
        attachActiveTab();
        when(mTab.getWebContents()).thenReturn(mWebContents);
        when(mControlContainer.getToolbarHairlineHeight()).thenReturn(TOOLBAR_HAIRLINE_HEIGHT);

        BrowserControlsOffsetTagsInfo offsetTagsInfo =
                BrowserControlsOffsetTagsInfo.createContentOnly();
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onOffsetTagsInfoChanged(
                        mTab,
                        new BrowserControlsOffsetTagsInfo(),
                        offsetTagsInfo,
                        BrowserControlsState.BOTH);
        return offsetTagsInfo;
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testOffsetTagsChanged_controlsInBrowser_noTopControlsConstraints() {
        BrowserControlsOffsetTagsInfo offsetTagsInfo = registerContentOnlyOffsetTags();

        assertNull(offsetTagsInfo.mTopControlsConstraints);
        verifyUpdateOffsetTagDefinitions(
                offsetTagsInfo.getTags(),
                /* top= */ null,
                new OffsetTagConstraints(0, 0, -TOOLBAR_HEIGHT, 0),
                /* bottom= */ null);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testChangeTopHeight_controlsInBrowser_updatesOnlyContentConstraints() {
        BrowserControlsOffsetTagsInfo offsetTagsInfo = registerContentOnlyOffsetTags();
        verifyUpdateOffsetTagDefinitions(
                offsetTagsInfo.getTags(),
                /* top= */ null,
                new OffsetTagConstraints(0, 0, -TOOLBAR_HEIGHT, 0),
                /* bottom= */ null);

        final int newHeight = TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT;
        mBrowserControlsManager.setTopControlsHeight(newHeight, 0);

        verifyUpdateOffsetTagDefinitions(
                offsetTagsInfo.getTags(),
                /* top= */ null,
                new OffsetTagConstraints(0, 0, -newHeight, 0),
                /* bottom= */ null);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testChangeBottomHeight_controlsInBrowser_noBottomConstraints() {
        registerContentOnlyOffsetTags();
        verify(mWebContents, times(1)).updateOffsetTagDefinitions(any());

        mBrowserControlsManager.setBottomControlsAdditionalHeight(TOOLBAR_HAIRLINE_HEIGHT);
        mBrowserControlsManager.setBottomControlsHeight(TOOLBAR_HEIGHT, 0);

        // The bottom constraints update is skipped, so nothing new is sent to the renderer.
        verify(mWebContents, times(1)).updateOffsetTagDefinitions(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testOffsetOverridden_controlsInBrowser_alwaysTrue() {
        assertTrue(mBrowserControlsManager.offsetOverridden());
    }

    private void verifyUpdateOffsetTagDefinitions(
            BrowserControlsOffsetTags expectedTags,
            OffsetTagConstraints top,
            OffsetTagConstraints content,
            OffsetTagConstraints bottom) {
        mWebContentsInOrder
                .verify(mWebContents)
                .updateOffsetTagDefinitions(
                        argThat(
                                actual ->
                                        offsetTagDefinitionsMatch(
                                                expectedTags, top, content, bottom, actual)));
    }

    private void verifyUpdateOffsetTagDefinitions(
            OffsetTagConstraints top, OffsetTagConstraints content, OffsetTagConstraints bottom) {
        BrowserControlsOffsetTags expectedTags =
                new BrowserControlsOffsetTags(
                        /* topControls= */ null, /* content= */ null, /* bottomControls= */ null);
        mWebContentsInOrder
                .verify(mWebContents)
                .updateOffsetTagDefinitions(
                        argThat(
                                actual ->
                                        offsetTagDefinitionsMatch(
                                                expectedTags, top, content, bottom, actual)));
    }

    private static boolean offsetTagDefinitionsMatch(
            BrowserControlsOffsetTags expectedTags,
            OffsetTagConstraints top,
            OffsetTagConstraints content,
            OffsetTagConstraints bottom,
            BrowserControlsOffsetTagDefinitions actual) {
        return expectedTags.equals(actual.getTags())
                && offsetTagConstraintsMatch(
                        top, actual.getConstraints().getTopControlsConstraints())
                && offsetTagConstraintsMatch(
                        content, actual.getConstraints().getContentConstraints())
                && offsetTagConstraintsMatch(
                        bottom, actual.getConstraints().getBottomControlsConstraints());
    }

    private static boolean offsetTagConstraintsMatch(
            OffsetTagConstraints expected, OffsetTagConstraints actual) {
        if (expected == null || actual == null) return expected == actual;
        return expected.minX() == actual.minX()
                && expected.maxX() == actual.maxX()
                && expected.minY() == actual.minY()
                && expected.maxY() == actual.maxY();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BROWSER_CONTROLS_HIDING_TOKEN)
    public void testSetTab_skipsTransientControlsWhenHidingTokensActive() {
        remakeWithoutSpy();
        Tab newTab = Mockito.mock(Tab.class);
        when(newTab.isUserInteractable()).thenReturn(true);
        when(newTab.getUserDataHost()).thenReturn(mUserDataHost);
        when(newTab.getContentView()).thenReturn(mContentView);

        mBrowserControlsManager.hideAndroidControlsAndClearOldToken(
                org.chromium.ui.util.TokenHolder.INVALID_TOKEN);
        assertTrue(mBrowserControlsManager.hasHidingTokens());

        // Switching tabs while hiding tokens are active should keep controls hidden.
        mActivityTabProvider.setForTesting(newTab);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(View.INVISIBLE, mContainerView.getVisibility());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BROWSER_CONTROLS_HIDING_TOKEN)
    public void testOnActivityStateStarted_skipsTransientControlsWhenHidingTokensActive() {
        remakeWithoutSpy();
        mBrowserControlsManager.hideAndroidControlsAndClearOldToken(
                org.chromium.ui.util.TokenHolder.INVALID_TOKEN);
        assertTrue(mBrowserControlsManager.hasHidingTokens());

        ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.STARTED);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(View.INVISIBLE, mContainerView.getVisibility());
    }

    @Test
    public void
            testOnActivityStateStarted_showsTransientControlsWhenOffscreenWithoutHidingTokens() {
        remakeWithoutSpy();
        attachActiveTab();

        // Drain the initial transient show lock acquired by setTab().
        assertEquals(BrowserControlsState.SHOWN, mControlsDelegate.get().intValue());
        ShadowLooper.idleMainLooper(
                BrowserStateBrowserControlsVisibilityDelegate.MINIMUM_SHOW_DURATION_MS,
                TimeUnit.MILLISECONDS);
        assertEquals(BrowserControlsState.BOTH, mControlsDelegate.get().intValue());

        notifyBrowserControlsOffsetChanged(-TOOLBAR_HEIGHT, 0);
        RobolectricUtil.runAllBackgroundAndUi();
        assertFalse(mBrowserControlsManager.hasHidingTokens());
        assertEquals(BrowserControlsState.BOTH, mControlsDelegate.get().intValue());
        assertEquals(View.INVISIBLE, mContainerView.getVisibility());

        ApplicationStatus.onStateChangeForTesting(mActivity, ActivityState.STARTED);

        // 1ms before ACTIVITY_RETURN_SHOW_REQUEST_DELAY_MS (100ms), controls stay offscreen.
        ShadowLooper.idleMainLooper(99, TimeUnit.MILLISECONDS);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(BrowserControlsState.BOTH, mControlsDelegate.get().intValue());
        assertEquals(View.INVISIBLE, mContainerView.getVisibility());

        // Reaching 100ms triggers showControlsTransient() and reveals the container view.
        ShadowLooper.idleMainLooper(1, TimeUnit.MILLISECONDS);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(BrowserControlsState.SHOWN, mControlsDelegate.get().intValue());
        assertEquals(View.VISIBLE, mContainerView.getVisibility());

        // The transient SHOWN lock releases once MINIMUM_SHOW_DURATION_MS (3000ms) elapses.
        ShadowLooper.idleMainLooper(
                BrowserStateBrowserControlsVisibilityDelegate.MINIMUM_SHOW_DURATION_MS,
                TimeUnit.MILLISECONDS);
        assertEquals(BrowserControlsState.BOTH, mControlsDelegate.get().intValue());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BROWSER_CONTROLS_HIDING_TOKEN)
    public void testScheduleVisibilityUpdate_immediateHideWithHidingToken() {
        remakeWithoutSpy();
        assertEquals(View.VISIBLE, mContainerView.getVisibility());

        // Acquiring a hiding token should immediately set the container view to INVISIBLE
        // without waiting for main looper idle.
        mBrowserControlsManager.hideAndroidControlsAndClearOldToken(TokenHolder.INVALID_TOKEN);
        assertTrue(mBrowserControlsManager.hasHidingTokens());
        assertEquals(View.INVISIBLE, mContainerView.getVisibility());
    }

    @Test
    public void testReleaseAndroidControlsHidingToken_invalidTokenNoOp() {
        remakeWithoutSpy();
        mBrowserControlsManager.releaseAndroidControlsHidingToken(TokenHolder.INVALID_TOKEN);
        assertFalse(mBrowserControlsManager.hasHidingTokens());
    }

    @Test
    public void testGetTopControlOffsetClampedWhenTopControlsHeightDecreases() {
        remakeWithoutSpy();
        attachActiveTab();

        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsOffsetChanged(mTab, -TOOLBAR_HEIGHT, 0, 0, 0, 0);
        assertEquals(-TOOLBAR_HEIGHT, mBrowserControlsManager.getTopControlOffset());
        assertEquals(0f, mBrowserControlsManager.getTopVisibleContentOffset(), MathUtils.EPSILON);
        assertEquals(1.0f, mBrowserControlsManager.getTopControlHiddenRatio(), MathUtils.EPSILON);

        final int reducedHeight = 20;
        mBrowserControlsManager.setTopControlsHeight(reducedHeight, 0);

        assertEquals(-reducedHeight, mBrowserControlsManager.getTopControlOffset());
        assertEquals(0f, mBrowserControlsManager.getTopVisibleContentOffset(), MathUtils.EPSILON);
        assertEquals(1.0f, mBrowserControlsManager.getTopControlHiddenRatio(), MathUtils.EPSILON);
        assertEquals(1.0f, mBrowserControlsManager.getBrowserControlHiddenRatio(), 0.0f);
    }

    @Test
    public void testOnConstraintsChangedShownSynchronizesWhenRendererAlreadyAtZeroOffset() {
        remakeWithoutSpy();
        attachActiveTab();

        mControlsDelegate.set(BrowserControlsState.BOTH);

        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsOffsetChanged(mTab, -TOOLBAR_HEIGHT, 0, 0, 0, 0);
        assertEquals(-TOOLBAR_HEIGHT, mBrowserControlsManager.getTopControlOffset());

        when(mTabBrowserControlsOffsetHelper.offsetInitialized()).thenReturn(true);
        when(mTabBrowserControlsOffsetHelper.topControlsOffset()).thenReturn(0);
        when(mTabBrowserControlsOffsetHelper.bottomControlsOffset()).thenReturn(0);

        mControlsDelegate.set(BrowserControlsState.SHOWN);

        assertEquals(0, mBrowserControlsManager.getTopControlOffset());
        assertEquals(
                (float) TOOLBAR_HEIGHT,
                mBrowserControlsManager.getTopVisibleContentOffset(),
                MathUtils.EPSILON);
    }

    @Test
    public void testOnConstraintsChangedShownDefersToRendererWhenOffsetsNonZero() {
        remakeWithoutSpy();
        attachActiveTab();
        when(mTab.isNativePage()).thenReturn(false);

        mControlsDelegate.set(BrowserControlsState.BOTH);

        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsOffsetChanged(mTab, -TOOLBAR_HEIGHT, 0, 0, 0, 0);
        assertEquals(-TOOLBAR_HEIGHT, mBrowserControlsManager.getTopControlOffset());

        when(mTabBrowserControlsOffsetHelper.offsetInitialized()).thenReturn(true);
        when(mTabBrowserControlsOffsetHelper.topControlsOffset()).thenReturn(-TOOLBAR_HEIGHT);

        mControlsDelegate.set(BrowserControlsState.SHOWN);

        // The renderer drives the show animation, so the offset is left untouched.
        assertEquals(-TOOLBAR_HEIGHT, mBrowserControlsManager.getTopControlOffset());
    }

    @Test
    public void testOnContentChangedSynchronizesCachedOffsetsAfterNativePage() {
        remakeWithoutSpy();
        attachActiveTab();

        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsOffsetChanged(mTab, -TOOLBAR_HEIGHT, 0, 0, 0, 0);
        assertEquals(-TOOLBAR_HEIGHT, mBrowserControlsManager.getTopControlOffset());

        when(mTab.isNativePage()).thenReturn(false);
        when(mTabBrowserControlsOffsetHelper.offsetInitialized()).thenReturn(true);
        when(mTabBrowserControlsOffsetHelper.topControlsOffset()).thenReturn(0);
        when(mTabBrowserControlsOffsetHelper.bottomControlsOffset()).thenReturn(0);
        when(mTabBrowserControlsOffsetHelper.contentOffset()).thenReturn(TOOLBAR_HEIGHT);
        when(mTabBrowserControlsOffsetHelper.topControlsMinHeightOffset()).thenReturn(0);
        when(mTabBrowserControlsOffsetHelper.bottomControlsMinHeightOffset()).thenReturn(0);

        mBrowserControlsManager.getTabControlsObserverForTesting().onContentChanged(mTab);

        assertEquals(0, mBrowserControlsManager.getTopControlOffset());
        assertEquals(TOOLBAR_HEIGHT, mBrowserControlsManager.getContentOffset());
        assertEquals(
                (float) TOOLBAR_HEIGHT,
                mBrowserControlsManager.getTopVisibleContentOffset(),
                MathUtils.EPSILON);
    }

    @Test
    public void testOnInteractabilityChangedShowsControlsOnNativePageWhenOffsetInitialized() {
        remakeWithoutSpy();
        attachActiveTab();

        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsOffsetChanged(mTab, -TOOLBAR_HEIGHT, 0, 0, 0, 0);
        assertEquals(-TOOLBAR_HEIGHT, mBrowserControlsManager.getTopControlOffset());

        when(mTab.isNativePage()).thenReturn(true);
        when(mTabBrowserControlsOffsetHelper.offsetInitialized()).thenReturn(true);
        when(mTabBrowserControlsOffsetHelper.topControlsOffset()).thenReturn(-TOOLBAR_HEIGHT);

        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onInteractabilityChanged(mTab, true);

        assertEquals(0, mBrowserControlsManager.getTopControlOffset());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOTTOM_CONTROLS_JANK_IMPROVEMENT)
    public void testOnConstraintsChanged_ForceRelayoutOnlyFromHidden() {
        remakeWithoutSpy();

        // Make view invisible so getAndroidControlsVisibility() != View.VISIBLE
        mContainerView.setVisibility(View.INVISIBLE);
        mContainerView.layout(0, 0, 0, 0);

        // Transition from BOTH to SHOWN should NOT force relayout.
        mControlsDelegate.set(BrowserControlsState.SHOWN);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(0, mContainerView.getWidth());

        // Transition to HIDDEN, then to SHOWN SHOULD force relayout.
        mControlsDelegate.set(BrowserControlsState.HIDDEN);
        RobolectricUtil.runAllBackgroundAndUi();
        mContainerView.setVisibility(View.INVISIBLE);
        mContainerView.layout(0, 0, 0, 0);

        mControlsDelegate.set(BrowserControlsState.SHOWN);
        RobolectricUtil.runAllBackgroundAndUi();
        assertThat(mContainerView.getWidth(), greaterThan(0));
    }

    @Test
    public void testConstraintsShown_cancelsInFlightHideAnimation() {
        remakeWithoutSpy();

        // Set position to BOTTOM, top heights to 0, bottom height to TOOLBAR_HEIGHT
        mBrowserControlsManager.setControlsPosition(
                ControlsPosition.BOTTOM, 0, 0, 0, TOOLBAR_HEIGHT, 0, 0);

        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);

        // Start hiding controls with animation
        mBrowserControlsManager.hideAndroidControls(true);

        // Animator should be initialized and running
        assertNotNull(
                "Animator should be initialized.",
                mBrowserControlsManager.getControlsAnimatorForTesting());
        assertTrue(mBrowserControlsManager.offsetOverridden());

        // Lock controls SHOWN persistently (e.g. bottom sheet opened).
        mBrowserControlsManager.getBrowserVisibilityDelegate().showControlsPersistent();
        ShadowLooper.idleMainLooper();

        assertNull(
                "Animator should be cancelled when constraints become SHOWN.",
                mBrowserControlsManager.getControlsAnimatorForTesting());
        assertFalse(mBrowserControlsManager.offsetOverridden());
        assertEquals(
                "Bottom control offset should be 0.",
                0,
                mBrowserControlsManager.getBottomControlOffset());

        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        assertEquals(
                "Bottom control offset should remain 0 after tasks finish.",
                0,
                mBrowserControlsManager.getBottomControlOffset());
    }

    @Test
    public void testShowAndroidControls_cancelsHideAnimatorAndClearsReference() {
        remakeWithoutSpy();

        // Set position to BOTTOM, top heights to 0, bottom height to TOOLBAR_HEIGHT
        mBrowserControlsManager.setControlsPosition(
                ControlsPosition.BOTTOM, 0, 0, 0, TOOLBAR_HEIGHT, 0, 0);

        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);

        mBrowserControlsManager.hideAndroidControls(/* animate= */ true);
        assertNotNull(mBrowserControlsManager.getBrowserDrivenHideAnimatorForTesting());

        mBrowserControlsManager.showAndroidControls(/* animate= */ true);
        assertNull(mBrowserControlsManager.getBrowserDrivenHideAnimatorForTesting());
    }

    @Test
    public void testConstraintsShown_doesNotCancelHeightChangeAnimation() {
        // Simulate that we can't animate native browser controls so browser-driven animation runs.
        when(mBrowserControlsManager.getTab()).thenReturn(null);
        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);

        mBrowserControlsManager.setBottomControlsHeight(TOOLBAR_HEIGHT + 10, 10);
        assertTrue(
                "Bottom controls should be animating.",
                mBrowserControlsManager.hasBottomControlsHeightAnimation());

        ValueAnimator animator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull("Height-change animator should be running.", animator);

        // Lock controls SHOWN persistently (e.g. bottom sheet opened).
        mBrowserControlsManager.getBrowserVisibilityDelegate().showControlsPersistent();
        assertSame(
                "Height-change animator should not be cancelled when constraints become SHOWN.",
                animator,
                mBrowserControlsManager.getControlsAnimatorForTesting());
        assertTrue(
                "Bottom controls should still be animating.",
                mBrowserControlsManager.hasBottomControlsHeightAnimation());

        // In Robolectric PAUSED looper mode, idling the looper runs Choreographer frames to
        // animation completion unless paused. Pausing ensures idleMainLooper verifies that
        // looper tasks do not abort the animator.
        animator.pause();
        ShadowLooper.idleMainLooper();
        assertSame(
                "Height-change animator should remain active after idling main looper.",
                animator,
                mBrowserControlsManager.getControlsAnimatorForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_stateUpdateWithoutAnimationSnapsRenderer() {
        stubTabWithUserData();
        when(mTab.isInitialized()).thenReturn(true);
        when(mTab.getWebContents()).thenReturn(mWebContents);

        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsStateUpdated(
                        mTab,
                        BrowserControlsState.SHOWN,
                        BrowserControlsState.BOTH,
                        /* animate= */ false);

        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        verify(mConstraintsHelperJni, times(1))
                .startBrowserControlsAnimation(
                        eq(mWebContents),
                        eq((float) TOOLBAR_HEIGHT),
                        eq(/* targetBottomControlsVisibleHeight= */ 0.f),
                        eq(/* durationMs= */ 0L),
                        eq(/* curveX1= */ 0.f),
                        eq(/* curveY1= */ 0.f),
                        eq(/* curveX2= */ 1.f),
                        eq(/* curveY2= */ 1.f));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_stateUpdateWithoutAnimationSnapsRendererOnce() {
        stubTabWithUserData();
        when(mTab.getWebContents()).thenReturn(mWebContents);

        // Hiding the controls without animation moves the Android controls, which snaps the
        // renderer. The state update must not send the same position again.
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsStateUpdated(
                        mTab,
                        BrowserControlsState.HIDDEN,
                        BrowserControlsState.BOTH,
                        /* animate= */ false);

        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        verify(mConstraintsHelperJni, times(1))
                .startBrowserControlsAnimation(
                        any(),
                        anyFloat(),
                        anyFloat(),
                        anyLong(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat());
        verify(mConstraintsHelperJni)
                .startBrowserControlsAnimation(
                        eq(mWebContents),
                        eq(/* targetTopControlsVisibleHeight= */ 0.f),
                        eq(/* targetBottomControlsVisibleHeight= */ 0.f),
                        eq(/* durationMs= */ 0L),
                        eq(/* curveX1= */ 0.f),
                        eq(/* curveY1= */ 0.f),
                        eq(/* curveX2= */ 1.f),
                        eq(/* curveY2= */ 1.f));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_animatedStateUpdateAnimatesRendererTheSameWay() {
        stubTabWithUserData();
        when(mTab.getWebContents()).thenReturn(mWebContents);

        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsStateUpdated(
                        mTab,
                        BrowserControlsState.HIDDEN,
                        BrowserControlsState.BOTH,
                        /* animate= */ true);

        // The Android controls and the renderer animate to the same visible heights, with the
        // same duration and the same linear easing curve.
        ValueAnimator animator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(animator);
        assertTrue(animator.getInterpolator() instanceof PathInterpolator);
        assertEquals(
                mBrowserControlsManager.getControlsAnimationDurationMsForTesting(),
                animator.getDuration());
        verify(mConstraintsHelperJni)
                .startBrowserControlsAnimation(
                        eq(mWebContents),
                        eq(/* targetTopControlsVisibleHeight= */ 0.f),
                        eq(/* targetBottomControlsVisibleHeight= */ 0.f),
                        eq(animator.getDuration()),
                        eq(/* curveX1= */ 0.f),
                        eq(/* curveY1= */ 0.f),
                        eq(/* curveX2= */ 1.f),
                        eq(/* curveY2= */ 1.f));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_animationsDisabledSnapsRenderer() {
        stubTabWithUserData();
        when(mTab.getWebContents()).thenReturn(mWebContents);
        // E.g. with "Remove animations", the Android controls animation ends right away, so the
        // renderer must not animate either.
        ValueAnimator.setDurationScale(0.f);
        try {
            mBrowserControlsManager
                    .getTabControlsObserverForTesting()
                    .onBrowserControlsStateUpdated(
                            mTab,
                            BrowserControlsState.HIDDEN,
                            BrowserControlsState.BOTH,
                            /* animate= */ true);
        } finally {
            ValueAnimator.setDurationScale(1.f);
        }

        verify(mConstraintsHelperJni)
                .startBrowserControlsAnimation(
                        eq(mWebContents),
                        eq(/* targetTopControlsVisibleHeight= */ 0.f),
                        eq(/* targetBottomControlsVisibleHeight= */ 0.f),
                        eq(/* durationMs= */ 0L),
                        eq(/* curveX1= */ 0.f),
                        eq(/* curveY1= */ 0.f),
                        eq(/* curveX2= */ 1.f),
                        eq(/* curveY2= */ 1.f));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_cancelledAnimationSnapsRenderer() {
        stubTabWithUserData();
        when(mTab.isInitialized()).thenReturn(true);
        when(mTab.getWebContents()).thenReturn(mWebContents);
        // Hide the controls, then start showing them.
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsStateUpdated(
                        mTab,
                        BrowserControlsState.HIDDEN,
                        BrowserControlsState.BOTH,
                        /* animate= */ false);
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsStateUpdated(
                        mTab,
                        BrowserControlsState.SHOWN,
                        BrowserControlsState.BOTH,
                        /* animate= */ true);
        assertNotNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        clearInvocations(mConstraintsHelperJni);

        // Cancelling the animation moves the Android controls to the end of the animation right
        // away, so the renderer must jump there too instead of finishing its animation.
        mBrowserControlsManager.restoreControlsPositions();

        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        assertEquals(0, mBrowserControlsManager.getTopControlOffset());
        verify(mConstraintsHelperJni)
                .startBrowserControlsAnimation(
                        eq(mWebContents),
                        eq((float) TOOLBAR_HEIGHT),
                        eq(/* targetBottomControlsVisibleHeight= */ 0.f),
                        eq(/* durationMs= */ 0L),
                        eq(/* curveX1= */ 0.f),
                        eq(/* curveY1= */ 0.f),
                        eq(/* curveX2= */ 1.f),
                        eq(/* curveY2= */ 1.f));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_unforcedStateUpdateDoesNothing() {
        when(mBrowserControlsManager.getTab()).thenReturn(mTab);
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsStateUpdated(
                        mTab,
                        BrowserControlsState.BOTH,
                        BrowserControlsState.BOTH,
                        /* animate= */ true);

        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        verify(mConstraintsHelperJni, never())
                .startBrowserControlsAnimation(
                        any(),
                        anyFloat(),
                        anyFloat(),
                        anyLong(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_setTabAppliesHiddenConstraintsSentBeforeTabWasCurrent() {
        // Hold a show token, so that showControlsTransient() in setTab() doesn't change the
        // browser's constraints, and attach a tab that isn't interactable, so that
        // restoreControlsPositions() doesn't run. Neither of them moves the controls then.
        mControlsDelegate.showControlsPersistent();
        BrowserControlsVisibilityDelegate constraints =
                new BrowserControlsVisibilityDelegate(BrowserControlsState.BOTH);
        MockTab tab = createTabWithConstraints(constraints, /* isUserInteractable= */ false);
        notifyAddTab(tab);

        // The tab's constraints become HIDDEN before it's the current tab, e.g. a Trusted Web
        // Activity verifying its origin, so its state update is dropped.
        constraints.set(BrowserControlsState.HIDDEN);
        assertEquals(0, mBrowserControlsManager.getTopControlOffset());

        // Once the tab is the current tab, its HIDDEN constraints hide the controls, and the
        // renderer is told where they are once.
        clearInvocations(mConstraintsHelperJni);
        mActivityTabProvider.setForTesting(tab);
        assertEquals(-TOOLBAR_HEIGHT, mBrowserControlsManager.getTopControlOffset());
        assertEquals(0, mBrowserControlsManager.getContentOffset());
        assertTrue(mBrowserControlsManager.areBrowserControlsAtMinHeight());
        verify(mConstraintsHelperJni, times(1))
                .startBrowserControlsAnimation(
                        any(),
                        anyFloat(),
                        anyFloat(),
                        anyLong(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat());

        destroyTab(tab);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_setTabDoesNotHideControlsForShownConstraints() {
        // E.g. the tab is still loading when it becomes the current tab.
        BrowserControlsVisibilityDelegate constraints =
                new BrowserControlsVisibilityDelegate(BrowserControlsState.SHOWN);
        MockTab tab = createTabWithConstraints(constraints, /* isUserInteractable= */ true);
        notifyAddTab(tab);

        mActivityTabProvider.setForTesting(tab);
        assertEquals(0, mBrowserControlsManager.getTopControlOffset());
        assertEquals(TOOLBAR_HEIGHT, mBrowserControlsManager.getContentOffset());

        destroyTab(tab);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_stateUpdateForOtherTabDoesNothing() {
        when(mBrowserControlsManager.getTab()).thenReturn(mTab);
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsStateUpdated(
                        mock(Tab.class),
                        BrowserControlsState.HIDDEN,
                        BrowserControlsState.BOTH,
                        /* animate= */ true);

        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        assertEquals(0, mBrowserControlsManager.getTopControlOffset());
        verify(mConstraintsHelperJni, never())
                .startBrowserControlsAnimation(
                        any(),
                        anyFloat(),
                        anyFloat(),
                        anyLong(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_stateUpdateForNativePageDoesNothing() {
        when(mBrowserControlsManager.getTab()).thenReturn(mTab);
        when(mTab.isNativePage()).thenReturn(true);

        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsStateUpdated(
                        mTab,
                        BrowserControlsState.HIDDEN,
                        BrowserControlsState.BOTH,
                        /* animate= */ true);

        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        assertEquals(0, mBrowserControlsManager.getTopControlOffset());
        verify(mConstraintsHelperJni, never())
                .startBrowserControlsAnimation(
                        any(),
                        anyFloat(),
                        anyFloat(),
                        anyLong(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_hiddenStateUpdateHidesWhileBrowserShowsControls() {
        stubTabWithUserData();
        when(mTab.getWebContents()).thenReturn(mWebContents);

        // The browser shows the controls, but the tab's constraints, which take precedence when
        // HIDDEN (e.g. a TWA in app mode), hide them.
        mControlsDelegate.showControlsPersistent();
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsStateUpdated(
                        mTab,
                        BrowserControlsState.HIDDEN,
                        BrowserControlsState.BOTH,
                        /* animate= */ false);

        assertEquals(-TOOLBAR_HEIGHT, mBrowserControlsManager.getTopControlOffset());
        verify(mConstraintsHelperJni)
                .startBrowserControlsAnimation(
                        eq(mWebContents),
                        eq(/* targetTopControlsVisibleHeight= */ 0.f),
                        eq(/* targetBottomControlsVisibleHeight= */ 0.f),
                        eq(/* durationMs= */ 0L),
                        eq(/* curveX1= */ 0.f),
                        eq(/* curveY1= */ 0.f),
                        eq(/* curveX2= */ 1.f),
                        eq(/* curveY2= */ 1.f));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_heightChangeAnimationAnimatesRendererTheSameWay() {
        stubTabWithUserData();
        when(mTab.getWebContents()).thenReturn(mWebContents);
        // Height changes are animated from the browser when native animations aren't available.
        when(mTab.isUserInteractable()).thenReturn(false);

        final int topControlsHeight = TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT;
        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);
        mBrowserControlsManager.setTopControlsHeight(topControlsHeight, EXTRA_TOP_CONTROL_HEIGHT);

        // The renderer animates to the new heights with the same duration and curve.
        ValueAnimator animator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(animator);
        verify(mConstraintsHelperJni)
                .startBrowserControlsAnimation(
                        eq(mWebContents),
                        eq((float) topControlsHeight),
                        eq(/* targetBottomControlsVisibleHeight= */ 0.f),
                        eq(animator.getDuration()),
                        eq(/* curveX1= */ 0.f),
                        eq(/* curveY1= */ 0.f),
                        eq(/* curveX2= */ 1.f),
                        eq(/* curveY2= */ 1.f));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_heightChangeResendsPositionToRenderer() {
        stubInteractableTab();
        when(mTab.getWebContents()).thenReturn(mWebContents);

        // Adding bottom controls doesn't move the controls, but the renderer keeps the visible
        // heights it was last sent, so it's sent the new ones.
        final int bottomControlsHeight = 50;
        mBrowserControlsManager.setBottomControlsHeight(bottomControlsHeight, 0);

        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        verify(mConstraintsHelperJni, times(1))
                .startBrowserControlsAnimation(
                        any(),
                        anyFloat(),
                        anyFloat(),
                        anyLong(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat());
        verify(mConstraintsHelperJni)
                .startBrowserControlsAnimation(
                        eq(mWebContents),
                        eq(/* targetTopControlsVisibleHeight= */ (float) TOOLBAR_HEIGHT),
                        eq(/* targetBottomControlsVisibleHeight= */ (float) bottomControlsHeight),
                        eq(/* durationMs= */ 0L),
                        eq(/* curveX1= */ 0.f),
                        eq(/* curveY1= */ 0.f),
                        eq(/* curveX2= */ 1.f),
                        eq(/* curveY2= */ 1.f));
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.CONTROLS_IN_BROWSER,
        ChromeFeatureList.BROWSER_CONTROLS_SNAP_ON_HEIGHT_CHANGE
    })
    public void testControlsInBrowser_heightChangeThatMovesControlsSendsPositionOnce() {
        stubTabWithUserData();
        when(mTab.getWebContents()).thenReturn(mWebContents);

        // Snapping to the new top controls height moves the controls, which sends the renderer
        // the new position. The height change must not send it again.
        final int topControlsHeight = TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT;
        mBrowserControlsManager.setTopControlsHeight(topControlsHeight, EXTRA_TOP_CONTROL_HEIGHT);

        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        verify(mConstraintsHelperJni, times(1))
                .startBrowserControlsAnimation(
                        any(),
                        anyFloat(),
                        anyFloat(),
                        anyLong(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat());
        verify(mConstraintsHelperJni)
                .startBrowserControlsAnimation(
                        eq(mWebContents),
                        eq(/* targetTopControlsVisibleHeight= */ (float) topControlsHeight),
                        eq(/* targetBottomControlsVisibleHeight= */ 0.f),
                        eq(/* durationMs= */ 0L),
                        eq(/* curveX1= */ 0.f),
                        eq(/* curveY1= */ 0.f),
                        eq(/* curveX2= */ 1.f),
                        eq(/* curveY2= */ 1.f));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_heightChangeSendsPositionForNonInteractableTab() {
        stubTabWithUserData();
        when(mTab.getWebContents()).thenReturn(mWebContents);
        // E.g. while the tab switcher is showing.
        when(mTab.isUserInteractable()).thenReturn(false);

        final int bottomControlsHeight = 50;
        mBrowserControlsManager.setBottomControlsHeight(bottomControlsHeight, 0);

        verify(mConstraintsHelperJni)
                .startBrowserControlsAnimation(
                        eq(mWebContents),
                        eq(/* targetTopControlsVisibleHeight= */ (float) TOOLBAR_HEIGHT),
                        eq(/* targetBottomControlsVisibleHeight= */ (float) bottomControlsHeight),
                        eq(/* durationMs= */ 0L),
                        eq(/* curveX1= */ 0.f),
                        eq(/* curveY1= */ 0.f),
                        eq(/* curveX2= */ 1.f),
                        eq(/* curveY2= */ 1.f));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_animatedHeightChangeKeepsHiddenControlsHidden() {
        stubInteractableTab();
        when(mTab.getWebContents()).thenReturn(mWebContents);
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsStateUpdated(
                        mTab,
                        BrowserControlsState.HIDDEN,
                        BrowserControlsState.BOTH,
                        /* animate= */ false);
        clearInvocations(mConstraintsHelperJni);

        // The controls stay hidden at the new height, and the renderer is told once.
        final int topControlsHeight = TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT;
        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);
        mBrowserControlsManager.setTopControlsHeight(topControlsHeight, 0);

        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        assertEquals(-topControlsHeight, mBrowserControlsManager.getTopControlOffset());
        verify(mConstraintsHelperJni, times(1))
                .startBrowserControlsAnimation(
                        any(),
                        anyFloat(),
                        anyFloat(),
                        anyLong(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat());
        verify(mConstraintsHelperJni)
                .startBrowserControlsAnimation(
                        eq(mWebContents),
                        eq(/* targetTopControlsVisibleHeight= */ 0.f),
                        eq(/* targetBottomControlsVisibleHeight= */ 0.f),
                        eq(/* durationMs= */ 0L),
                        eq(/* curveX1= */ 0.f),
                        eq(/* curveY1= */ 0.f),
                        eq(/* curveX2= */ 1.f),
                        eq(/* curveY2= */ 1.f));
    }

    /** Verifies that the renderer was told once to jump to the given visible heights. */
    private void verifyRendererSnappedOnceTo(float topVisibleHeight, float bottomVisibleHeight) {
        verify(mConstraintsHelperJni, times(1))
                .startBrowserControlsAnimation(
                        any(),
                        anyFloat(),
                        anyFloat(),
                        anyLong(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat());
        verify(mConstraintsHelperJni)
                .startBrowserControlsAnimation(
                        eq(mWebContents),
                        eq(topVisibleHeight),
                        eq(bottomVisibleHeight),
                        eq(/* durationMs= */ 0L),
                        eq(/* curveX1= */ 0.f),
                        eq(/* curveY1= */ 0.f),
                        eq(/* curveX2= */ 1.f),
                        eq(/* curveY2= */ 1.f));
    }

    /** Hides the controls without animation, as if the user scrolled them off. */
    private void hideControlsWithoutAnimation() {
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsStateUpdated(
                        mTab,
                        BrowserControlsState.HIDDEN,
                        BrowserControlsState.BOTH,
                        /* animate= */ false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_bottomHeightChangeKeepsHiddenControlsHidden() {
        stubInteractableTab();
        when(mTab.getWebContents()).thenReturn(mWebContents);
        hideControlsWithoutAnimation();
        clearInvocations(mConstraintsHelperJni);

        final int bottomControlsHeight = 50;
        mBrowserControlsManager.setBottomControlsHeight(bottomControlsHeight, 0);

        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        assertEquals(-TOOLBAR_HEIGHT, mBrowserControlsManager.getTopControlOffset());
        assertEquals(bottomControlsHeight, mBrowserControlsManager.getBottomControlOffset());
        verifyRendererSnappedOnceTo(0.f, 0.f);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_topHeightChangeKeepsHiddenControlsHidden() {
        stubTabWithUserData();
        when(mTab.getWebContents()).thenReturn(mWebContents);
        hideControlsWithoutAnimation();
        clearInvocations(mConstraintsHelperJni);

        final int topControlsHeight = TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT;
        mBrowserControlsManager.setTopControlsHeight(topControlsHeight, 0);

        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        assertEquals(-topControlsHeight, mBrowserControlsManager.getTopControlOffset());
        verifyRendererSnappedOnceTo(0.f, 0.f);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_heightChangeDuringHideKeepsControlsHidden() {
        stubInteractableTab();
        when(mTab.getWebContents()).thenReturn(mWebContents);
        notifySnapHint(
                BrowserControlsSnapHintAction.CAN_HIDE,
                /* slowness= */ 1.f,
                /* isScrollEndOrInertial= */ false);
        assertNotNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        clearInvocations(mConstraintsHelperJni);

        // The hide stops, and the controls and the renderer jump to hidden at the new height.
        final int topControlsHeight = TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT;
        mBrowserControlsManager.setTopControlsHeight(topControlsHeight, 0);

        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        assertEquals(-topControlsHeight, mBrowserControlsManager.getTopControlOffset());
        verifyRendererSnappedOnceTo(0.f, 0.f);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_heightChangeAnimationStartsBeforeItsFirstFrame() {
        stubInteractableTab();
        when(mTab.getWebContents()).thenReturn(mWebContents);
        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);
        clearInvocations(mBrowserControlsStateProviderObserver);

        // Starting the animator runs its first frame right away, which observers must see as
        // part of the height change animation.
        mBrowserControlsManager.setBottomControlsHeight(50, 0);
        assertNotNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        InOrder inOrder = inOrder(mBrowserControlsStateProviderObserver);
        inOrder.verify(mBrowserControlsStateProviderObserver)
                .onBottomControlsHeightAnimationStarted();
        inOrder.verify(mBrowserControlsStateProviderObserver)
                .onControlsOffsetChanged(
                        anyInt(),
                        anyInt(),
                        anyBoolean(),
                        anyInt(),
                        anyInt(),
                        anyBoolean(),
                        anyBoolean(),
                        anyBoolean());
        verify(mBrowserControlsStateProviderObserver, times(1))
                .onBottomControlsHeightAnimationStarted();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_heightChangeForHiddenControlsHasNoHeightAnimation() {
        stubInteractableTab();
        when(mTab.getWebContents()).thenReturn(mWebContents);
        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);

        // Hidden controls move to the new heights without animation.
        hideControlsWithoutAnimation();
        mBrowserControlsManager.setTopControlsHeight(TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT, 0);
        mBrowserControlsManager.setBottomControlsHeight(50, 0);
        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        assertFalse(mBrowserControlsManager.hasTopControlsHeightAnimationForTesting());
        assertFalse(mBrowserControlsManager.hasBottomControlsHeightAnimation());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_heightSnapDropsQueuedSnapHint() {
        stubInteractableTab();
        when(mTab.getWebContents()).thenReturn(mWebContents);
        hideControlsWithoutAnimation();
        notifySnapHint(
                BrowserControlsSnapHintAction.CAN_SHOW,
                /* slowness= */ 1.f,
                /* isScrollEndOrInertial= */ false);
        assertNotNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        // Queued while the show runs.
        notifySnapHint(
                BrowserControlsSnapHintAction.CAN_HIDE,
                /* slowness= */ 1.f,
                /* isScrollEndOrInertial= */ true);

        // A height change without animation stops the show and moves the controls to the new
        // heights, dropping the queued hint.
        mBrowserControlsManager.setBottomControlsHeight(50, 0);
        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());

        // So a later animation's end doesn't apply it.
        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);
        mBrowserControlsManager.setTopControlsHeight(TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT, 0);
        ValueAnimator heightAnimator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(heightAnimator);
        heightAnimator.end();
        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        assertEquals(0, mBrowserControlsManager.getTopControlOffset());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_heightChangeDuringShowShowsControls() {
        stubInteractableTab();
        when(mTab.getWebContents()).thenReturn(mWebContents);
        hideControlsWithoutAnimation();
        notifySnapHint(
                BrowserControlsSnapHintAction.CAN_SHOW,
                /* slowness= */ 1.f,
                /* isScrollEndOrInertial= */ false);
        assertNotNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        clearInvocations(mConstraintsHelperJni);

        // The show stops, and the controls and the renderer jump to shown at the new height.
        final int bottomControlsHeight = 50;
        mBrowserControlsManager.setBottomControlsHeight(bottomControlsHeight, 0);

        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        assertEquals(0, mBrowserControlsManager.getTopControlOffset());
        assertEquals(0, mBrowserControlsManager.getBottomControlOffset());
        verifyRendererSnappedOnceTo((float) TOOLBAR_HEIGHT, (float) bottomControlsHeight);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_heightChangeDuringHeightChangeAnimationKeepsControlsShown() {
        stubInteractableTab();
        when(mTab.getWebContents()).thenReturn(mWebContents);
        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);
        mBrowserControlsManager.setTopControlsHeight(TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT, 0);
        ValueAnimator heightAnimator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(heightAnimator);
        heightAnimator.setCurrentFraction(0.5f);
        assertNotEquals(0, mBrowserControlsManager.getTopControlOffset());

        // The controls are on their way to fully shown, so another height change animates them
        // too rather than hiding them.
        mBrowserControlsManager.setTopControlsHeight(TOOLBAR_HEIGHT, 0);
        ValueAnimator secondHeightAnimator =
                mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(secondHeightAnimator);
        assertNotEquals(heightAnimator, secondHeightAnimator);
        secondHeightAnimator.end();
        assertEquals(0, mBrowserControlsManager.getTopControlOffset());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_cancelledHeightChangeAnimationEnds() {
        stubInteractableTab();
        when(mTab.isInitialized()).thenReturn(true);
        when(mTab.getWebContents()).thenReturn(mWebContents);
        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);

        // An animated hide replaces the height change animation.
        mBrowserControlsManager.setTopControlsHeight(TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT, 0);
        assertTrue(mBrowserControlsManager.hasTopControlsHeightAnimationForTesting());
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsStateUpdated(
                        mTab,
                        BrowserControlsState.BOTH,
                        BrowserControlsState.HIDDEN,
                        /* animate= */ true);
        assertFalse(mBrowserControlsManager.hasTopControlsHeightAnimationForTesting());
        mBrowserControlsManager.getControlsAnimatorForTesting().end();

        // A state update without animation cancels the height change animation.
        mBrowserControlsManager.showAndroidControls(/* animate= */ false);
        mBrowserControlsManager.setBottomControlsHeight(100, 0);
        assertTrue(mBrowserControlsManager.hasBottomControlsHeightAnimation());
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsStateUpdated(
                        mTab,
                        BrowserControlsState.BOTH,
                        BrowserControlsState.SHOWN,
                        /* animate= */ false);
        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        assertFalse(mBrowserControlsManager.hasBottomControlsHeightAnimation());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_hideDuringHeightChangeAnimationHidesControls() {
        stubInteractableTab();
        when(mTab.getWebContents()).thenReturn(mWebContents);
        final int topControlsHeight = TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT;
        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);
        mBrowserControlsManager.setTopControlsHeight(topControlsHeight, 0);
        ValueAnimator heightAnimator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(heightAnimator);

        // An animated hide replaces the height change animation.
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsStateUpdated(
                        mTab,
                        BrowserControlsState.BOTH,
                        BrowserControlsState.HIDDEN,
                        /* animate= */ true);
        ValueAnimator hideAnimator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(hideAnimator);
        assertNotEquals(heightAnimator, hideAnimator);
        hideAnimator.end();
        assertEquals(-topControlsHeight, mBrowserControlsManager.getTopControlOffset());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_hiddenTopControlsShrinkingToZeroStayHidden() {
        stubInteractableTab();
        when(mTab.getWebContents()).thenReturn(mWebContents);
        hideControlsWithoutAnimation();

        // Clamped to the new height of 0, the hidden controls' offset reads as fully shown, but
        // they were hidden, so they aren't animated back onscreen.
        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);
        mBrowserControlsManager.setTopControlsHeight(0, 0);

        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        assertEquals(0, mBrowserControlsManager.getTopControlOffset());
        assertEquals(0, mBrowserControlsManager.getContentOffset());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_hiddenBottomControlsShrinkingToZeroStayHidden() {
        stubInteractableTab();
        when(mTab.getWebContents()).thenReturn(mWebContents);
        mBrowserControlsManager.setTopControlsHeight(0, 0);
        mBrowserControlsManager.setBottomControlsHeight(50, 0);
        hideControlsWithoutAnimation();
        assertEquals(50, mBrowserControlsManager.getBottomControlOffset());

        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);
        mBrowserControlsManager.setBottomControlsHeight(0, 0);

        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        assertEquals(0, mBrowserControlsManager.getBottomControlOffset());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.CONTROLS_IN_BROWSER, ChromeFeatureList.ANDROID_BOTTOM_BAR})
    public void testControlsInBrowser_heightChangeOnNtpWithScrollOffKeepsTopControlsShown() {
        stubInteractableTab();
        // An NTP with scroll off, where only the bottom controls hide.
        when(mTab.isNativePage()).thenReturn(true);
        NativePage nativePage = Mockito.mock(NativePage.class);
        when(nativePage.getHost()).thenReturn("newtab");
        when(mTab.getNativePage()).thenReturn(nativePage);
        final int bottomControlsHeight = 50;
        mBrowserControlsManager.setBottomControlsHeight(bottomControlsHeight, 0);
        mBrowserControlsManager.hideAndroidControls(/* animate= */ true);
        mBrowserControlsManager.getControlsAnimatorForTesting().end();
        assertEquals(0, mBrowserControlsManager.getTopControlOffset());
        assertEquals(bottomControlsHeight, mBrowserControlsManager.getBottomControlOffset());

        // The bottom controls stay hidden at the new heights, and the top controls stay shown.
        final int topControlsHeight = TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT;
        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);
        mBrowserControlsManager.setTopControlsHeight(topControlsHeight, 0);

        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        assertEquals(0, mBrowserControlsManager.getTopControlOffset());
        assertEquals(topControlsHeight, mBrowserControlsManager.getContentOffset());
        assertEquals(bottomControlsHeight, mBrowserControlsManager.getBottomControlOffset());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_topHeightChangeAnimationKeepsBottomControlsShown() {
        stubInteractableTab();
        when(mTab.getWebContents()).thenReturn(mWebContents);
        mBrowserControlsManager.setBottomControlsHeight(50, 0);
        assertEquals(0, mBrowserControlsManager.getBottomControlOffset());

        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);
        mBrowserControlsManager.setTopControlsHeight(TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT, 0);
        ValueAnimator heightAnimator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(heightAnimator);

        // The bottom controls, whose height didn't change, stay fully shown throughout.
        heightAnimator.setCurrentFraction(0.f);
        assertEquals(0, mBrowserControlsManager.getBottomControlOffset());
        heightAnimator.setCurrentFraction(0.5f);
        assertEquals(0, mBrowserControlsManager.getBottomControlOffset());
        heightAnimator.end();
        assertEquals(0, mBrowserControlsManager.getBottomControlOffset());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_bottomHeightChangeAnimatesVisibleHeightForward() {
        stubInteractableTab();
        when(mTab.getWebContents()).thenReturn(mWebContents);
        mBrowserControlsManager.setBottomControlsHeight(50, 0);

        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);
        mBrowserControlsManager.setBottomControlsHeight(100, 0);
        ValueAnimator heightAnimator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(heightAnimator);

        // The visible height goes from 50 to 100, so the hidden part goes from 50 to 0.
        heightAnimator.setCurrentFraction(0.f);
        assertEquals(50, mBrowserControlsManager.getBottomControlOffset());
        heightAnimator.setCurrentFraction(0.5f);
        assertEquals(25, mBrowserControlsManager.getBottomControlOffset());
        heightAnimator.end();
        assertEquals(0, mBrowserControlsManager.getBottomControlOffset());
        assertFalse(mBrowserControlsManager.hasBottomControlsHeightAnimation());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_topHeightChangeAnimationEnds() {
        stubInteractableTab();
        when(mTab.getWebContents()).thenReturn(mWebContents);
        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);
        mBrowserControlsManager.setTopControlsHeight(TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT, 0);
        ValueAnimator heightAnimator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(heightAnimator);
        assertTrue(mBrowserControlsManager.hasTopControlsHeightAnimationForTesting());

        heightAnimator.end();
        assertEquals(0, mBrowserControlsManager.getTopControlOffset());
        assertFalse(mBrowserControlsManager.hasTopControlsHeightAnimationForTesting());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testStateUpdateIgnoredWithoutControlsInBrowser() {
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsStateUpdated(
                        mTab,
                        BrowserControlsState.HIDDEN,
                        BrowserControlsState.BOTH,
                        /* animate= */ true);

        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        verify(mConstraintsHelperJni, never())
                .startBrowserControlsAnimation(
                        any(),
                        anyFloat(),
                        anyFloat(),
                        anyLong(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat());
    }

    private void notifySnapHint(
            @BrowserControlsSnapHintAction int action,
            float slowness,
            boolean isScrollEndOrInertial) {
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsSnapHintChanged(mTab, action, slowness, isScrollEndOrInertial);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_snapHintHidesControlsAndRenderer() {
        stubInteractableTab();
        when(mTab.getWebContents()).thenReturn(mWebContents);

        // The slowest scroll uses the full duration.
        notifySnapHint(
                BrowserControlsSnapHintAction.CAN_HIDE,
                /* slowness= */ 1.f,
                /* isScrollEndOrInertial= */ false);

        ValueAnimator animator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(animator);
        assertTrue(animator.getInterpolator() instanceof PathInterpolator);
        assertEquals(
                mBrowserControlsManager.getControlsAnimationDurationMsForTesting(),
                animator.getDuration());
        verify(mConstraintsHelperJni)
                .startBrowserControlsAnimation(
                        eq(mWebContents),
                        eq(/* targetTopControlsVisibleHeight= */ 0.f),
                        eq(/* targetBottomControlsVisibleHeight= */ 0.f),
                        eq(animator.getDuration()),
                        eq(/* curveX1= */ 0.f),
                        eq(/* curveY1= */ 0.f),
                        eq(/* curveX2= */ 1.f),
                        eq(/* curveY2= */ 1.f));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_fastScrollSnapsFaster() {
        stubInteractableTab();
        notifySnapHint(
                BrowserControlsSnapHintAction.CAN_HIDE,
                /* slowness= */ 0.f,
                /* isScrollEndOrInertial= */ false);

        ValueAnimator animator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(animator);
        assertEquals(75, animator.getDuration());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_snapHintHidesOncePerScroll() {
        stubInteractableTab();
        notifySnapHint(
                BrowserControlsSnapHintAction.CAN_HIDE,
                /* slowness= */ 1.f,
                /* isScrollEndOrInertial= */ false);
        mBrowserControlsManager.getControlsAnimatorForTesting().end();

        // Scrolling back up shows the controls again.
        notifySnapHint(
                BrowserControlsSnapHintAction.CAN_SHOW,
                /* slowness= */ 1.f,
                /* isScrollEndOrInertial= */ false);
        ValueAnimator showAnimator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(showAnimator);
        showAnimator.end();

        // Scrolling down again in the same scroll does not hide them again...
        notifySnapHint(
                BrowserControlsSnapHintAction.CAN_HIDE,
                /* slowness= */ 1.f,
                /* isScrollEndOrInertial= */ false);
        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());

        // ...until the user lifts their finger.
        notifySnapHint(
                BrowserControlsSnapHintAction.CAN_HIDE,
                /* slowness= */ 1.f,
                /* isScrollEndOrInertial= */ true);
        assertNotNull(mBrowserControlsManager.getControlsAnimatorForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_snapHintDuringAnimationAppliedWhenItEnds() {
        stubInteractableTab();
        notifySnapHint(
                BrowserControlsSnapHintAction.CAN_HIDE,
                /* slowness= */ 1.f,
                /* isScrollEndOrInertial= */ false);
        ValueAnimator hideAnimator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(hideAnimator);

        // Scrolling back up during the hide doesn't interrupt it. The renderer doesn't send the
        // hint again during this scroll, so it's applied when the hide ends.
        notifySnapHint(
                BrowserControlsSnapHintAction.CAN_SHOW,
                /* slowness= */ 1.f,
                /* isScrollEndOrInertial= */ false);
        assertSame(hideAnimator, mBrowserControlsManager.getControlsAnimatorForTesting());

        hideAnimator.end();
        ValueAnimator showAnimator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(showAnimator);
        assertNotEquals(hideAnimator, showAnimator);
        showAnimator.end();
        assertEquals(0, mBrowserControlsManager.getTopControlOffset());

        // The hint is only applied once.
        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_snapHintDuringStateUpdateAnimationAppliedWhenItEnds() {
        stubInteractableTab();
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsStateUpdated(
                        mTab,
                        BrowserControlsState.BOTH,
                        BrowserControlsState.HIDDEN,
                        /* animate= */ true);
        ValueAnimator hideAnimator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(hideAnimator);

        // A hint during an animation that a snap hint didn't start is applied when it ends too.
        notifySnapHint(
                BrowserControlsSnapHintAction.CAN_SHOW,
                /* slowness= */ 1.f,
                /* isScrollEndOrInertial= */ true);
        assertSame(hideAnimator, mBrowserControlsManager.getControlsAnimatorForTesting());

        hideAnimator.end();
        ValueAnimator showAnimator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(showAnimator);
        showAnimator.end();
        assertEquals(0, mBrowserControlsManager.getTopControlOffset());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_stateUpdateDropsSnapHintDuringAnimation() {
        stubInteractableTab();
        notifySnapHint(
                BrowserControlsSnapHintAction.CAN_HIDE,
                /* slowness= */ 1.f,
                /* isScrollEndOrInertial= */ false);
        ValueAnimator hideAnimator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(hideAnimator);
        notifySnapHint(
                BrowserControlsSnapHintAction.CAN_SHOW,
                /* slowness= */ 1.f,
                /* isScrollEndOrInertial= */ false);

        // The state update decides where the controls go instead of the waiting hint.
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsStateUpdated(
                        mTab,
                        BrowserControlsState.BOTH,
                        BrowserControlsState.HIDDEN,
                        /* animate= */ true);
        assertSame(hideAnimator, mBrowserControlsManager.getControlsAnimatorForTesting());
        hideAnimator.end();

        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        assertEquals(-TOOLBAR_HEIGHT, mBrowserControlsManager.getTopControlOffset());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testSnapHintDoesNotAnimateWithoutControlsInBrowser() {
        when(mBrowserControlsManager.getTab()).thenReturn(mTab);
        when(mTab.isUserInteractable()).thenReturn(true);
        notifySnapHint(
                BrowserControlsSnapHintAction.CAN_HIDE,
                /* slowness= */ 1.f,
                /* isScrollEndOrInertial= */ false);
        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
    }

    /** Makes the tab's recorded offsets those of fully shown controls without min heights. */
    private void recordOffsetsWithoutMinHeightsForTab() {
        when(mTabBrowserControlsOffsetHelper.offsetInitialized()).thenReturn(true);
        when(mTabBrowserControlsOffsetHelper.topControlsOffset()).thenReturn(0);
        when(mTabBrowserControlsOffsetHelper.bottomControlsOffset()).thenReturn(0);
        when(mTabBrowserControlsOffsetHelper.contentOffset()).thenReturn(TOOLBAR_HEIGHT);
        when(mTabBrowserControlsOffsetHelper.topControlsMinHeightOffset()).thenReturn(0);
        when(mTabBrowserControlsOffsetHelper.bottomControlsMinHeightOffset()).thenReturn(0);
    }

    @Test
    public void testMinHeightOffsetsAreRestoredFromTab() {
        stubInteractableTab();
        when(mTab.isInitialized()).thenReturn(true);
        when(mTab.getWebContents()).thenReturn(mWebContents);
        mBrowserControlsManager.setTopControlsHeight(TOOLBAR_HEIGHT, 10);
        mBrowserControlsManager.setBottomControlsHeight(BOTTOM_CHIN_HEIGHT, BOTTOM_CHIN_HEIGHT);

        recordOffsetsWithoutMinHeightsForTab();
        mBrowserControlsManager.restoreControlsPositions();

        assertEquals(0, mBrowserControlsManager.getTopControlsMinHeightOffset());
        assertEquals(0, mBrowserControlsManager.getBottomControlsMinHeightOffset());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_minHeightOffsetsAreMinHeightsAtRest() {
        stubInteractableTab();
        when(mTab.getWebContents()).thenReturn(mWebContents);
        mBrowserControlsManager.setTopControlsHeight(TOOLBAR_HEIGHT, 10);
        mBrowserControlsManager.setBottomControlsHeight(BOTTOM_CHIN_HEIGHT, BOTTOM_CHIN_HEIGHT);

        // E.g. a tab switch restores the offsets recorded before the min heights were set. The
        // min height parts of the controls never scroll off, so they are still fully shown.
        recordOffsetsWithoutMinHeightsForTab();
        mBrowserControlsManager.restoreControlsPositions();

        assertEquals(10, mBrowserControlsManager.getTopControlsMinHeightOffset());
        assertEquals(
                BOTTOM_CHIN_HEIGHT, mBrowserControlsManager.getBottomControlsMinHeightOffset());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_minHeightOffsetAnimatesWithHeightChangeAnimation() {
        stubInteractableTab();
        when(mTab.getWebContents()).thenReturn(mWebContents);
        mBrowserControlsManager.setBottomControlsHeight(50, 0);

        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);
        mBrowserControlsManager.setBottomControlsHeight(
                50 + BOTTOM_CHIN_HEIGHT, BOTTOM_CHIN_HEIGHT);
        ValueAnimator heightAnimator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(heightAnimator);

        // During the animation, the min height offset goes from the old min height to the new one.
        heightAnimator.setCurrentFraction(0.f);
        assertEquals(0, mBrowserControlsManager.getBottomControlsMinHeightOffset());
        heightAnimator.end();
        assertEquals(
                BOTTOM_CHIN_HEIGHT, mBrowserControlsManager.getBottomControlsMinHeightOffset());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_recordsBrowserOffsetsForTab() {
        stubInteractableTab();
        // Heights that allow distinct values for all the offsets.
        mBrowserControlsManager.setTopControlsHeight(
                TOOLBAR_HEIGHT + EXTRA_TOP_CONTROL_HEIGHT, EXTRA_TOP_CONTROL_HEIGHT);
        mBrowserControlsManager.setBottomControlsHeight(50, 10);

        mBrowserControlsManager.setPositionsForTab(
                /* topControlsOffset= */ -30,
                /* bottomControlsOffset= */ 25,
                /* topContentOffset= */ 46,
                /* topControlsMinHeightOffset= */ 15,
                /* bottomControlsMinHeightOffset= */ 5);

        // Outside of height animations, the min height parts of the controls are fully shown.
        verify(mTabBrowserControlsOffsetHelper)
                .setOffsets(
                        /* topControlsOffset= */ -30,
                        /* contentOffset= */ 46,
                        /* topControlsMinHeightOffset= */ EXTRA_TOP_CONTROL_HEIGHT,
                        /* bottomControlsOffset= */ 25,
                        /* bottomControlsMinHeightOffset= */ 10);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_recordsOffsetsForTabWhenWindowOffsetsUnchanged() {
        stubTabWithUserData();
        when(mTab.isInitialized()).thenReturn(true);
        // The controls are already shown for the window, e.g. for a new tab or after returning
        // from the tab switcher, but the tab's offsets still need to be recorded.
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsStateUpdated(
                        mTab,
                        BrowserControlsState.SHOWN,
                        BrowserControlsState.BOTH,
                        /* animate= */ false);

        verify(mTabBrowserControlsOffsetHelper)
                .setOffsets(
                        /* topControlsOffset= */ 0,
                        /* contentOffset= */ TOOLBAR_HEIGHT,
                        /* topControlsMinHeightOffset= */ 0,
                        /* bottomControlsOffset= */ 0,
                        /* bottomControlsMinHeightOffset= */ 0);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_recordsOffsetsForTabOnControlsPositionChange() {
        stubInteractableTab();
        mBrowserControlsManager.setControlsPosition(
                ControlsPosition.BOTTOM, 0, 0, 0, TOOLBAR_HEIGHT, 0, 0);

        verify(mTabBrowserControlsOffsetHelper)
                .setOffsets(
                        /* topControlsOffset= */ 0,
                        /* contentOffset= */ 0,
                        /* topControlsMinHeightOffset= */ 0,
                        /* bottomControlsOffset= */ 0,
                        /* bottomControlsMinHeightOffset= */ 0);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_positionChangeWithoutAnimationSnapsControlsAndRenderer() {
        stubInteractableTab();
        when(mTab.getWebContents()).thenReturn(mWebContents);

        // Moving the toolbar to the bottom without an animation puts the controls in place right
        // away, and the renderer with them.
        mBrowserControlsManager.setControlsPosition(
                ControlsPosition.BOTTOM, 0, 0, 0, TOOLBAR_HEIGHT, 0, 0);

        assertNull(mBrowserControlsManager.getControlsAnimatorForTesting());
        assertEquals(0, mBrowserControlsManager.getBottomControlOffset());
        verify(mConstraintsHelperJni)
                .startBrowserControlsAnimation(
                        eq(mWebContents),
                        eq(/* targetTopControlsVisibleHeight= */ 0.f),
                        eq((float) TOOLBAR_HEIGHT),
                        eq(/* durationMs= */ 0L),
                        eq(/* curveX1= */ 0.f),
                        eq(/* curveY1= */ 0.f),
                        eq(/* curveX2= */ 1.f),
                        eq(/* curveY2= */ 1.f));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_positionChangeToBottomWithChinAnimatesForFullDuration() {
        stubInteractableTab();
        when(mTab.getWebContents()).thenReturn(mWebContents);
        mBrowserControlsManager.setTopControlsHeight(TOOLBAR_HEIGHT, 0);
        mBrowserControlsManager.setBottomControlsHeight(BOTTOM_CHIN_HEIGHT, 0);
        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);
        clearInvocations(mConstraintsHelperJni);

        // The bottom controls start at the height of the chin that stays at the bottom, so only
        // part of them is hidden. The animation still takes the full duration.
        mBrowserControlsManager.setControlsPosition(
                ControlsPosition.BOTTOM, 0, 0, 0, BOTTOM_CHIN_HEIGHT + TOOLBAR_HEIGHT, 0, 0);

        ValueAnimator animator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(animator);
        assertEquals(TOOLBAR_HEIGHT, mBrowserControlsManager.getBottomControlOffset());
        assertTrue(mBrowserControlsManager.getBottomControlHiddenRatio() < 1.f);
        long durationMs = mBrowserControlsManager.getControlsAnimationDurationMsForTesting();
        assertEquals(durationMs, animator.getDuration());
        verify(mConstraintsHelperJni)
                .startBrowserControlsAnimation(
                        eq(mWebContents),
                        eq(/* targetTopControlsVisibleHeight= */ 0.f),
                        eq((float) (BOTTOM_CHIN_HEIGHT + TOOLBAR_HEIGHT)),
                        eq(durationMs),
                        eq(/* curveX1= */ 0.f),
                        eq(/* curveY1= */ 0.f),
                        eq(/* curveX2= */ 1.f),
                        eq(/* curveY2= */ 1.f));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_positionChangeToTopWithChinAnimatesForFullDuration() {
        stubInteractableTab();
        when(mTab.getWebContents()).thenReturn(mWebContents);
        mBrowserControlsManager.setControlsPosition(
                ControlsPosition.BOTTOM, 0, 0, 0, BOTTOM_CHIN_HEIGHT + TOOLBAR_HEIGHT, 0, 0);
        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);
        clearInvocations(mConstraintsHelperJni);

        // The bottom controls start at their old visible height, which is more than the height of
        // the chin that stays at the bottom, so they are hidden by more than their height. The
        // animation still takes the full duration.
        mBrowserControlsManager.setControlsPosition(
                ControlsPosition.TOP, TOOLBAR_HEIGHT, 0, 0, BOTTOM_CHIN_HEIGHT, 0, 0);

        ValueAnimator animator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(animator);
        assertEquals(-TOOLBAR_HEIGHT, mBrowserControlsManager.getBottomControlOffset());
        assertTrue(mBrowserControlsManager.getBottomControlHiddenRatio() > 1.f);
        long durationMs = mBrowserControlsManager.getControlsAnimationDurationMsForTesting();
        assertEquals(durationMs, animator.getDuration());
        verify(mConstraintsHelperJni)
                .startBrowserControlsAnimation(
                        eq(mWebContents),
                        eq((float) TOOLBAR_HEIGHT),
                        eq((float) BOTTOM_CHIN_HEIGHT),
                        eq(durationMs),
                        eq(/* curveX1= */ 0.f),
                        eq(/* curveY1= */ 0.f),
                        eq(/* curveX2= */ 1.f),
                        eq(/* curveY2= */ 1.f));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_animatedPositionChangeAnimatesControlsAndRenderer() {
        stubInteractableTab();
        when(mTab.getWebContents()).thenReturn(mWebContents);
        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);

        // The bottom controls start at their old visible height, none, and animate into place
        // with the renderer.
        mBrowserControlsManager.setControlsPosition(
                ControlsPosition.BOTTOM, 0, 0, 0, TOOLBAR_HEIGHT, 0, 0);

        ValueAnimator animator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(animator);
        assertEquals(TOOLBAR_HEIGHT, mBrowserControlsManager.getBottomControlOffset());
        verify(mConstraintsHelperJni)
                .startBrowserControlsAnimation(
                        eq(mWebContents),
                        eq(/* targetTopControlsVisibleHeight= */ 0.f),
                        eq((float) TOOLBAR_HEIGHT),
                        eq(animator.getDuration()),
                        eq(/* curveX1= */ 0.f),
                        eq(/* curveY1= */ 0.f),
                        eq(/* curveX2= */ 1.f),
                        eq(/* curveY2= */ 1.f));

        animator.end();
        assertEquals(0, mBrowserControlsManager.getBottomControlOffset());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_animatedPositionChangeEndsHeightAnimationsWhenItEnds() {
        stubInteractableTab();
        when(mTab.getWebContents()).thenReturn(mWebContents);
        mBrowserControlsManager.setTopControlsHeight(TOOLBAR_HEIGHT, 0);
        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);

        // Moving the fully shown toolbar to the bottom starts the top controls at their initial
        // offset, which mustn't be taken for the last frame of the height change animations.
        mBrowserControlsManager.setControlsPosition(
                ControlsPosition.BOTTOM, 0, 0, 0, TOOLBAR_HEIGHT, 0, 0);

        ValueAnimator animator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(animator);
        assertTrue(mBrowserControlsManager.hasTopControlsHeightAnimationForTesting());
        assertTrue(mBrowserControlsManager.hasBottomControlsHeightAnimation());
        verify(mBrowserControlsStateProviderObserver, never())
                .onBottomControlsHeightAnimationEnded();

        // The height change animations end with the animation that moves the controls into place.
        animator.end();
        assertFalse(mBrowserControlsManager.hasTopControlsHeightAnimationForTesting());
        assertFalse(mBrowserControlsManager.hasBottomControlsHeightAnimation());
        verify(mBrowserControlsStateProviderObserver).onBottomControlsHeightAnimationEnded();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_cancelledPositionChangeEndsHeightAnimations() {
        stubInteractableTab();
        when(mTab.getWebContents()).thenReturn(mWebContents);
        mBrowserControlsManager.setTopControlsHeight(TOOLBAR_HEIGHT, 0);
        mBrowserControlsManager.setAnimateBrowserControlsHeightChanges(true);
        mBrowserControlsManager.setControlsPosition(
                ControlsPosition.BOTTOM, 0, 0, 0, TOOLBAR_HEIGHT, 0, 0);
        ValueAnimator firstAnimator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(firstAnimator);

        // Moving the toolbar back cancels the first animation, which ends its height change
        // animations, before starting new ones. The top controls start hidden.
        mBrowserControlsManager.setControlsPosition(
                ControlsPosition.TOP, TOOLBAR_HEIGHT, 0, -TOOLBAR_HEIGHT, 0, 0, 0);
        verify(mBrowserControlsStateProviderObserver).onBottomControlsHeightAnimationEnded();
        assertTrue(mBrowserControlsManager.hasTopControlsHeightAnimationForTesting());
        assertTrue(mBrowserControlsManager.hasBottomControlsHeightAnimation());

        ValueAnimator secondAnimator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(secondAnimator);
        assertNotEquals(firstAnimator, secondAnimator);
        secondAnimator.end();
        assertFalse(mBrowserControlsManager.hasTopControlsHeightAnimationForTesting());
        assertFalse(mBrowserControlsManager.hasBottomControlsHeightAnimation());
        verify(mBrowserControlsStateProviderObserver, times(2))
                .onBottomControlsHeightAnimationEnded();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_doesNotRecordOffsetsForDestroyedTab() {
        when(mBrowserControlsManager.getTab()).thenReturn(mTab);
        // A destroyed tab's UserDataHost is destroyed too, so its offsets can't be recorded.
        when(mTab.isDestroyed()).thenReturn(true);

        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsStateUpdated(
                        mTab,
                        BrowserControlsState.HIDDEN,
                        BrowserControlsState.BOTH,
                        /* animate= */ false);

        assertEquals(-TOOLBAR_HEIGHT, mBrowserControlsManager.getTopControlOffset());
        verify(mTab, never()).getUserDataHost();
        verify(mTabBrowserControlsOffsetHelper, never())
                .setOffsets(anyInt(), anyInt(), anyInt(), anyInt(), anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_tabOffsetsDoNotCancelAnimation() {
        stubTabWithUserData();
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsStateUpdated(
                        mTab,
                        BrowserControlsState.HIDDEN,
                        BrowserControlsState.BOTH,
                        /* animate= */ true);
        ValueAnimator animator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(animator);

        // The tab's offsets are recorded by BrowserControlsManager itself, so a notification about
        // them must not cancel the animation.
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsOffsetChanged(
                        mTab,
                        /* topControlsOffsetY= */ 0,
                        /* bottomControlsOffsetY= */ 0,
                        /* contentOffsetY= */ TOOLBAR_HEIGHT,
                        /* topControlsMinHeightOffsetY= */ 0,
                        /* bottomControlsMinHeightOffsetY= */ 0);
        assertSame(animator, mBrowserControlsManager.getControlsAnimatorForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testControlsInBrowser_stateUpdateResendsRunningAnimationToRenderer() {
        stubTabWithUserData();
        when(mTab.getWebContents()).thenReturn(mWebContents);

        // Hide the controls, then start showing them, e.g. when a navigation starts.
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsStateUpdated(
                        mTab,
                        BrowserControlsState.HIDDEN,
                        BrowserControlsState.BOTH,
                        /* animate= */ false);
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsStateUpdated(
                        mTab,
                        BrowserControlsState.SHOWN,
                        BrowserControlsState.BOTH,
                        /* animate= */ true);
        ValueAnimator animator = mBrowserControlsManager.getControlsAnimatorForTesting();
        assertNotNull(animator);
        long durationMs = animator.getDuration();
        verify(mConstraintsHelperJni)
                .startBrowserControlsAnimation(
                        eq(mWebContents),
                        eq((float) TOOLBAR_HEIGHT),
                        eq(/* targetBottomControlsVisibleHeight= */ 0.f),
                        eq(durationMs),
                        eq(/* curveX1= */ 0.f),
                        eq(/* curveY1= */ 0.f),
                        eq(/* curveX2= */ 1.f),
                        eq(/* curveY2= */ 1.f));

        // Another update while the animation runs, e.g. when the navigation commits in a new
        // renderer, sends the same animation to the renderer for the time left, and does not
        // touch the Android animation.
        animator.setCurrentPlayTime(50);
        mBrowserControlsManager
                .getTabControlsObserverForTesting()
                .onBrowserControlsStateUpdated(
                        mTab,
                        BrowserControlsState.SHOWN,
                        BrowserControlsState.BOTH,
                        /* animate= */ true);
        assertSame(animator, mBrowserControlsManager.getControlsAnimatorForTesting());
        verify(mConstraintsHelperJni)
                .startBrowserControlsAnimation(
                        eq(mWebContents),
                        eq((float) TOOLBAR_HEIGHT),
                        eq(/* targetBottomControlsVisibleHeight= */ 0.f),
                        eq(durationMs - 50),
                        eq(/* curveX1= */ 0.f),
                        eq(/* curveY1= */ 0.f),
                        eq(/* curveX2= */ 1.f),
                        eq(/* curveY2= */ 1.f));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testRestoreControlsPositions_withoutRecordedOffsetsShowsControls() {
        stubTabWithUserData();
        // The controls are hidden on the current tab.
        mBrowserControlsManager.setPositionsForTab(-TOOLBAR_HEIGHT, 0, 0, 0, 0);
        assertEquals(-TOOLBAR_HEIGHT, mBrowserControlsManager.getTopControlOffset());

        // A tab whose controls the browser hasn't positioned yet, e.g. a newly opened one, has no
        // recorded offsets, so its controls are shown.
        TabBrowserControlsOffsetHelper newTabOffsetHelper =
                mock(TabBrowserControlsOffsetHelper.class);
        UserDataHost newTabUserDataHost = new UserDataHost();
        newTabUserDataHost.setUserData(
                TabBrowserControlsOffsetHelper.USER_DATA_KEY, newTabOffsetHelper);
        Tab newTab = mock(Tab.class);
        when(newTab.getUserDataHost()).thenReturn(newTabUserDataHost);
        when(mBrowserControlsManager.getTab()).thenReturn(newTab);

        mBrowserControlsManager.restoreControlsPositions();

        assertEquals(0, mBrowserControlsManager.getTopControlOffset());
        assertEquals(TOOLBAR_HEIGHT, mBrowserControlsManager.getContentOffset());
    }
}
