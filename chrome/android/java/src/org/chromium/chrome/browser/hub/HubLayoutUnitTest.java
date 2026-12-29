// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.hub;

import static com.google.common.truth.Truth.assertThat;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNotNull;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.ui.test.util.MockitoHelper.doCallback;

import android.animation.AnimatorSet;
import android.app.Activity;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.Rect;
import android.graphics.RectF;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.FrameLayout.LayoutParams;

import org.jni_zero.JniRawPtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.ParameterizedRobolectricTestRunner;
import org.robolectric.ParameterizedRobolectricTestRunner.Parameter;
import org.robolectric.ParameterizedRobolectricTestRunner.Parameters;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;

import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.base.supplier.LazyOneshotSupplier;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.supplier.SyncOneshotSupplierImpl;
import org.chromium.base.test.BaseRobolectricTestRule;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.compositor.layouts.Layout.ViewportMode;
import org.chromium.chrome.browser.compositor.layouts.LayoutRenderHost;
import org.chromium.chrome.browser.compositor.layouts.LayoutUpdateHost;
import org.chromium.chrome.browser.compositor.layouts.components.LayoutTab;
import org.chromium.chrome.browser.compositor.scene_layer.SolidColorSceneLayer;
import org.chromium.chrome.browser.compositor.scene_layer.SolidColorSceneLayerJni;
import org.chromium.chrome.browser.compositor.scene_layer.StaticTabSceneLayer;
import org.chromium.chrome.browser.compositor.scene_layer.StaticTabSceneLayerJni;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.hub.HubColorMixer.OverviewModeAlphaObserver;
import org.chromium.chrome.browser.hub.HubLayout.HubLayoutAnimationListenerImpl;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.layouts.scene_layer.SceneLayer;
import org.chromium.chrome.browser.layouts.scene_layer.SceneLayerJni;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabHidingType;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.resources.ResourceManager;

import java.util.Arrays;
import java.util.Collection;
import java.util.Collections;
import java.util.List;
import java.util.function.Supplier;

/**
 * Unit tests for {@link HubLayout}.
 *
 * <p>TODO(crbug.com/40283200): Once integrated with LayoutManager we should also add integration
 * tests.
 */
@RunWith(ParameterizedRobolectricTestRunner.class)
public class HubLayoutUnitTest {
    // All the tests in this file will run twice, once for isXrDevice=true and once for
    // isXrDevice=false. Expect all the tests with the same results on XR devices too.
    // The setup ensures the correct environment is configured for each run.
    @Parameters
    public static Collection<Object[]> data() {
        return Arrays.asList(new Object[][] {{true}, {false}});
    }

    @Parameter public boolean mIsXrDevice;

    private static final int DEFAULT_COLOR = 0xFFABCDEF;
    private static final int INCOGNITO_COLOR = 0xFF001122;
    private static final long FAKE_NATIVE_ADDRESS_1 = 498723734L;
    private static final long FAKE_NATIVE_ADDRESS_2 = 123210L;
    private static final float FLOAT_ERROR = 0.001f;
    private static final @TabId int TAB_ID = 5;
    private static final @TabId int NEW_TAB_ID = 6;
    private static final int NEW_TAB_INDEX = 0;
    // This animation doesn't depend on time from the LayoutManager.
    private static final long FAKE_TIME = 0L;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule public BaseRobolectricTestRule mBaseRule = new BaseRobolectricTestRule();

    @Mock private LayoutUpdateHost mUpdateHost;
    @Mock private LayoutRenderHost mRenderHost;
    @Mock private LayoutStateProvider mLayoutStateProvider;
    @Mock private BrowserControlsStateProvider mBrowserControlsStateProvider;
    @Mock private ResourceManager mResourceManager;
    @Mock private SceneLayer.Natives mSceneLayerJni;
    @Mock private StaticTabSceneLayer.Natives mStaticTabSceneLayerJni;
    @Mock private SolidColorSceneLayer.Natives mSolidColorSceneLayerJni;
    @Mock private HubManager mHubManager;
    @Mock private HubColorMixer mHubColorMixer;
    @Mock private HubController mHubController;
    @Mock private PaneManager mPaneManager;
    @Mock private HubLayoutScrimController mScrimController;
    @Mock private Pane mTabSwitcherPane;
    @Mock private Pane mIncognitoTabSwitcherPane;
    @Mock private Pane mTabGroupPane;
    @Mock private HubLayoutAnimator mHubLayoutAnimatorMock;
    @Mock private HubLayoutAnimatorProvider mHubLayoutAnimatorProviderMock;
    @Mock private Bitmap mBitmap;
    @Mock private Callback<Bitmap> mThumbnailCallback;
    @Mock private TabContentManager mTabContentManager;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private Tab mTab;
    @Mock private OverviewModeAlphaObserver mOnAlphaChange;
    @Mock private DesktopWindowStateManager mDesktopWindowStateManager;
    @Mock private HubLayoutAnimationRunner mCurrentAnimationRunner;
    @Captor private ArgumentCaptor<HubLayoutAnimationListener> mAnimationListenerCaptor;
    private SceneLayer mStaticSceneLayer;
    private SceneLayer mColorSceneLayer;
    private JniRawPtr<SolidColorSceneLayer.NativeSolidColorSceneLayer> mColorSceneLayerPtr;

    private UserActionTester mActionTester;

    private ActivityController<TestActivity> mActivityController;
    private Activity mActivity;
    private FrameLayout mFrameLayout;

    private HubLayout mHubLayout;
    private HubContainerView mHubContainerView;
    private HubContainerView mFinalRectContainerView;

    private SyncOneshotSupplierImpl<HubLayoutAnimator> mHubLayoutAnimatorSupplier;
    private Supplier<TabModelSelector> mTabModelSelectorSupplier;
    private final SettableMonotonicObservableSupplier<Pane> mPaneSupplier =
            ObservableSuppliers.createMonotonic();
    private HubShowPaneHelper mHubShowPaneHelper;

    @Before
    public void setUp() {
        DeviceInfo.setIsXrForTesting(mIsXrDevice);

        SceneLayerJni.setInstanceForTesting(mSceneLayerJni);
        StaticTabSceneLayerJni.setInstanceForTesting(mStaticTabSceneLayerJni);
        SolidColorSceneLayerJni.setInstanceForTesting(mSolidColorSceneLayerJni);

        mActionTester = new UserActionTester();
        RobolectricUtil.runAllBackgroundAndUi();

        when(mTabSwitcherPane.getPaneId()).thenReturn(PaneId.TAB_SWITCHER);
        when(mTabSwitcherPane.getColorScheme()).thenReturn(HubColorScheme.DEFAULT);
        when(mTabSwitcherPane.createShowHubLayoutAnimatorProvider(any()))
                .thenReturn(mHubLayoutAnimatorProviderMock);
        when(mTabSwitcherPane.createHideHubLayoutAnimatorProvider(any()))
                .thenReturn(mHubLayoutAnimatorProviderMock);
        when(mTabGroupPane.getPaneId()).thenReturn(PaneId.TAB_GROUPS);
        when(mTabGroupPane.getColorScheme()).thenReturn(HubColorScheme.DEFAULT);
        when(mTabGroupPane.createShowHubLayoutAnimatorProvider(any()))
                .thenReturn(mHubLayoutAnimatorProviderMock);
        when(mTabSwitcherPane.createHideHubLayoutAnimatorProvider(any()))
                .thenReturn(mHubLayoutAnimatorProviderMock);
        when(mIncognitoTabSwitcherPane.getPaneId()).thenReturn(PaneId.INCOGNITO_TAB_SWITCHER);
        when(mIncognitoTabSwitcherPane.getColorScheme()).thenReturn(HubColorScheme.INCOGNITO);
        when(mIncognitoTabSwitcherPane.createShowHubLayoutAnimatorProvider(any()))
                .thenReturn(mHubLayoutAnimatorProviderMock);
        when(mIncognitoTabSwitcherPane.createHideHubLayoutAnimatorProvider(any()))
                .thenReturn(mHubLayoutAnimatorProviderMock);

        // Ensure each SceneLayer has a native ptr.
        doAnswer(
                        invocation -> {
                            mStaticSceneLayer = (SceneLayer) invocation.getArguments()[0];
                            mStaticSceneLayer.setNativePtr(FAKE_NATIVE_ADDRESS_1);
                            return JniRawPtr.createForTesting(FAKE_NATIVE_ADDRESS_1);
                        })
                .when(mStaticTabSceneLayerJni)
                .init(any(), eq(true));
        doAnswer(
                        invocation -> {
                            mColorSceneLayer = (SceneLayer) invocation.getArguments()[0];
                            mColorSceneLayer.setNativePtr(FAKE_NATIVE_ADDRESS_2);
                            mColorSceneLayerPtr = JniRawPtr.createForTesting(FAKE_NATIVE_ADDRESS_2);
                            return mColorSceneLayerPtr;
                        })
                .when(mSolidColorSceneLayerJni)
                .init(any());
        // Fake proper cleanup of the native ptr.
        doCallback(
                        /* index= */ 0,
                        (Long nativePtr) -> {
                            if (nativePtr == FAKE_NATIVE_ADDRESS_1) {
                                mStaticSceneLayer.setNativePtr(0L);
                            } else if (nativePtr == FAKE_NATIVE_ADDRESS_2) {
                                mColorSceneLayer.setNativePtr(0L);
                            }
                        })
                .when(mSceneLayerJni)
                .destroy(anyLong());

        when(mPaneManager.getFocusedPaneSupplier()).thenReturn(mPaneSupplier);
        doAnswer(
                        invocation -> {
                            int paneId = (Integer) invocation.getArguments()[0];
                            switch (paneId) {
                                case PaneId.TAB_SWITCHER:
                                    mPaneSupplier.set(mTabSwitcherPane);
                                    break;
                                case PaneId.INCOGNITO_TAB_SWITCHER:
                                    mPaneSupplier.set(mIncognitoTabSwitcherPane);
                                    break;
                                case PaneId.TAB_GROUPS:
                                    mPaneSupplier.set(mTabGroupPane);
                                    break;
                                default:
                                    fail("Invalid pane id" + paneId);
                            }
                            return true;
                        })
                .when(mPaneManager)
                .focusPane(anyInt());
        when(mHubController.getHubColorMixer()).thenReturn(mHubColorMixer);
        when(mHubManager.getPaneManager()).thenReturn(mPaneManager);
        when(mHubManager.getHubController()).thenReturn(mHubController);
        mHubShowPaneHelper = new HubShowPaneHelper(/* defaultPaneId= */ PaneId.TAB_SWITCHER);
        when(mHubManager.getHubShowPaneHelper()).thenReturn(mHubShowPaneHelper);
        doAnswer(
                        invocation -> {
                            Pane pane = (Pane) invocation.getArguments()[0];
                            if (pane == null) return DEFAULT_COLOR;

                            switch (pane.getColorScheme()) {
                                case HubColorScheme.DEFAULT:
                                    return DEFAULT_COLOR;
                                case HubColorScheme.INCOGNITO:
                                    return INCOGNITO_COLOR;
                                default:
                                    fail("Unexpected colorscheme " + pane.getColorScheme());
                                    return Color.TRANSPARENT;
                            }
                        })
                .when(mHubController)
                .getBackgroundColor(any());

        mActivityController = Robolectric.buildActivity(TestActivity.class).setup();
        onActivityCreated(mActivityController.get());

        doAnswer(
                        invocation -> {
                            var args = invocation.getArguments();
                            return new LayoutTab((Integer) args[0], -1, -1);
                        })
                .when(mUpdateHost)
                .createLayoutTab(anyInt());
        when(mTab.getId()).thenReturn(TAB_ID);
        when(mTab.isNativePage()).thenReturn(false);
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);
        when(mTabModelSelector.getForegroundTabsSupplier())
                .thenReturn(ObservableSuppliers.createNonNull(List.of(mTab)));

        mHubLayoutAnimatorSupplier = new SyncOneshotSupplierImpl<>();
        when(mHubLayoutAnimatorProviderMock.getAnimatorSupplier())
                .thenReturn(mHubLayoutAnimatorSupplier);
    }

    private void onActivityCreated(Activity activity) {
        mActivity = activity;
        mFrameLayout = new FrameLayout(mActivity);
        mHubContainerView = new HubContainerView(mActivity);
        int layoutId = mIsXrDevice ? R.layout.hub_xr_layout : R.layout.hub_layout;
        View hubLayout = LayoutInflater.from(activity).inflate(layoutId, null);

        mHubContainerView.setLayoutParams(
                new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT));
        mHubContainerView.addView(hubLayout);
        mActivity.setContentView(mFrameLayout);

        View paneHostView = hubLayout.findViewById(R.id.hub_pane_host);
        when(mHubController.getContainerView()).thenReturn(mHubContainerView);
        when(mHubController.getContainerViewUnchecked()).thenReturn(mHubContainerView);
        when(mHubController.getPaneHostView()).thenReturn(paneHostView);

        LazyOneshotSupplier<HubManager> hubManagerSupplier =
                LazyOneshotSupplier.fromValue(mHubManager);
        LazyOneshotSupplier<ViewGroup> rootViewSupplier =
                LazyOneshotSupplier.fromValue(mFrameLayout);
        HubLayoutDependencyHolder dependencyHolder =
                new HubLayoutDependencyHolder(
                        hubManagerSupplier,
                        rootViewSupplier,
                        mScrimController,
                        mOnAlphaChange,
                        /* xrFullSpaceModeSupplier= */ ObservableSuppliers.alwaysFalse());

        mTabModelSelectorSupplier = () -> mTabModelSelector;
        mHubLayout =
                spy(
                        new HubLayout(
                                mActivity,
                                mUpdateHost,
                                mRenderHost,
                                mLayoutStateProvider,
                                dependencyHolder,
                                mTabModelSelectorSupplier,
                                mDesktopWindowStateManager));
        mHubLayout.setTabModelSelector(mTabModelSelector);
        mHubLayout.setTabContentManager(mTabContentManager);
        mHubLayout.onFinishNativeInitialization();
    }

    @After
    public void tearDown() {
        mHubLayout.destroy();
        mActionTester.tearDown();
        mActivityController.close();
    }

    @Test
    public void testFixedReturnValues() {
        // These are not expected to change. This is here to get unit test coverage.
        assertEquals(ViewportMode.ALWAYS_FULLSCREEN, mHubLayout.getViewportMode());
        assertTrue(mHubLayout.handlesTabCreating());
        assertNull(mHubLayout.getEventFilter());
        assertEquals(LayoutType.HUB, mHubLayout.getLayoutType());

        // TODO(crbug.com/40283200): These may be dynamic after further development.
        assertFalse(mHubLayout.onBackPressed());
        assertTrue(mHubLayout.canHostBeFocusable());
    }

    @Test
    @Config(qualifiers = "xhdpi")
    public void testUpdateSceneLayerAndLayoutTabsDuringShow() {
        setupHubLayoutAnimatorAndProvider(HubLayoutAnimationType.FADE_IN);
        animateCheckingSceneLayerAndLayoutTabs(
                () -> startShowing(LayoutType.BROWSING, true), TAB_ID);
        verify(mTabContentManager)
                .updateVisibleIds(eq(Collections.emptyList()), eq(Tab.INVALID_TAB_ID));
    }

    @Test
    @Config(qualifiers = "xhdpi")
    public void testUpdateSceneLayerAndLayoutTabsDuringHide() {
        setupHubLayoutAnimatorAndProvider(HubLayoutAnimationType.FADE_OUT);
        animateCheckingSceneLayerAndLayoutTabs(
                () -> startHiding(LayoutType.BROWSING, NEW_TAB_ID), NEW_TAB_ID);
        verify(mTabContentManager, never())
                .updateVisibleIds(eq(Collections.emptyList()), eq(Tab.INVALID_TAB_ID));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testShowTablet() {
        show(LayoutType.BROWSING, true, HubLayoutAnimationType.TRANSLATE_UP);
        verify(mTabContentManager).cacheTabThumbnailWithCallback(any(), anyBoolean(), any());
    }

    @Test
    public void testShowWithNoSelectedPane() {
        setupHubLayoutAnimatorAndProvider(HubLayoutAnimationType.SHRINK_TAB);
        when(mTabModelSelector.isIncognitoSelected()).thenReturn(false);
        show(LayoutType.BROWSING, true, HubLayoutAnimationType.SHRINK_TAB);
        verify(mTabContentManager).cacheTabThumbnailWithCallback(any(), anyBoolean(), any());
        verify(mPaneManager).focusPane(PaneId.TAB_SWITCHER);

        verify(mSolidColorSceneLayerJni).setBackgroundColor(mColorSceneLayerPtr, DEFAULT_COLOR);
    }

    @Test
    public void testShowWithSelectedPane() {
        setupHubLayoutAnimatorAndProvider(HubLayoutAnimationType.SHRINK_TAB);

        when(mTabModelSelector.isIncognitoSelected()).thenReturn(false);
        mHubShowPaneHelper.setPaneToShow(PaneId.TAB_GROUPS);
        show(LayoutType.BROWSING, true, HubLayoutAnimationType.SHRINK_TAB);
        verify(mTabContentManager).cacheTabThumbnailWithCallback(any(), anyBoolean(), any());
        verify(mPaneManager).focusPane(PaneId.TAB_GROUPS);

        verify(mSolidColorSceneLayerJni).setBackgroundColor(mColorSceneLayerPtr, DEFAULT_COLOR);
    }

    @Test
    public void testShowWithIncognitoPane() {
        setupHubLayoutAnimatorAndProvider(HubLayoutAnimationType.SHRINK_TAB);
        when(mTabModelSelector.isIncognitoSelected()).thenReturn(true);
        show(LayoutType.BROWSING, true, HubLayoutAnimationType.SHRINK_TAB);
        verify(mTabContentManager).cacheTabThumbnailWithCallback(any(), anyBoolean(), any());
        verify(mPaneManager).focusPane(PaneId.INCOGNITO_TAB_SWITCHER);

        verify(mSolidColorSceneLayerJni).setBackgroundColor(mColorSceneLayerPtr, INCOGNITO_COLOR);
    }

    @Test
    public void testShowFromBrowsingWithThumbnailCallback() {
        setupHubLayoutAnimatorAndProvider(HubLayoutAnimationType.SHRINK_TAB);
        when(mHubLayoutAnimatorProviderMock.getThumbnailCallback()).thenReturn(mThumbnailCallback);

        // Successfully capture a bitmap.
        doCallback(
                        /* index= */ 2,
                        (Callback<Bitmap> bitmapCallback) -> bitmapCallback.onResult(mBitmap))
                .when(mTabContentManager)
                .cacheTabThumbnailWithCallback(any(), eq(true), any());

        show(LayoutType.BROWSING, true, HubLayoutAnimationType.SHRINK_TAB);

        InOrder inOrder = inOrder(mTabContentManager, mHubController);
        inOrder.verify(mTabContentManager).cacheTabThumbnailWithCallback(any(), eq(true), any());
        inOrder.verify(mHubController).onHubLayoutShow();

        verify(mThumbnailCallback).bind(isNotNull());
    }

    @Test
    public void testShowFromBrowsingWithFallbackNativePageThumbnailCallback() {
        setupHubLayoutAnimatorAndProvider(HubLayoutAnimationType.SHRINK_TAB);
        when(mHubLayoutAnimatorProviderMock.getThumbnailCallback()).thenReturn(mThumbnailCallback);
        when(mTab.isNativePage()).thenReturn(true);

        // Fail to capture a bitmap.
        doCallback(
                        /* index= */ 2,
                        (Callback<Bitmap> bitmapCallback) -> bitmapCallback.onResult(null))
                .when(mTabContentManager)
                .cacheTabThumbnailWithCallback(any(), eq(true), any());

        // Succeed on the NativePage fallback thumbnail attempt.
        doCallback(
                        /* index= */ 1,
                        (Callback<Bitmap> bitmapCallback) -> bitmapCallback.onResult(mBitmap))
                .when(mTabContentManager)
                .getEtc1TabThumbnailWithCallback(eq(TAB_ID), any());

        show(LayoutType.BROWSING, true, HubLayoutAnimationType.SHRINK_TAB);

        InOrder inOrder = inOrder(mTabContentManager, mHubController);
        inOrder.verify(mTabContentManager).cacheTabThumbnailWithCallback(any(), eq(true), any());
        inOrder.verify(mHubController).onHubLayoutShow();

        verify(mThumbnailCallback).bind(isNotNull());
    }

    @Test
    public void testShowFromBrowsingWithoutFallbackThumbnailCallback() {
        setupHubLayoutAnimatorAndProvider(HubLayoutAnimationType.SHRINK_TAB);
        when(mHubLayoutAnimatorProviderMock.getThumbnailCallback()).thenReturn(mThumbnailCallback);

        // Fail to capture the bitmap and since this is not a native page there is no fallback.
        doCallback(
                        /* index= */ 2,
                        (Callback<Bitmap> bitmapCallback) -> bitmapCallback.onResult(null))
                .when(mTabContentManager)
                .cacheTabThumbnailWithCallback(any(), eq(true), any());

        show(LayoutType.BROWSING, true, HubLayoutAnimationType.SHRINK_TAB);

        InOrder inOrder = inOrder(mTabContentManager, mHubController);
        inOrder.verify(mTabContentManager).cacheTabThumbnailWithCallback(any(), eq(true), any());
        inOrder.verify(mHubController).onHubLayoutShow();

        verify(mThumbnailCallback).bind(isNull());
        verify(mTabContentManager, never()).getEtc1TabThumbnailWithCallback(anyInt(), any());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testHideTablet() {
        hide(
                LayoutType.BROWSING,
                TAB_ID,
                /* skipStartHiding= */ false,
                HubLayoutAnimationType.TRANSLATE_DOWN);
        verify(mTabContentManager, never()).getEtc1TabThumbnailWithCallback(anyInt(), any());
    }

    @Test
    public void testIsHidingSupplier() {
        assertFalse(mHubLayout.getIsHidingSupplier().get());

        setupHubLayoutAnimatorAndProvider(HubLayoutAnimationType.FADE_OUT);
        startHiding(LayoutType.BROWSING, NEW_TAB_ID);
        assertTrue(mHubLayout.getIsHidingSupplier().get());

        mHubLayout.doneHiding();
        assertFalse(mHubLayout.getIsHidingSupplier().get());
    }

    @Test
    public void testHideWithNoPane() {
        hide(
                LayoutType.BROWSING,
                Tab.INVALID_TAB_ID,
                /* skipStartHiding= */ false,
                HubLayoutAnimationType.FADE_OUT);
        verify(mTabContentManager, never()).getEtc1TabThumbnailWithCallback(anyInt(), any());
    }

    @Test
    public void testHideViaNewTab() {
        forceLayout();
        mHubLayout.onTabCreated(FAKE_TIME, NEW_TAB_ID, NEW_TAB_INDEX, TAB_ID, false, false, 0, 0);
        hide(
                LayoutType.BROWSING,
                NEW_TAB_ID,
                /* skipStartHiding= */ true,
                HubLayoutAnimationType.EXPAND_NEW_TAB);
        verify(mTabContentManager, never()).getEtc1TabThumbnailWithCallback(anyInt(), any());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testHideViaNewTabTablet() {
        mHubLayout.onTabCreated(FAKE_TIME, NEW_TAB_ID, NEW_TAB_INDEX, TAB_ID, false, false, 0, 0);
        hide(
                LayoutType.BROWSING,
                NEW_TAB_ID,
                /* skipStartHiding= */ true,
                HubLayoutAnimationType.TRANSLATE_DOWN);
        verify(mTabContentManager, never()).getEtc1TabThumbnailWithCallback(anyInt(), any());
    }

    @Test
    public void testHideToBrowsingThumbnailCallback() {
        setupHubLayoutAnimatorAndProvider(HubLayoutAnimationType.EXPAND_TAB);
        mPaneSupplier.set(mTabSwitcherPane);
        when(mHubLayoutAnimatorProviderMock.getThumbnailCallback()).thenReturn(mThumbnailCallback);
        when(mTab.isNativePage()).thenReturn(true);

        // Succeed on the thumbnail attempt
        doCallback(
                        /* index= */ 1,
                        (Callback<Bitmap> bitmapCallback) -> bitmapCallback.onResult(mBitmap))
                .when(mTabContentManager)
                .getEtc1TabThumbnailWithCallback(eq(TAB_ID), any());

        hide(
                LayoutType.BROWSING,
                TAB_ID,
                /* skipStartHiding= */ false,
                HubLayoutAnimationType.EXPAND_TAB);

        verify(mThumbnailCallback).onResult(isNotNull());
    }

    @Test
    public void testHideToBrowsingThumbnailCallbackNoTabIdInStartHiding() {
        when(mTabModelSelector.getCurrentTabId()).thenReturn(TAB_ID);

        setupHubLayoutAnimatorAndProvider(HubLayoutAnimationType.EXPAND_TAB);
        mPaneSupplier.set(mTabSwitcherPane);
        when(mHubLayoutAnimatorProviderMock.getThumbnailCallback()).thenReturn(mThumbnailCallback);
        when(mHubLayout.createHideAnimatorProvider(any()))
                .thenReturn(mHubLayoutAnimatorProviderMock);
        when(mTab.isNativePage()).thenReturn(true);

        // Succeed on the thumbnail attempt
        doCallback(
                        /* index= */ 1,
                        (Callback<Bitmap> bitmapCallback) -> bitmapCallback.onResult(mBitmap))
                .when(mTabContentManager)
                .getEtc1TabThumbnailWithCallback(eq(TAB_ID), any());

        hide(
                LayoutType.BROWSING,
                Tab.INVALID_TAB_ID,
                /* skipStartHiding= */ false,
                HubLayoutAnimationType.EXPAND_TAB);

        verify(mThumbnailCallback).onResult(isNotNull());
    }

    @Test
    public void testShowInterruptedByHide() {
        mPaneSupplier.set(mTabSwitcherPane);
        assertFalse(mHubLayout.isRunningAnimations());
        assertFalse(mHubLayout.onUpdateAnimation(FAKE_TIME, false));

        setupHubLayoutAnimatorAndProvider(HubLayoutAnimationType.FADE_IN);
        startShowing(LayoutType.BROWSING, true);

        verify(mHubController, times(1)).onHubLayoutShow();
        assertEquals(1, mFrameLayout.getChildCount());

        assertEquals(HubLayoutAnimationType.FADE_IN, mHubLayout.getCurrentAnimationType());
        assertTrue(mHubLayout.isRunningAnimations());
        assertTrue(mHubLayout.onUpdateAnimation(FAKE_TIME, false));

        setupHubLayoutAnimatorAndProvider(HubLayoutAnimationType.FADE_OUT);
        startHiding(LayoutType.BROWSING, NEW_TAB_ID);
        verify(mHubLayout).doneShowing();
        verify(mTab, never()).hide(anyInt());
        verify(mScrimController).forceAnimationToFinish();

        assertEquals(HubLayoutAnimationType.FADE_OUT, mHubLayout.getCurrentAnimationType());
        assertTrue(mHubLayout.isRunningAnimations());
        assertTrue(mHubLayout.onUpdateAnimation(FAKE_TIME, false));

        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(mHubLayout.isRunningAnimations());
        assertFalse(mHubLayout.onUpdateAnimation(FAKE_TIME, false));

        verify(mHubController, times(1)).onHubLayoutDoneHiding();
        assertEquals(0, mFrameLayout.getChildCount());
        verify(mHubLayout).doneHiding();
        verify(mTab, never()).hide(anyInt());
    }

    @Test
    public void testFinalRectWithHubSearch_SwitchingModel() {
        setupFinalRectViews();
        // The rect starts from the top of the container when switching models.
        Rect expectedRect = new Rect(0, 0, 90, 140);
        Rect actualRect = new Rect();

        mHubLayout.getFinalRectForNewTabAnimation(
                mFinalRectContainerView, /* newIsIncognito= */ true, actualRect);
        assertEquals(expectedRect, actualRect);

        when(mTabModelSelector.isIncognitoBrandedModelSelected()).thenReturn(true);
        mHubLayout.getFinalRectForNewTabAnimation(
                mFinalRectContainerView, /* newIsIncognito= */ false, actualRect);
        assertEquals(expectedRect, actualRect);
    }

    @Test
    public void testFinalRectWithHubSearch_SameModel() {
        setupFinalRectViews();
        // The pane host rect is moved up and extended by the search box height (10).
        Rect expectedRect = new Rect(0, 30, 90, 140);
        Rect actualRect = new Rect();

        mHubLayout.getFinalRectForNewTabAnimation(
                mFinalRectContainerView, /* newIsIncognito= */ false, actualRect);
        assertEquals(expectedRect, actualRect);

        when(mTabModelSelector.isIncognitoBrandedModelSelected()).thenReturn(true);
        mHubLayout.getFinalRectForNewTabAnimation(
                mFinalRectContainerView, /* newIsIncognito= */ true, actualRect);
        assertEquals(expectedRect, actualRect);
    }

    @Test
    public void testHubLayoutAnimationListener() {
        SettableNonNullObservableSupplier<Boolean> isAnimatingSupplier =
                ObservableSuppliers.createNonNull(false);
        HubLayoutAnimationListenerImpl listener =
                new HubLayoutAnimationListenerImpl(isAnimatingSupplier);

        listener.onStart();
        assertTrue(isAnimatingSupplier.get());

        listener.onEnd(false);
        assertFalse(isAnimatingSupplier.get());
    }

    @Test
    public void testIsAnimatingSupplier_startShowing() {
        setUpHubLayoutForAnimatingSupplierTests();
        MonotonicObservableSupplier<Boolean> isAnimatingSupplier =
                mHubLayout.getIsAnimatingSupplier();

        startShowing(LayoutType.BROWSING, true);
        verify(mCurrentAnimationRunner).addListener(mAnimationListenerCaptor.capture());
        HubLayoutAnimationListener listener = mAnimationListenerCaptor.getValue();

        listener.onStart();
        assertTrue(isAnimatingSupplier.get());

        listener.onEnd(false);
        assertFalse(isAnimatingSupplier.get());
    }

    @Test
    public void testIsAnimatingSupplier_startHiding() {
        setUpHubLayoutForAnimatingSupplierTests();
        MonotonicObservableSupplier<Boolean> isAnimatingSupplier =
                mHubLayout.getIsAnimatingSupplier();

        startHiding(LayoutType.BROWSING, NEW_TAB_ID);
        verify(mCurrentAnimationRunner).addListener(mAnimationListenerCaptor.capture());
        HubLayoutAnimationListener listener = mAnimationListenerCaptor.getValue();

        listener.onStart();
        assertTrue(isAnimatingSupplier.get());

        listener.onEnd(false);
        assertFalse(isAnimatingSupplier.get());
    }

    @Test
    public void testIsAnimatingSupplier_onTabCreated() {
        setUpHubLayoutForAnimatingSupplierTests();
        MonotonicObservableSupplier<Boolean> isAnimatingSupplier =
                mHubLayout.getIsAnimatingSupplier();

        mHubLayout.onTabCreated(FAKE_TIME, NEW_TAB_ID, NEW_TAB_INDEX, TAB_ID, false, false, 0, 0);
        verify(mCurrentAnimationRunner).addListener(mAnimationListenerCaptor.capture());
        HubLayoutAnimationListener listener = mAnimationListenerCaptor.getValue();

        listener.onStart();
        assertTrue(isAnimatingSupplier.get());

        listener.onEnd(false);
        assertFalse(isAnimatingSupplier.get());
    }

    @Test
    public void testForceHideBrowserControlsAndroidView_OnXr() {
        // Return value should be true when layout is set for XR..
        setUpHubLayoutForXr(true);
        assertTrue(mHubLayout.forceHideBrowserControlsAndroidView());
    }

    @Test
    public void testShow_OnXr() {
        setUpHubLayoutForXr(true);
        mPaneSupplier.set(mTabSwitcherPane);

        AnimatorSet animatorSet =
                setupHubLayoutAnimatorAndProviderWithMockAnimatorSet(
                        HubLayoutAnimationType.FADE_IN);

        startShowing(LayoutType.BROWSING, true);

        // Should use empty scene layer when hub layout is shown in XR.
        assertThat(mHubLayout.getSceneLayer()).isInstanceOf(SolidColorSceneLayer.class);

        // Should delay animation to allow FSM transitions to complete.
        verify(animatorSet).setStartDelay(HubAnimationConstants.HUB_LAYOUT_XR_FADE_IN_DELAY_MS);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.SHOW_TAB_LIST_ANIMATIONS)
    public void testShow_NoAnimationWhenFeatureDisabled_OnXr() {
        setUpHubLayoutForXr(true);
        mPaneSupplier.set(mTabSwitcherPane);
        when(mTabSwitcherPane.createShowHubLayoutAnimatorProvider(any()))
                .thenReturn(mHubLayoutAnimatorProviderMock);
        setupHubLayoutAnimatorAndProvider(HubLayoutAnimationType.FADE_IN);

        doNothing().when(mHubLayout).forceAnimationToFinish();
        mHubLayout.show(FAKE_TIME, /* animate= */ true);
        // Animate will get set to false because the feature flag is disabled, and we are in FSM, so
        // forceShowLayout will be called.
        // This will call forceAnimationToFinish.
        verify(mHubLayout, times(1)).forceAnimationToFinish();
    }

    @Test
    public void testHide_OnXr() {
        setUpHubLayoutForXr(true);
        mPaneSupplier.set(mTabSwitcherPane);

        startHiding(LayoutType.BROWSING, NEW_TAB_ID);

        // Should use empty scene layer similar to show behavior.
        assertThat(mHubLayout.getSceneLayer()).isInstanceOf(SolidColorSceneLayer.class);
        // Should use fade animation instead of pane's animation.
        verify(mTabSwitcherPane, never()).createHideHubLayoutAnimatorProvider(any());
    }

    private void setUpHubLayoutForAnimatingSupplierTests() {
        mHubLayout.destroy();
        LazyOneshotSupplier<HubManager> hubManagerSupplier =
                LazyOneshotSupplier.fromValue(mHubManager);
        LazyOneshotSupplier<ViewGroup> rootViewSupplier =
                LazyOneshotSupplier.fromValue(mFrameLayout);
        HubLayoutDependencyHolder dependencyHolder =
                new HubLayoutDependencyHolder(
                        hubManagerSupplier,
                        rootViewSupplier,
                        mScrimController,
                        mOnAlphaChange,
                        /* xrFullSpaceModeSupplier= */ ObservableSuppliers.alwaysFalse());
        mHubLayout =
                new HubLayout(
                        mActivity,
                        mUpdateHost,
                        mRenderHost,
                        mLayoutStateProvider,
                        dependencyHolder,
                        mTabModelSelectorSupplier,
                        mDesktopWindowStateManager,
                        ignored -> mCurrentAnimationRunner);
        mHubLayout.setTabModelSelector(mTabModelSelector);
        mHubLayout.setTabContentManager(mTabContentManager);
        mHubLayout.onFinishNativeInitialization();

        assertFalse(mHubLayout.isRunningAnimations());
        assertFalse(mHubLayout.onUpdateAnimation(FAKE_TIME, false));
        assertFalse(mHubLayout.forceHideBrowserControlsAndroidView());
    }

    private void show(
            @LayoutType int fromLayout,
            boolean animate,
            @HubLayoutAnimationType int expectedAnimationType) {
        assertFalse(mHubLayout.isRunningAnimations());
        assertFalse(mHubLayout.onUpdateAnimation(FAKE_TIME, false));
        assertFalse(mHubLayout.forceHideBrowserControlsAndroidView());

        startShowing(fromLayout, animate);

        verify(mHubController, times(1)).onHubLayoutShow();
        assertEquals(1, mFrameLayout.getChildCount());

        if (animate) {
            assertEquals(expectedAnimationType, mHubLayout.getCurrentAnimationType());
            assertTrue(mHubLayout.isRunningAnimations());
            assertTrue(mHubLayout.onUpdateAnimation(FAKE_TIME, false));
        } else {
            assertFalse(mHubLayout.isRunningAnimations());
        }

        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(mHubLayout.isRunningAnimations());
        assertFalse(mHubLayout.onUpdateAnimation(FAKE_TIME, false));
        verify(mHubLayout).doneShowing();
        assertTrue(mHubLayout.forceHideBrowserControlsAndroidView());
        assertEquals(1, mActionTester.getActionCount("MobileToolbarShowStackView"));
        verify(mTab).hide(eq(TabHidingType.TAB_SWITCHER_SHOWN));
        verify(mScrimController, never()).forceAnimationToFinish();
    }

    private void hide(
            @LayoutType int nextLayout,
            @TabId int nextTabId,
            boolean skipStartHiding,
            @HubLayoutAnimationType int expectedAnimationType) {
        if (skipStartHiding) {
            assertTrue(mHubLayout.isRunningAnimations());
            assertTrue(mHubLayout.onUpdateAnimation(FAKE_TIME, false));
        } else {
            assertFalse(mHubLayout.isRunningAnimations());
            assertFalse(mHubLayout.onUpdateAnimation(FAKE_TIME, false));
            startHiding(nextLayout, nextTabId);
            assertFalse(mHubLayout.forceHideBrowserControlsAndroidView());
        }

        assertEquals(expectedAnimationType, mHubLayout.getCurrentAnimationType());
        assertTrue(mHubLayout.isRunningAnimations());
        assertTrue(mHubLayout.onUpdateAnimation(FAKE_TIME, false));
        forceLayout();

        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(mHubLayout.isRunningAnimations());
        assertFalse(mHubLayout.onUpdateAnimation(FAKE_TIME, false));

        verify(mHubController, times(1)).onHubLayoutDoneHiding();
        assertEquals(0, mFrameLayout.getChildCount());
        verify(mHubLayout).doneHiding();
        assertFalse(mHubLayout.forceHideBrowserControlsAndroidView());
        assertEquals(1, mActionTester.getActionCount("MobileExitStackView"));

        verify(mScrimController, never()).forceAnimationToFinish();
    }

    private void startShowing(@LayoutType int fromLayout, boolean animate) {
        when(mLayoutStateProvider.getActiveLayoutType()).thenReturn(fromLayout);
        mHubLayout.contextChanged(mActivity);
        assertEquals(fromLayout, mHubLayout.getPreviousLayoutTypeSupplier().get().intValue());

        mHubLayout.show(FAKE_TIME, animate);
    }

    private void startHiding(@LayoutType int nextLayout, @TabId int nextTabId) {
        @LayoutType int layoutType = mHubLayout.getLayoutType();
        when(mLayoutStateProvider.getActiveLayoutType()).thenReturn(layoutType);
        when(mLayoutStateProvider.getNextLayoutType()).thenReturn(nextLayout);

        // This selection happens before anything else in selectTabAndHideHubLayout. Mock it before
        // the call.
        if (nextTabId != Tab.INVALID_TAB_ID) {
            when(mTabModelSelector.getCurrentTabId()).thenReturn(nextTabId);
        }
        mHubLayout.selectTabAndHideHubLayout(nextTabId);
    }

    private void animateCheckingSceneLayerAndLayoutTabs(
            Runnable startAnimationRunnable, @TabId int tabId) {
        // The render position of a LayoutTab is scaled with this density.
        LayoutTab.resetDimensionConstants(mActivity);

        assertThat(mHubLayout.getSceneLayer()).isInstanceOf(SolidColorSceneLayer.class);
        LayoutTab[] layoutTabs = mHubLayout.getLayoutTabsToRender();
        assertNull(layoutTabs);

        mHubLayout.updateLayout(FAKE_TIME, FAKE_TIME);
        verify(mUpdateHost, never()).requestUpdate();

        mHubLayout.setContentOffsetX(50);
        startAnimationRunnable.run();

        assertThat(mHubLayout.getSceneLayer()).isInstanceOf(StaticTabSceneLayer.class);
        verify(mStaticTabSceneLayerJni).init(any(), eq(true));
        layoutTabs = mHubLayout.getLayoutTabsToRender();
        assertEquals(1, layoutTabs.length);
        assertEquals(tabId, layoutTabs[0].getId());
        verify(mTabContentManager)
                .updateVisibleIds(eq(Collections.singletonList(tabId)), eq(Tab.INVALID_TAB_ID));

        // The live texture state and the background color of the layout tab are used for the tab.
        // So is the content offset X that was set before the animation started.
        mHubLayout.updateSceneLayer(
                new RectF(),
                new RectF(),
                mTabContentManager,
                mResourceManager,
                mBrowserControlsStateProvider);
        verify(mStaticTabSceneLayerJni)
                .updateTabLayer(
                        /* self= */ any(),
                        /* id= */ anyInt(),
                        /* canUseLiveLayer= */ eq(true),
                        /* backgroundColor= */ eq(Color.WHITE),
                        /* x= */ eq(50f),
                        /* y= */ eq(0f),
                        /* contentLayerOffsetToken= */ isNull());

        float contentOffset = 100f;
        when(mBrowserControlsStateProvider.getContentOffset())
                .thenReturn(Math.round(contentOffset));
        mHubLayout.setContentOffsetX(80);
        mHubLayout.updateSceneLayer(
                new RectF(),
                new RectF(),
                mTabContentManager,
                mResourceManager,
                mBrowserControlsStateProvider);
        verify(mStaticTabSceneLayerJni)
                .updateTabLayer(
                        /* self= */ any(),
                        /* id= */ anyInt(),
                        /* canUseLiveLayer= */ eq(true),
                        /* backgroundColor= */ eq(Color.WHITE),
                        /* x= */ eq(80f),
                        /* y= */ eq(contentOffset),
                        /* contentLayerOffsetToken= */ isNull());

        // Change the render position. It is added to the offsets of the tab.
        layoutTabs[0].set(LayoutTab.RENDER_X, 5);
        layoutTabs[0].set(LayoutTab.RENDER_Y, 7);
        mHubLayout.updateSceneLayer(
                new RectF(),
                new RectF(),
                mTabContentManager,
                mResourceManager,
                mBrowserControlsStateProvider);
        float dpToPx = mActivity.getResources().getDisplayMetrics().density;
        verify(mStaticTabSceneLayerJni)
                .updateTabLayer(
                        /* self= */ any(),
                        /* id= */ anyInt(),
                        /* canUseLiveLayer= */ eq(true),
                        /* backgroundColor= */ eq(Color.WHITE),
                        /* x= */ eq(80f + 5 * dpToPx),
                        /* y= */ eq(contentOffset + 7 * dpToPx),
                        /* contentLayerOffsetToken= */ isNull());

        // The changed render position also makes updateSnap() return true.
        mHubLayout.updateLayout(FAKE_TIME, FAKE_TIME);
        verify(mUpdateHost).requestUpdate();

        mHubContainerView.runOnNextLayoutRunnables();
        RobolectricUtil.runAllBackgroundAndUi();

        assertThat(mHubLayout.getSceneLayer()).isInstanceOf(SolidColorSceneLayer.class);
        layoutTabs = mHubLayout.getLayoutTabsToRender();
        assertNull(layoutTabs);
    }

    private void setupHubLayoutAnimatorAndProvider(@HubLayoutAnimationType int animationType) {
        AnimatorSet animatorSet = new AnimatorSet();
        when(mHubLayoutAnimatorMock.getAnimationType()).thenReturn(animationType);
        when(mHubLayoutAnimatorMock.getAnimatorSet()).thenReturn(animatorSet);
        when(mHubLayoutAnimatorProviderMock.getPlannedAnimationType()).thenReturn(animationType);
        mHubLayoutAnimatorSupplier = new SyncOneshotSupplierImpl<>();
        mHubLayoutAnimatorSupplier.set(mHubLayoutAnimatorMock);
        when(mHubLayoutAnimatorProviderMock.getAnimatorSupplier())
                .thenReturn(mHubLayoutAnimatorSupplier);
    }

    private void setupFinalRectViews() {
        when(mTabModelSelector.isIncognitoBrandedModelSelected()).thenReturn(false);

        // Global visible rects: container is (10, 10, 100, 160), pane host is (10, 50, 100, 150).
        // The search box height is the hub toolbar bottom minus the action container bottom (10).
        FrameLayout root = new FrameLayout(mActivity);
        mFinalRectContainerView = new HubContainerView(mActivity);
        FrameLayout paneHostView = new FrameLayout(mActivity);
        View hubToolbarView = new View(mActivity);
        hubToolbarView.setId(R.id.hub_toolbar);
        View toolbarActionContainerView = new View(mActivity);
        toolbarActionContainerView.setId(R.id.toolbar_action_container);
        mFinalRectContainerView.addView(paneHostView);
        mFinalRectContainerView.addView(hubToolbarView);
        mFinalRectContainerView.addView(toolbarActionContainerView);
        root.addView(mFinalRectContainerView);
        root.layout(0, 0, 200, 200);
        mFinalRectContainerView.layout(10, 10, 100, 160);
        paneHostView.layout(0, 40, 90, 140);
        hubToolbarView.layout(0, 0, 90, 40);
        toolbarActionContainerView.layout(0, 0, 90, 30);

        when(mHubController.getPaneHostView()).thenReturn(paneHostView);
    }

    private void forceLayout() {
        // Force any layout delayed animations to run.
        forceLayoutRecursive(mHubContainerView);
    }

    private void forceLayoutRecursive(ViewGroup viewGroup) {
        viewGroup.layout(0, 0, 100, 100);
        for (int i = 0; i < viewGroup.getChildCount(); i++) {
            View child = viewGroup.getChildAt(i);
            if (child instanceof ViewGroup childViewGroup) {
                forceLayoutRecursive(childViewGroup);
            } else {
                child.layout(0, 0, 100, 100);
            }
        }
    }

    private void setUpHubLayoutForXr(boolean isXrFullSpaceMode) {
        mHubLayout.destroy();
        LazyOneshotSupplier<HubManager> hubManagerSupplier =
                LazyOneshotSupplier.fromValue(mHubManager);
        LazyOneshotSupplier<ViewGroup> rootViewSupplier =
                LazyOneshotSupplier.fromValue(mFrameLayout);
        HubLayoutDependencyHolder dependencyHolder =
                new HubLayoutDependencyHolder(
                        hubManagerSupplier,
                        rootViewSupplier,
                        mScrimController,
                        mOnAlphaChange,
                        () -> isXrFullSpaceMode);
        mHubLayout =
                spy(
                        new HubLayout(
                                mActivity,
                                mUpdateHost,
                                mRenderHost,
                                mLayoutStateProvider,
                                dependencyHolder,
                                mTabModelSelectorSupplier,
                                mDesktopWindowStateManager));
        mHubLayout.setTabModelSelector(mTabModelSelector);
        mHubLayout.setTabContentManager(mTabContentManager);
        mHubLayout.onFinishNativeInitialization();
    }

    private AnimatorSet setupHubLayoutAnimatorAndProviderWithMockAnimatorSet(
            @HubLayoutAnimationType int animationType) {
        AnimatorSet animatorSet = mock(AnimatorSet.class);
        when(mHubLayoutAnimatorMock.getAnimationType()).thenReturn(animationType);
        when(mHubLayoutAnimatorMock.getAnimatorSet()).thenReturn(animatorSet);
        when(mHubLayoutAnimatorProviderMock.getPlannedAnimationType()).thenReturn(animationType);
        mHubLayoutAnimatorSupplier = new SyncOneshotSupplierImpl<>();
        mHubLayoutAnimatorSupplier.set(mHubLayoutAnimatorMock);
        when(mHubLayoutAnimatorProviderMock.getAnimatorSupplier())
                .thenReturn(mHubLayoutAnimatorSupplier);
        return animatorSet;
    }
}
