// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.Context;
import android.os.Handler;
import android.os.Looper;
import android.view.Gravity;
import android.view.View;
import android.view.View.OnLayoutChangeListener;
import android.view.ViewGroup;

import androidx.coordinatorlayout.widget.CoordinatorLayout;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;

import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.browser_controls.BottomControlsLayer;
import org.chromium.chrome.browser.browser_controls.BottomControlsStacker;
import org.chromium.chrome.browser.browser_controls.BottomControlsStacker.LayerScrollBehavior;
import org.chromium.chrome.browser.browser_controls.BottomControlsStacker.LayerType;
import org.chromium.chrome.browser.browser_controls.BottomControlsStacker.LayerVisibility;
import org.chromium.chrome.browser.browser_controls.BrowserControlsSizer;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.browser_controls.BrowserStateBrowserControlsVisibilityDelegate;
import org.chromium.chrome.browser.browser_controls.TopControlsStacker;
import org.chromium.chrome.browser.browser_controls.TopControlsStacker.TopControlType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.toolbar.ToolbarPositionController.BottomControlsLayerWithOffset;
import org.chromium.chrome.browser.toolbar.ToolbarPositionController.StateTransition;
import org.chromium.chrome.browser.toolbar.ToolbarPositionController.ToolbarPositionAndSource;
import org.chromium.chrome.browser.toolbar.settings.AddressBarPreference;
import org.chromium.chrome.browser.toolbar.top.ToolbarLayout;
import org.chromium.chrome.browser.toolbar.top.ToolbarPhone;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.edge_to_edge.TopInsetProvider;
import org.chromium.chrome.browser.url_constants.UrlConstantResolver;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.user_prefs.UserPrefsJni;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.atomic.AtomicInteger;

/** Unit tests for {@link ToolbarPositionController}. */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures(ChromeFeatureList.CROSS_DEVICE_PREF_TRACKER_EXTRA_LOGS)
public class ToolbarPositionControllerTest {

    @Rule public MockitoRule mMockitoJUnit = MockitoJUnit.rule();
    @Mock Tab mTab;

    private static final int TOOLBAR_HEIGHT = 56;
    private static final int BAR_HEIGHT = 40;
    private static final int BAR_HEIGHT_WITH_BOTTOM_TOOLBAR = 30;
    private static final int CONTROL_CONTAINER_ID = 12356;

    private BrowserControlsStateProvider.Observer mBrowserControlsObserver;
    private int mBottomHeightChangeCount;

    private final BrowserControlsSizer mBrowserControlsSizer =
            new BrowserControlsSizer() {
                @ControlsPosition private int mControlsPosition = ControlsPosition.TOP;
                private int mTopControlsHeight;
                private int mTopControlsMinHeight;
                private int mRendererTopControlsOffset;
                private int mBottomControlsHeight;
                private int mBottomControlsMinHeight;
                private int mRendererBottomControlsOffset;

                @Override
                public void setBottomControlsHeight(
                        int bottomControlsHeight, int bottomControlsMinHeight) {
                    if (mBottomControlsHeight != bottomControlsHeight
                            || mBottomControlsMinHeight != bottomControlsMinHeight) {
                        mBottomHeightChangeCount++;
                    }
                    mBottomControlsHeight = bottomControlsHeight;
                    mBottomControlsMinHeight = bottomControlsMinHeight;
                }

                @Override
                public void setBottomControlsAdditionalHeight(int height) {}

                @Override
                public void setTopControlsHeight(int topControlsHeight, int topControlsMinHeight) {
                    mTopControlsHeight = topControlsHeight;
                    mTopControlsMinHeight = topControlsMinHeight;
                }

                @Override
                public void setAnimateBrowserControlsHeightChanges(
                        boolean animateBrowserControlsHeightChanges) {}

                @Override
                public void notifyBackgroundColor(int color) {}

                @Override
                public void setControlsPosition(
                        @ControlsPosition int controlsPosition,
                        int newTopControlsHeight,
                        int newTopControlsMinHeight,
                        int newRendererTopControlsOffset,
                        int newBottomControlsHeight,
                        int newBottomControlsMinHeight,
                        int newRendererBottomControlsOffset) {
                    mControlsPosition = controlsPosition;
                    mRendererTopControlsOffset = newRendererTopControlsOffset;
                    mRendererBottomControlsOffset = newRendererBottomControlsOffset;
                    setTopControlsHeight(newTopControlsHeight, newTopControlsMinHeight);
                    setBottomControlsHeight(newBottomControlsHeight, newBottomControlsMinHeight);
                }

                @Override
                public BrowserStateBrowserControlsVisibilityDelegate
                        getBrowserVisibilityDelegate() {
                    return null;
                }

                @Override
                public void showAndroidControls(boolean animate) {}

                @Override
                public void hideAndroidControls(boolean animate) {}

                @Override
                public void restoreControlsPositions() {}

                @Override
                public boolean offsetOverridden() {
                    return false;
                }

                @Override
                public int hideAndroidControlsAndClearOldToken(int oldToken) {
                    return 0;
                }

                @Override
                public void releaseAndroidControlsHidingToken(int token) {}

                @Override
                public void addObserver(Observer obs) {
                    mBrowserControlsObserver = obs;
                }

                @Override
                public void removeObserver(Observer obs) {
                    if (mBrowserControlsObserver == obs) mBrowserControlsObserver = null;
                }

                @Override
                public int getTopControlsHeight() {
                    return mTopControlsHeight;
                }

                @Override
                public int getTopControlsHairlineHeight() {
                    return 0;
                }

                @Override
                public int getTopControlsMinHeight() {
                    return mTopControlsMinHeight;
                }

                @Override
                public int getTopControlOffset() {
                    return mRendererTopControlsOffset;
                }

                @Override
                public int getTopControlsMinHeightOffset() {
                    return 0;
                }

                @Override
                public int getBottomControlsHeight() {
                    return mBottomControlsHeight;
                }

                @Override
                public int getBottomControlsMinHeight() {
                    return mBottomControlsMinHeight;
                }

                @Override
                public int getBottomControlsMinHeightOffset() {
                    return 0;
                }

                @Override
                public boolean shouldAnimateBrowserControlsHeightChanges() {
                    return false;
                }

                @Override
                public boolean hasBottomControlsHeightAnimation() {
                    return false;
                }

                @Override
                public int getBottomControlOffset() {
                    return mRendererBottomControlsOffset;
                }

                @Override
                public float getBrowserControlHiddenRatio() {
                    return 0;
                }

                @Override
                public int getContentOffset() {
                    return 0;
                }

                @Override
                public float getTopVisibleContentOffset() {
                    return 0;
                }

                @Override
                public int getAndroidControlsVisibility() {
                    return 0;
                }

                @Override
                public int getControlsPosition() {
                    return mControlsPosition;
                }

                @Override
                public boolean isVisibilityForced() {
                    return false;
                }
            };

    private final CoordinatorLayout.LayoutParams mControlContainerLayoutParams =
            new CoordinatorLayout.LayoutParams(400, TOOLBAR_HEIGHT);
    private final CoordinatorLayout.LayoutParams mProgressBarLayoutParams =
            new CoordinatorLayout.LayoutParams(400, 5);
    private final CoordinatorLayout.LayoutParams mToolbarLayoutParams =
            new CoordinatorLayout.LayoutParams(400, 80);
    private final CoordinatorLayout.LayoutParams mHairlineLayoutParams =
            new CoordinatorLayout.LayoutParams(400, 5);
    @Mock private ControlContainer mControlContainer;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private TopInsetProvider mTopInsetProvider;
    @Mock private EdgeToEdgeController mEdgeToEdgeController;
    @Mock private Profile mProfile;
    @Mock private UserPrefs.Natives mUserPrefsNatives;
    @Mock private PrefService mPrefs;
    @Mock private TopControlsStacker mTopControlsStacker;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private InsetObserver mInsetObserver;

    private ToolbarLayout mToolbarLayout;
    private View mControlContainerView;
    private View mProgressBarContainer;
    private ViewGroup mProgressBarParent;
    private Context mContext;
    private final SettableNonNullObservableSupplier<Boolean> mIsNtpShowing =
            ObservableSuppliers.createNonNull(false);
    private final SettableNonNullObservableSupplier<Boolean> mIsTabSwitcherShowing =
            ObservableSuppliers.createNonNull(false);
    private final SettableNonNullObservableSupplier<Boolean> mIsOmniboxFocused =
            ObservableSuppliers.createNonNull(false);
    private final SettableNonNullObservableSupplier<Boolean> mIsFindInPageShowing =
            ObservableSuppliers.createNonNull(false);
    private final SettableNonNullObservableSupplier<Boolean> mIsPictureInPictureShowing =
            ObservableSuppliers.createNonNull(false);
    private final SettableNonNullObservableSupplier<Integer> mToolbarPosition =
            ObservableSuppliers.createNonNull(ControlsPosition.TOP);
    private final FormFieldFocusedSupplier mIsFormFieldFocused = new FormFieldFocusedSupplier();
    private BottomControlsStacker mBottomControlsStacker;
    private ToolbarPositionController mController;
    private final SettableNonNullObservableSupplier<Integer> mBottomToolbarOffsetSupplier =
            ObservableSuppliers.createNonNull(0);
    private final SettableNonNullObservableSupplier<Integer> mKeyboardAccessoryHeightSupplier =
            ObservableSuppliers.createNonNull(0);
    private final SettableNonNullObservableSupplier<Integer> mControlContainerTranslationSupplier =
            ObservableSuppliers.createNonNull(0);
    private final SettableNonNullObservableSupplier<Integer> mControlContainerHeightSupplier =
            ObservableSuppliers.createNonNull(TOOLBAR_HEIGHT);
    private final SettableNonNullObservableSupplier<Integer> mKeyboardHeightSupplier =
            ObservableSuppliers.createNonNull(0);
    private SettableNonNullObservableSupplier<Profile> mProfileSupplier;
    private final SettableNullableObservableSupplier<Tab> mActivityTabSupplier =
            ObservableSuppliers.createNullable();
    private final SettableMonotonicObservableSupplier<EdgeToEdgeController>
            mEdgeToEdgeControllerSupplier = ObservableSuppliers.createMonotonic();
    private HistogramWatcher mStartupExpectation;
    private int mTopAnchorViewId = CONTROL_CONTAINER_ID;
    private int mHairlineHeight;

    public static class FakeKeyboardVisibilityDelegate extends KeyboardVisibilityDelegate {
        private boolean mIsObscuring;
        private boolean mIsVisible;

        public void setVisibilityForTests(boolean isShowing) {
            setVisibilityForTests(isShowing, isShowing);
        }

        public void setVisibilityForTests(boolean isObscuring, boolean isVisible) {
            boolean obscuringChanged = isObscuring != mIsObscuring;
            boolean visibleChanged = isVisible != mIsVisible;
            mIsObscuring = isObscuring;
            mIsVisible = isVisible;
            if (obscuringChanged) notifyListeners(isObscuring);
            if (visibleChanged) notifyVisibilityListeners(isVisible);
        }

        @Override
        public boolean isKeyboardObscuring(View view) {
            return mIsObscuring;
        }

        @Override
        public boolean isKeyboardVisible(View view) {
            return mIsVisible;
        }
    }

    private final FakeKeyboardVisibilityDelegate mKeyboardVisibilityDelegate =
            new FakeKeyboardVisibilityDelegate();

    @Before
    public void setUp() {
        mContext = ContextUtils.getApplicationContext();
        mContext.setTheme(R.style.Theme_BrowserUI_DayNight);
        mHairlineHeight =
                mContext.getResources().getDimensionPixelSize(R.dimen.toolbar_hairline_height);
        mToolbarLayout = new ToolbarPhone(mContext, /* attrs= */ null);
        mToolbarLayout.setLayoutParams(new ViewGroup.LayoutParams(400, 80));
        mControlContainerView = new View(mContext);
        mControlContainerView.setId(CONTROL_CONTAINER_ID);
        mProgressBarContainer = new View(mContext);
        mProgressBarParent = new CoordinatorLayout(mContext);
        mProgressBarParent.addView(mControlContainerView, mControlContainerLayoutParams);
        mProgressBarParent.addView(mProgressBarContainer, mProgressBarLayoutParams);

        doReturn(TOOLBAR_HEIGHT).when(mControlContainer).getToolbarHeight();
        doReturn(mControlContainerLayoutParams).when(mControlContainer).mutateLayoutParams();
        mHairlineLayoutParams.anchorGravity = Gravity.BOTTOM;
        mHairlineLayoutParams.gravity = Gravity.BOTTOM;
        mToolbarLayoutParams.bottomMargin = 1;
        doReturn(mHairlineLayoutParams).when(mControlContainer).mutateHairlineLayoutParams();
        doReturn(mToolbarLayoutParams).when(mControlContainer).mutateToolbarLayoutParams();
        doReturn(mControlContainerView).when(mControlContainer).getView();
        mBottomControlsStacker =
                new BottomControlsStacker(mBrowserControlsSizer, mContext, mWindowAndroid);
        mBrowserControlsSizer.setControlsPosition(
                ControlsPosition.TOP, TOOLBAR_HEIGHT, 0, 0, 0, 0, 0);
        when(mTopControlsStacker.getVisibleTopControlsTotalHeight())
                .thenAnswer(
                        inv ->
                                mBrowserControlsSizer.getTopControlsMinHeight()
                                        + (mToolbarPosition.get() == ControlsPosition.TOP
                                                ? TOOLBAR_HEIGHT
                                                : 0));
        when(mTopControlsStacker.getVisibleTopControlsMinHeight())
                .thenAnswer(inv -> mBrowserControlsSizer.getTopControlsMinHeight());
        mControlContainerLayoutParams.gravity = Gravity.START | Gravity.TOP;
        boolean animatedProgressBarEnabled =
                ChromeFeatures.AndroidAnimatedProgressBarInBrowser.isEnabled()
                        && ChromeFeatureList.sAndroidApb144Patch4.isEnabled();
        mProgressBarLayoutParams.gravity =
                animatedProgressBarEnabled ? Gravity.BOTTOM : Gravity.CENTER;
        mProgressBarLayoutParams.anchorGravity = Gravity.BOTTOM;
        mProgressBarLayoutParams.setAnchorId(CONTROL_CONTAINER_ID);
        mProfileSupplier = ObservableSuppliers.createNonNull(mProfile);
        UserPrefsJni.setInstanceForTesting(mUserPrefsNatives);
        when(mUserPrefsNatives.get(mProfile)).thenReturn(mPrefs);
        doReturn(mInsetObserver).when(mWindowAndroid).getInsetObserver();

        ResettersForTesting.register(
                ToolbarPositionController::resetCachedToolbarConfigurationForTesting);
        mStartupExpectation =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.ToolbarPosition.PositionAtStartup", ControlsPosition.TOP);

        mController =
                new ToolbarPositionController(
                        mBrowserControlsSizer,
                        ContextUtils.getAppSharedPreferences(),
                        mIsNtpShowing,
                        mIsTabSwitcherShowing,
                        mIsOmniboxFocused,
                        mIsFormFieldFocused.getObservable(),
                        mIsFindInPageShowing,
                        mIsPictureInPictureShowing,
                        mKeyboardAccessoryHeightSupplier,
                        mKeyboardVisibilityDelegate,
                        mControlContainer,
                        mToolbarLayout,
                        mTopControlsStacker,
                        mBottomControlsStacker,
                        mBottomSheetController,
                        mBottomToolbarOffsetSupplier,
                        mProgressBarContainer,
                        mControlContainerTranslationSupplier,
                        mControlContainerHeightSupplier,
                        mTopInsetProvider,
                        mEdgeToEdgeControllerSupplier,
                        new Handler(Looper.getMainLooper()),
                        mContext,
                        mToolbarPosition,
                        mProfileSupplier,
                        mActivityTabSupplier,
                        mKeyboardHeightSupplier,
                        () -> mTopAnchorViewId,
                        mWindowAndroid);
    }

    /**
     * Simulate user changing toolbar anchor preference.
     *
     * @param showToolbarOnTop desired preference, or null to remove the key from settings,
     *     simulating the "default" state.
     */
    void setUserToolbarAnchorPreference(Boolean showToolbarOnTop) {
        if (showToolbarOnTop == null) {
            AddressBarPreference.setToolbarPositionAndSource(ToolbarPositionAndSource.TOP_SETTINGS);
            ToolbarPositionController.resetCachedToolbarConfigurationForTesting();
        } else {
            AddressBarPreference.setToolbarPositionAndSource(
                    showToolbarOnTop
                            ? ToolbarPositionAndSource.TOP_LONG_PRESS
                            : ToolbarPositionAndSource.BOTTOM_LONG_PRESS);
        }
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    @Config(qualifiers = "ldltr-sw600dp")
    public void testIsToolbarPositionCustomizationEnabled_tablet() {
        assertFalse(
                ToolbarPositionController.isToolbarPositionCustomizationEnabled(mContext, false));
    }

    @Test
    @Config(qualifiers = "sw400dp")
    public void testIsToolbarPositionCustomizationEnabled_phone() {
        assertFalse(
                ToolbarPositionController.isToolbarPositionCustomizationEnabled(mContext, true));
        assertTrue(
                ToolbarPositionController.isToolbarPositionCustomizationEnabled(mContext, false));
    }

    @Test
    @Config(qualifiers = "sw400dp")
    public void testIsToolbarPositionCustomizationEnabled_foldable() {
        DeviceInfo.setIsFoldableForTesting(true);
        assertTrue(
                ToolbarPositionController.isToolbarPositionCustomizationEnabled(mContext, false));
    }

    @Test
    @Config(qualifiers = "sw400dp")
    public void testMetrics() {
        mStartupExpectation.assertExpected();
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Android.ToolbarPosition.PositionPrefChanged",
                                ControlsPosition.BOTTOM,
                                ControlsPosition.TOP)
                        .build();

        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ true);
        watcher.assertExpected();
    }

    @Test
    @Config(qualifiers = "sw400dp")
    public void testUpdatePositionChangesWithPref() {
        assertControlsAtTop();
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        assertControlsAtBottom();
        verify(mPrefs, times(1))
                .setBoolean(eq(ToolbarPositionController.BOTTOM_OMNIBOX_EVER_USED_PREF), eq(true));

        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ true);
        assertControlsAtTop();
        verify(mPrefs, times(1))
                .setBoolean(eq(ToolbarPositionController.BOTTOM_OMNIBOX_EVER_USED_PREF), eq(true));
    }

    @Test
    @Config(qualifiers = "sw400dp")
    public void testUpdatePositionChangesWithNtpState() {
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        assertControlsAtBottom();

        mIsNtpShowing.set(true);
        assertControlsAtTop();

        mIsNtpShowing.set(false);
        assertControlsAtBottom();
    }

    @Test
    @Config(qualifiers = "sw400dp")
    public void testUpdatePositionChangesWithTabSwitcherState() {
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        assertControlsAtBottom();

        mIsTabSwitcherShowing.set(true);
        assertControlsAtTop();

        mIsTabSwitcherShowing.set(false);
        assertControlsAtBottom();
    }

    @Test
    @Config(qualifiers = "sw400dp")
    public void testUpdatePositionChangesWithOmniboxFocusState() {
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        assertControlsAtBottom();

        mIsOmniboxFocused.set(true);
        assertControlsAtTop();

        mIsOmniboxFocused.set(false);
        assertControlsAtBottom();
    }

    @Test
    @Config(qualifiers = "sw400dp")
    public void testUpdatePositionFormField_MiniOriginBar() {
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        assertControlsAtBottom();

        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);
        assertControlsAtBottom();
    }

    @Test
    @Config(qualifiers = "sw400dp")
    public void testUpdatePositionChangesWithFindInPage() {
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        assertControlsAtBottom();

        mIsFindInPageShowing.set(true);
        assertControlsAtTop();

        mIsFindInPageShowing.set(false);
        assertControlsAtBottom();
    }

    @Test
    @Config(qualifiers = "sw400dp")
    public void testBottomControlsStacker() {
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        assertControlsAtBottom();

        assertEquals(TOOLBAR_HEIGHT, mBottomControlsStacker.getTotalHeight());
    }

    @Test
    @Config(qualifiers = "sw400dp")
    public void testBottomControlsStacker_toolbarLayer() {
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        assertControlsAtBottom();
        mBrowserControlsObserver.onBottomControlsHeightAnimationEnded();

        BottomControlsLayer toolbarLayer =
                mBottomControlsStacker.getLayerForTesting(LayerType.BOTTOM_TOOLBAR);
        assertEquals(TOOLBAR_HEIGHT, toolbarLayer.getHeight());
        assertEquals(LayerVisibility.VISIBLE, toolbarLayer.getLayerVisibility());
        assertEquals(LayerScrollBehavior.DEFAULT_SCROLL_OFF, toolbarLayer.getScrollBehavior());

        toolbarLayer.onBrowserControlsOffsetUpdate(12);
        assertEquals(12f, mControlContainerView.getTranslationY(), 0f);
        assertEquals(12, mBottomToolbarOffsetSupplier.get().intValue());
    }

    @Test
    @Config(qualifiers = "sw400dp")
    public void testBottomControlsStacker_progressBarLayer() {
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        assertControlsAtBottom();

        BottomControlsLayer progressBarLayer =
                mBottomControlsStacker.getLayerForTesting(LayerType.PROGRESS_BAR);
        assertEquals(0, progressBarLayer.getHeight());
        assertEquals(LayerVisibility.SHOWING, progressBarLayer.getLayerVisibility());
        assertEquals(LayerScrollBehavior.DEFAULT_SCROLL_OFF, progressBarLayer.getScrollBehavior());

        // While the bottom toolbar is animating in, offset updates position the progress bar above
        // the toolbar so it does not stay at the bottom of the screen.
        progressBarLayer.onBrowserControlsOffsetUpdate(-TOOLBAR_HEIGHT);
        assertEquals((float) -TOOLBAR_HEIGHT, mProgressBarContainer.getTranslationY(), 0f);

        mBrowserControlsObserver.onBottomControlsHeightAnimationEnded();
        assertEquals(LayerVisibility.VISIBLE, progressBarLayer.getLayerVisibility());

        progressBarLayer.onBrowserControlsOffsetUpdate(-12);
        assertEquals(-12f, mProgressBarContainer.getTranslationY(), 0f);

        // While animating back to the top, offset updates for the hiding bottom controls must not
        // overwrite the reset top translation.
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ true);
        assertControlsAtTop();
        assertEquals(LayerVisibility.HIDING, progressBarLayer.getLayerVisibility());
        progressBarLayer.onBrowserControlsOffsetUpdate(-24);
        assertEquals(0f, mProgressBarContainer.getTranslationY(), 0f);
    }

    @Test
    @Config(qualifiers = "sw400dp")
    public void testBottomControlsStacker_visibilityChanges() {
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        assertControlsAtBottom();

        BottomControlsLayer toolbarLayer =
                mBottomControlsStacker.getLayerForTesting(LayerType.BOTTOM_TOOLBAR);
        BottomControlsLayer progressBarLayer =
                mBottomControlsStacker.getLayerForTesting(LayerType.PROGRESS_BAR);
        mControlContainerView.setTranslationY(12);
        mProgressBarContainer.setTranslationY(-12);

        mIsOmniboxFocused.set(true);
        assertControlsAtTop();
        mBrowserControlsObserver.onBottomControlsHeightAnimationEnded();

        assertEquals(LayerVisibility.HIDDEN, toolbarLayer.getLayerVisibility());
        assertEquals(0f, mControlContainerView.getTranslationY(), 0f);
        assertEquals(LayerVisibility.HIDDEN, progressBarLayer.getLayerVisibility());
        assertEquals(0f, mProgressBarContainer.getTranslationY(), 0f);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.PICTURE_IN_PICTURE_MOVES_TOOLBAR_ANDROID)
    public void testCalculateStateTransition() {
        boolean prefStateChanged = false;
        boolean ntpShowing = false;
        boolean tabSwitcherShowing = false;
        boolean isOmniboxFocused = false;
        boolean isFindInPageShowing = false;
        boolean isPictureInPictureShowing = false;
        boolean isFormFieldFocusedWithKeyboardVisible = false;
        boolean doesUserPreferTopToolbar = false;

        assertEquals(
                StateTransition.NONE,
                ToolbarPositionController.calculateStateTransition(
                        prefStateChanged,
                        ntpShowing,
                        tabSwitcherShowing,
                        isOmniboxFocused,
                        isFindInPageShowing,
                        isPictureInPictureShowing,
                        isFormFieldFocusedWithKeyboardVisible,
                        /* isBrowserControlsHidden= */ false,
                        doesUserPreferTopToolbar,
                        ControlsPosition.BOTTOM));

        assertEquals(
                StateTransition.SNAP_TO_TOP,
                ToolbarPositionController.calculateStateTransition(
                        prefStateChanged,
                        true,
                        tabSwitcherShowing,
                        isOmniboxFocused,
                        isFindInPageShowing,
                        isPictureInPictureShowing,
                        isFormFieldFocusedWithKeyboardVisible,
                        /* isBrowserControlsHidden= */ false,
                        doesUserPreferTopToolbar,
                        ControlsPosition.BOTTOM));

        assertEquals(
                StateTransition.SNAP_TO_TOP,
                ToolbarPositionController.calculateStateTransition(
                        prefStateChanged,
                        ntpShowing,
                        true,
                        isOmniboxFocused,
                        isFindInPageShowing,
                        isPictureInPictureShowing,
                        isFormFieldFocusedWithKeyboardVisible,
                        /* isBrowserControlsHidden= */ false,
                        doesUserPreferTopToolbar,
                        ControlsPosition.BOTTOM));

        assertEquals(
                StateTransition.SNAP_TO_TOP,
                ToolbarPositionController.calculateStateTransition(
                        prefStateChanged,
                        ntpShowing,
                        true,
                        isOmniboxFocused,
                        isFindInPageShowing,
                        isPictureInPictureShowing,
                        isFormFieldFocusedWithKeyboardVisible,
                        /* isBrowserControlsHidden= */ false,
                        doesUserPreferTopToolbar,
                        ControlsPosition.BOTTOM));

        assertEquals(
                StateTransition.SNAP_TO_TOP,
                ToolbarPositionController.calculateStateTransition(
                        prefStateChanged,
                        ntpShowing,
                        tabSwitcherShowing,
                        true,
                        isFindInPageShowing,
                        isPictureInPictureShowing,
                        isFormFieldFocusedWithKeyboardVisible,
                        /* isBrowserControlsHidden= */ false,
                        doesUserPreferTopToolbar,
                        ControlsPosition.BOTTOM));

        assertEquals(
                StateTransition.SNAP_TO_TOP,
                ToolbarPositionController.calculateStateTransition(
                        prefStateChanged,
                        ntpShowing,
                        tabSwitcherShowing,
                        isOmniboxFocused,
                        true,
                        isPictureInPictureShowing,
                        isFormFieldFocusedWithKeyboardVisible,
                        /* isBrowserControlsHidden= */ false,
                        doesUserPreferTopToolbar,
                        ControlsPosition.BOTTOM));

        assertEquals(
                StateTransition.SNAP_TO_TOP,
                ToolbarPositionController.calculateStateTransition(
                        prefStateChanged,
                        ntpShowing,
                        tabSwitcherShowing,
                        isOmniboxFocused,
                        isFindInPageShowing,
                        true,
                        isFormFieldFocusedWithKeyboardVisible,
                        /* isBrowserControlsHidden= */ false,
                        doesUserPreferTopToolbar,
                        ControlsPosition.BOTTOM));

        assertEquals(
                StateTransition.NONE,
                ToolbarPositionController.calculateStateTransition(
                        prefStateChanged,
                        ntpShowing,
                        tabSwitcherShowing,
                        isOmniboxFocused,
                        isFindInPageShowing,
                        isPictureInPictureShowing,
                        true,
                        /* isBrowserControlsHidden= */ false,
                        doesUserPreferTopToolbar,
                        ControlsPosition.BOTTOM));

        assertEquals(
                StateTransition.SNAP_TO_BOTTOM,
                ToolbarPositionController.calculateStateTransition(
                        prefStateChanged,
                        ntpShowing,
                        tabSwitcherShowing,
                        isOmniboxFocused,
                        isFindInPageShowing,
                        isPictureInPictureShowing,
                        isFormFieldFocusedWithKeyboardVisible,
                        /* isBrowserControlsHidden= */ false,
                        doesUserPreferTopToolbar,
                        ControlsPosition.TOP));

        assertEquals(
                StateTransition.SNAP_TO_BOTTOM,
                ToolbarPositionController.calculateStateTransition(
                        prefStateChanged,
                        ntpShowing,
                        tabSwitcherShowing,
                        isOmniboxFocused,
                        isFindInPageShowing,
                        isPictureInPictureShowing,
                        isFormFieldFocusedWithKeyboardVisible,
                        /* isBrowserControlsHidden= */ false,
                        doesUserPreferTopToolbar,
                        ControlsPosition.TOP));

        AddressBarPreference.setToolbarPositionAndSource(
                ToolbarPositionAndSource.BOTTOM_LONG_PRESS);
        assertEquals(
                StateTransition.ANIMATE_TO_BOTTOM,
                ToolbarPositionController.calculateStateTransition(
                        true,
                        ntpShowing,
                        tabSwitcherShowing,
                        isOmniboxFocused,
                        isFindInPageShowing,
                        isPictureInPictureShowing,
                        isFormFieldFocusedWithKeyboardVisible,
                        /* isBrowserControlsHidden= */ false,
                        doesUserPreferTopToolbar,
                        ControlsPosition.TOP));

        AddressBarPreference.setToolbarPositionAndSource(ToolbarPositionAndSource.BOTTOM_SETTINGS);
        assertEquals(
                StateTransition.SNAP_TO_BOTTOM,
                ToolbarPositionController.calculateStateTransition(
                        true,
                        ntpShowing,
                        tabSwitcherShowing,
                        isOmniboxFocused,
                        isFindInPageShowing,
                        isPictureInPictureShowing,
                        isFormFieldFocusedWithKeyboardVisible,
                        /* isBrowserControlsHidden= */ false,
                        doesUserPreferTopToolbar,
                        ControlsPosition.TOP));

        AddressBarPreference.setToolbarPositionAndSource(ToolbarPositionAndSource.TOP_LONG_PRESS);
        assertEquals(
                StateTransition.ANIMATE_TO_TOP,
                ToolbarPositionController.calculateStateTransition(
                        true,
                        ntpShowing,
                        tabSwitcherShowing,
                        isOmniboxFocused,
                        isFindInPageShowing,
                        isPictureInPictureShowing,
                        isFormFieldFocusedWithKeyboardVisible,
                        /* isBrowserControlsHidden= */ false,
                        true,
                        ControlsPosition.BOTTOM));

        AddressBarPreference.setToolbarPositionAndSource(ToolbarPositionAndSource.TOP_SETTINGS);
        assertEquals(
                StateTransition.SNAP_TO_TOP,
                ToolbarPositionController.calculateStateTransition(
                        true,
                        ntpShowing,
                        tabSwitcherShowing,
                        isOmniboxFocused,
                        isFindInPageShowing,
                        isPictureInPictureShowing,
                        isFormFieldFocusedWithKeyboardVisible,
                        /* isBrowserControlsHidden= */ false,
                        true,
                        ControlsPosition.BOTTOM));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.PICTURE_IN_PICTURE_MOVES_TOOLBAR_ANDROID)
    public void testPictureInPictureShowing_snapsToTopAndBack() {
        AddressBarPreference.setToolbarPositionAndSource(ToolbarPositionAndSource.BOTTOM_SETTINGS);
        assertEquals(ControlsPosition.BOTTOM, (int) mToolbarPosition.get());

        mIsPictureInPictureShowing.set(true);
        assertEquals(ControlsPosition.TOP, (int) mToolbarPosition.get());

        mIsPictureInPictureShowing.set(false);
        assertEquals(ControlsPosition.BOTTOM, (int) mToolbarPosition.get());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.PICTURE_IN_PICTURE_MOVES_TOOLBAR_ANDROID)
    public void testPictureInPictureShowing_userPrefersTop_remainsOnTop() {
        AddressBarPreference.setToolbarPositionAndSource(ToolbarPositionAndSource.TOP_SETTINGS);
        assertEquals(ControlsPosition.TOP, (int) mToolbarPosition.get());

        mIsPictureInPictureShowing.set(true);
        assertEquals(ControlsPosition.TOP, (int) mToolbarPosition.get());

        mIsPictureInPictureShowing.set(false);
        assertEquals(ControlsPosition.TOP, (int) mToolbarPosition.get());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.PICTURE_IN_PICTURE_MOVES_TOOLBAR_ANDROID)
    public void testPictureInPictureShowing_flagDisabled_remainsAtBottom() {
        AddressBarPreference.setToolbarPositionAndSource(ToolbarPositionAndSource.BOTTOM_SETTINGS);
        assertEquals(ControlsPosition.BOTTOM, (int) mToolbarPosition.get());

        mIsPictureInPictureShowing.set(true);
        assertEquals(ControlsPosition.BOTTOM, (int) mToolbarPosition.get());

        mIsPictureInPictureShowing.set(false);
        assertEquals(ControlsPosition.BOTTOM, (int) mToolbarPosition.get());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.PICTURE_IN_PICTURE_MOVES_TOOLBAR_ANDROID)
    public void testCalculateStateTransition_flagDisabled_pipIgnored() {
        assertEquals(
                StateTransition.NONE,
                ToolbarPositionController.calculateStateTransition(
                        /* prefStateChanged= */ false,
                        /* ntpShowing= */ false,
                        /* tabSwitcherShowing= */ false,
                        /* isOmniboxFocused= */ false,
                        /* isFindInPageShowing= */ false,
                        /* isPictureInPictureShowing= */ true,
                        /* isFormFieldFocusedWithKeyboardVisible= */ false,
                        /* isBrowserControlsHidden= */ false,
                        /* doesUserPreferTopToolbar= */ false,
                        ControlsPosition.BOTTOM));
    }

    @Test
    public void shouldShowToolbarOnTop_withNtpUrl() {
        Tab tab = mock(Tab.class);
        doReturn(new GURL(UrlConstantResolver.getOriginalNativeNtpUrl())).when(tab).getUrl();

        // By default, Toolbar should be anchored on top.
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ null);
        assertTrue(ToolbarPositionController.shouldShowToolbarOnTop(tab));

        // When the user explicitly asks for bottom toolbar, NTP should still show that toolbar on
        // top.
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        assertTrue(ToolbarPositionController.shouldShowToolbarOnTop(tab));

        // ... NTP always shows toolbar on top.
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ true);
        assertTrue(ToolbarPositionController.shouldShowToolbarOnTop(tab));
    }

    @Test
    public void shouldShowToolbarOnTop_withIncognitoNtpUrl() {
        Tab tab = mock(Tab.class);
        doReturn(new GURL(UrlConstantResolver.getOriginalNativeNtpUrl())).when(tab).getUrl();
        doReturn(true).when(tab).isIncognitoBranded();

        // By default, Toolbar should be anchored on top.
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ null);
        assertTrue(ToolbarPositionController.shouldShowToolbarOnTop(tab));

        // When the user explicitly asks for bottom toolbar the incognito NTP should show toolbar on
        // the bottom.
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        assertFalse(ToolbarPositionController.shouldShowToolbarOnTop(tab));

        // ... same for the explicit top toolbar.
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ true);
        assertTrue(ToolbarPositionController.shouldShowToolbarOnTop(tab));
    }

    @Test
    public void shouldShowToolbarOnTop_withNonNtpUrl() {
        // This test does not instantiate ToolbarPositionController, meaning there is no Preference
        // observer watching for settings changes.
        Tab tab = mock(Tab.class);
        doReturn(new GURL(UrlConstants.ABOUT_URL)).when(tab).getUrl();

        // By default, Toolbar should be anchored on top.
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ null);
        ToolbarPositionController.resetCachedToolbarConfigurationForTesting();
        assertTrue(ToolbarPositionController.shouldShowToolbarOnTop(tab));

        // When the user explicitly asks for bottom toolbar, non-NTP URLs should obey.
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        ToolbarPositionController.resetCachedToolbarConfigurationForTesting();
        assertFalse(ToolbarPositionController.shouldShowToolbarOnTop(tab));

        // ... same if the User wants explicitly Top toolbar.
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ true);
        ToolbarPositionController.resetCachedToolbarConfigurationForTesting();
        assertTrue(ToolbarPositionController.shouldShowToolbarOnTop(tab));
    }

    @Test
    public void shouldShowToolbarOnTop_edgeCases() {
        // This test does not instantiate ToolbarPositionController, meaning there is no Preference
        // observer watching for settings changes.
        Tab tab = mock(Tab.class);

        // By default, Toolbar should be anchored on top.
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ null);
        ToolbarPositionController.resetCachedToolbarConfigurationForTesting();
        assertTrue(ToolbarPositionController.shouldShowToolbarOnTop(null));
        assertTrue(ToolbarPositionController.shouldShowToolbarOnTop(tab));

        // In the absence of relevant signals, assume regular tab.
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        ToolbarPositionController.resetCachedToolbarConfigurationForTesting();
        assertFalse(ToolbarPositionController.shouldShowToolbarOnTop(null));
        assertFalse(ToolbarPositionController.shouldShowToolbarOnTop(tab));

        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ true);
        ToolbarPositionController.resetCachedToolbarConfigurationForTesting();
        assertTrue(ToolbarPositionController.shouldShowToolbarOnTop(null));
        assertTrue(ToolbarPositionController.shouldShowToolbarOnTop(tab));
    }

    @Test
    public void testControlContainerTranslationAdjustments() {
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);
        assertControlsAtBottom();

        int baseTranslation = 12;
        BottomControlsLayerWithOffset toolbarLayer =
                (BottomControlsLayerWithOffset)
                        mBottomControlsStacker.getLayerForTesting(LayerType.BOTTOM_TOOLBAR);
        toolbarLayer.onBrowserControlsOffsetUpdate(baseTranslation);
        assertEquals((float) baseTranslation, mControlContainerView.getTranslationY(), 0f);

        final int chinHeight = 36;
        int keyboardAccessoryHeight = 100;
        mKeyboardAccessoryHeightSupplier.set(keyboardAccessoryHeight);
        mBottomControlsStacker.addLayer(
                new BottomControlsLayer() {
                    @Override
                    public int getType() {
                        return LayerType.BOTTOM_CHIN;
                    }

                    @Override
                    public int getScrollBehavior() {
                        return LayerScrollBehavior.DEFAULT_SCROLL_OFF;
                    }

                    @Override
                    public int getHeight() {
                        return chinHeight;
                    }

                    @Override
                    public int getLayerVisibility() {
                        return LayerVisibility.VISIBLE;
                    }
                });
        mBottomControlsStacker.requestLayerUpdate(false);
        toolbarLayer.onBrowserControlsOffsetUpdate(baseTranslation);
        assertEquals(
                (float) (baseTranslation + chinHeight),
                mControlContainerView.getTranslationY(),
                0f);
        assertEquals(baseTranslation + chinHeight, mBottomToolbarOffsetSupplier.get().intValue());

        mKeyboardAccessoryHeightSupplier.set(0);
        mControlContainerTranslationSupplier.set(10);
        assertEquals((float) (baseTranslation + 10), mControlContainerView.getTranslationY(), 0f);
        assertEquals(baseTranslation + 10, mBottomToolbarOffsetSupplier.get().intValue());

        mControlContainerTranslationSupplier.set(20);
        assertEquals((float) (baseTranslation + 20), mControlContainerView.getTranslationY(), 0f);
        assertEquals(baseTranslation + 20, mBottomToolbarOffsetSupplier.get().intValue());
    }

    @Test
    public void testKeyboardAccessoryHeight() {
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);
        assertControlsAtBottom();
        int keyboardAccessoryHeight = 100;
        mKeyboardAccessoryHeightSupplier.set(keyboardAccessoryHeight);

        assertEquals(100, mControlContainerLayoutParams.bottomMargin);
    }

    @Test
    public void testParentLayoutInLayoutDuringPositionChange() {
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        assertControlsAtBottom();

        mIsNtpShowing.set(true);
        // Emulate the reactive stacker-driven anchor update (see
        // assertControlsAtTop()) while the parent is mid-layout. Because the
        // parent is mid-layout, updateProgressBarAnchor() posts the change
        // instead of applying it synchronously; changing params mid-layout pass
        // can cause a crash.
        OnLayoutChangeListener listener =
                new OnLayoutChangeListener() {
                    @Override
                    public void onLayoutChange(
                            View v,
                            int left,
                            int top,
                            int right,
                            int bottom,
                            int oldLeft,
                            int oldTop,
                            int oldRight,
                            int oldBottom) {
                        v.removeOnLayoutChangeListener(this);
                        assertTrue(mProgressBarParent.isInLayout());
                        mController.updateProgressBarAnchor();

                        // Progress bar params should not have changed synchronously during layout.
                        assertEquals(Gravity.BOTTOM, mProgressBarLayoutParams.gravity);
                        assertEquals(Gravity.NO_GRAVITY, mProgressBarLayoutParams.anchorGravity);
                        assertEquals(View.NO_ID, mProgressBarLayoutParams.getAnchorId());
                    }
                };
        mProgressBarContainer.addOnLayoutChangeListener(listener);
        Robolectric.buildActivity(Activity.class).setup().get().setContentView(mProgressBarParent);

        // Run the posted task to complete changing the progress bar layout params.
        RobolectricUtil.runAllBackgroundAndUi();
        assertControlsAtTop();
    }

    @Test
    public void testOnToEdgeChange() {
        mActivityTabSupplier.set(mock(Tab.class));
        int topInset = 50;

        // Test case to apply the top inset.
        mController.onToEdgeChange(topInset, /* consumeTopInset= */ true, LayoutType.BROWSING);
        // Verifies that the topInset is sent to toolbar as a top padding.
        assertEquals(topInset, mToolbarLayout.getEdgeToEdgeTopPadding());
        assertEquals(topInset, mToolbarLayout.getPaddingTop());

        // Test case to remove the top inset.
        mController.onToEdgeChange(topInset, /* consumeTopInset= */ false, LayoutType.BROWSING);
        assertEquals(0, mToolbarLayout.getEdgeToEdgeTopPadding());
        assertEquals(0, mToolbarLayout.getPaddingTop());
    }

    @Test
    public void testOnToEdgeChange_NullTab_ReturnEarly() {
        // mActivityTabSupplier is not set, so the active tab is null.
        int topInset = 50;

        boolean result =
                mController.onToEdgeChange(
                        topInset, /* consumeTopInset= */ true, LayoutType.BROWSING);

        assertFalse(result);
        assertEquals(0, mToolbarLayout.getEdgeToEdgeTopPadding());
        assertEquals(0, mToolbarLayout.getPaddingTop());
    }

    @Test
    public void testOnToEdgeChange_NullTab_ToolbarSwipe() {
        // mActivityTabSupplier is not set, so the active tab is null.
        int topInset = 50;

        boolean result =
                mController.onToEdgeChange(
                        topInset, /* consumeTopInset= */ true, LayoutType.TOOLBAR_SWIPE);

        // Toolbar swipe should NOT return early even with a null tab.
        assertTrue(result);
        assertEquals(topInset, mToolbarLayout.getEdgeToEdgeTopPadding());
        assertEquals(topInset, mToolbarLayout.getPaddingTop());
    }

    @Test
    public void testOnToEdgeChange_NullTab_HubClearsTopPadding() {
        mActivityTabSupplier.set(mock(Tab.class));
        int topInset = 50;

        assertTrue(
                mController.onToEdgeChange(
                        topInset, /* consumeTopInset= */ true, LayoutType.BROWSING));
        assertEquals(topInset, mToolbarLayout.getEdgeToEdgeTopPadding());
        assertEquals(topInset, mToolbarLayout.getPaddingTop());

        mActivityTabSupplier.set(null);
        assertTrue(
                mController.onToEdgeChange(topInset, /* consumeTopInset= */ false, LayoutType.HUB));
        assertEquals(0, mToolbarLayout.getEdgeToEdgeTopPadding());
        assertEquals(0, mToolbarLayout.getPaddingTop());
    }

    @Test
    public void testOnToEdgeChange_NullTab_HubDoesNotConsumeTopInset() {
        // mActivityTabSupplier is not set, so the active tab is null.
        int topInset = 50;

        boolean result =
                mController.onToEdgeChange(topInset, /* consumeTopInset= */ true, LayoutType.HUB);

        assertFalse(result);
        assertEquals(0, mToolbarLayout.getEdgeToEdgeTopPadding());
        assertEquals(0, mToolbarLayout.getPaddingTop());
    }

    @Test
    @Config(sdk = 30)
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testTopInsetAdjustment_EdgeToEdgeRefactorEnabled() {
        verify(mTopInsetProvider, never()).addObserver(any());
        mActivityTabSupplier.set(mock(Tab.class));
        when(mEdgeToEdgeController.tabShouldDrawFullTopEdgeToEdge()).thenReturn(true);
        mEdgeToEdgeControllerSupplier.set(mEdgeToEdgeController);

        ArgumentCaptor<TopInsetProvider.Observer> observerCaptor =
                ArgumentCaptor.forClass(TopInsetProvider.Observer.class);
        verify(mEdgeToEdgeController).addObserver(observerCaptor.capture());
        TopInsetProvider.Observer observer = observerCaptor.getValue();

        int topInset = 50;
        observer.onToEdgeChange(topInset, /* consumeTopInset= */ true, LayoutType.BROWSING);
        assertEquals(topInset, mToolbarLayout.getEdgeToEdgeTopPadding());
        assertEquals(topInset, mToolbarLayout.getPaddingTop());

        observer.onToEdgeChange(0, /* consumeTopInset= */ false, LayoutType.BROWSING);
        assertEquals(0, mToolbarLayout.getEdgeToEdgeTopPadding());
        assertEquals(0, mToolbarLayout.getPaddingTop());

        mController.destroy();
        verify(mEdgeToEdgeController).removeObserver(observer);
    }

    @Test
    @Config(sdk = 30)
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/true")
    public void testTopInsetAdjustment_TopEdgeToEdge_SkipsToolbarPaddingForOptedInWebPage() {
        mActivityTabSupplier.set(mock(Tab.class));
        mEdgeToEdgeControllerSupplier.set(mEdgeToEdgeController);

        ArgumentCaptor<TopInsetProvider.Observer> observerCaptor =
                ArgumentCaptor.forClass(TopInsetProvider.Observer.class);
        verify(mEdgeToEdgeController).addObserver(observerCaptor.capture());
        TopInsetProvider.Observer observer = observerCaptor.getValue();

        int topInset = 50;

        // 1. On a viewport-fit=cover web page, consumeTopInset is true, but the top scalp handles
        // the status bar inset (tabShouldDrawFullTopEdgeToEdge() == false), so the toolbar must
        // not add internal top padding.
        when(mEdgeToEdgeController.tabShouldDrawFullTopEdgeToEdge()).thenReturn(false);
        observer.onToEdgeChange(topInset, /* consumeTopInset= */ true, LayoutType.BROWSING);
        assertEquals(0, mToolbarLayout.getEdgeToEdgeTopPadding());
        assertEquals(0, mToolbarLayout.getPaddingTop());

        // 2. Switching to a custom-background NTP (tabShouldDrawFullTopEdgeToEdge() == true, no
        // top scalp) should apply the top inset padding to the toolbar.
        when(mEdgeToEdgeController.tabShouldDrawFullTopEdgeToEdge()).thenReturn(true);
        observer.onToEdgeChange(topInset, /* consumeTopInset= */ true, LayoutType.BROWSING);
        assertEquals(topInset, mToolbarLayout.getEdgeToEdgeTopPadding());
        assertEquals(topInset, mToolbarLayout.getPaddingTop());

        // 3. Switching directly back to a viewport-fit=cover web page (where consumeTopInset is
        // still true, but tabShouldDrawFullTopEdgeToEdge() becomes false) must clear the toolbar
        // padding back to 0 so it doesn't double-pad with the top scalp.
        when(mEdgeToEdgeController.tabShouldDrawFullTopEdgeToEdge()).thenReturn(false);
        observer.onToEdgeChange(topInset, /* consumeTopInset= */ true, LayoutType.BROWSING);
        assertEquals(0, mToolbarLayout.getEdgeToEdgeTopPadding());
        assertEquals(0, mToolbarLayout.getPaddingTop());
    }

    @Test
    @Config(sdk = 30)
    @EnableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET + ":enable_top_edge_to_edge/false")
    public void testTopInsetAdjustment_EdgeToEdgeRefactorOnlyArm() {
        mActivityTabSupplier.set(mock(Tab.class));
        when(mEdgeToEdgeController.tabShouldDrawFullTopEdgeToEdge()).thenReturn(false);
        mEdgeToEdgeControllerSupplier.set(mEdgeToEdgeController);

        ArgumentCaptor<TopInsetProvider.Observer> observerCaptor =
                ArgumentCaptor.forClass(TopInsetProvider.Observer.class);
        verify(mEdgeToEdgeController).addObserver(observerCaptor.capture());
        TopInsetProvider.Observer observer = observerCaptor.getValue();

        // In the refactor-only arm (no top scalp), consumeTopInset=true should still pad the
        // toolbar even before the native page finishes initializing.
        int topInset = 50;
        observer.onToEdgeChange(topInset, /* consumeTopInset= */ true, LayoutType.BROWSING);
        assertEquals(topInset, mToolbarLayout.getEdgeToEdgeTopPadding());
        assertEquals(topInset, mToolbarLayout.getPaddingTop());
    }

    @Test
    @Config(sdk = 30)
    @DisableFeatures(ChromeFeatureList.EDGE_TO_EDGE_TOP_INSET)
    public void testTopInsetAdjustment_EdgeToEdgeRefactorDisabled() {
        mActivityTabSupplier.set(mock(Tab.class));
        mEdgeToEdgeControllerSupplier.set(mEdgeToEdgeController);
        verify(mEdgeToEdgeController, never()).addObserver(any());

        ArgumentCaptor<TopInsetProvider.Observer> observerCaptor =
                ArgumentCaptor.forClass(TopInsetProvider.Observer.class);
        verify(mTopInsetProvider).addObserver(observerCaptor.capture());
        TopInsetProvider.Observer observer = observerCaptor.getValue();

        int topInset = 50;
        observer.onToEdgeChange(topInset, /* consumeTopInset= */ true, LayoutType.BROWSING);
        assertEquals(topInset, mToolbarLayout.getEdgeToEdgeTopPadding());
        assertEquals(topInset, mToolbarLayout.getPaddingTop());

        observer.onToEdgeChange(0, /* consumeTopInset= */ false, LayoutType.BROWSING);
        assertEquals(0, mToolbarLayout.getEdgeToEdgeTopPadding());
        assertEquals(0, mToolbarLayout.getPaddingTop());

        mController.destroy();
        verify(mTopInsetProvider).removeObserver(observer);
    }

    @Test
    public void testControlContainerHeightAdjustments() {
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        mIsFormFieldFocused.onNodeAttributeUpdated(true, false);
        mKeyboardVisibilityDelegate.setVisibilityForTests(true);
        assertControlsAtBottom();
        assertEquals(TOOLBAR_HEIGHT, mBottomControlsStacker.getTotalHeight());

        mControlContainerHeightSupplier.set(15);
        assertEquals(15, mBottomControlsStacker.getTotalHeight());
    }

    @Test
    public void testDestroy() {
        mController.destroy();
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        assertControlsAtTop();
    }

    @Test
    public void testMaybeForceBottomToolbarLayoutUpdateAndCapture() {
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.URL_1);
        mActivityTabSupplier.set(mTab);
        mController.onToEdgeChange(50, true, LayoutType.BROWSING);

        // Active tab is an NTP: skip layout update and capture.
        mController.maybeForceBottomToolbarLayoutUpdateAndCapture(/* isNtpShowing= */ true);
        verify(mControlContainer, never()).doSynchronousLayout(anyBoolean());

        // First transition to BOTTOM after top edge-to-edge padding was applied at TOP: clear the
        // top padding and recapture immediately without requiring a prior position change.
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        assertControlsAtBottom();
        verify(mControlContainer).doSynchronousLayout(true);

        // Once the top inset has been cleared, subsequent calls do not recapture.
        clearInvocations(mControlContainer);
        mController.maybeForceBottomToolbarLayoutUpdateAndCapture(/* isNtpShowing= */ false);
        verify(mControlContainer, never()).doSynchronousLayout(anyBoolean());
    }

    @Test
    public void testMaybeForceCapture_StaleControlContainerHeight() {
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        assertControlsAtBottom();
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.URL_1);
        mActivityTabSupplier.set(mTab);

        // 1. Toolbar + hairline is just the normal height, so there is nothing stale to fix.
        // Comparing against the toolbar alone would force a layout here on every transition.
        mControlContainerHeightSupplier.set(TOOLBAR_HEIGHT + mHairlineHeight);
        clearInvocations(mControlContainer);

        mController.maybeForceBottomToolbarLayoutUpdateAndCapture(/* isNtpShowing= */ false);

        verify(mControlContainer, never()).doSynchronousLayout(anyBoolean());

        // 2. The hub already removed the padding, so onToEdgeChange() reports no change, but
        // the container is still measured at the padded height.
        int topInset = 50;
        mControlContainerHeightSupplier.set(TOOLBAR_HEIGHT + mHairlineHeight + topInset);
        clearInvocations(mControlContainer);

        mController.maybeForceBottomToolbarLayoutUpdateAndCapture(/* isNtpShowing= */ false);

        // The bitmap still holds the padding, so it has to be recaptured along with the layout.
        verify(mControlContainer).doSynchronousLayout(true);

        // 3. The container was already laid out at its unpadded height at TOP while controls
        // were locked, leaving only the captured bitmap at the padded height.
        mControlContainerHeightSupplier.set(TOOLBAR_HEIGHT + mHairlineHeight);
        doReturn(TOOLBAR_HEIGHT + mHairlineHeight + topInset)
                .when(mControlContainer)
                .getToolbarCaptureHeight();
        clearInvocations(mControlContainer);

        mController.maybeForceBottomToolbarLayoutUpdateAndCapture(/* isNtpShowing= */ false);

        verify(mControlContainer).doSynchronousLayout(true);

        // 4. Once the capture height also matches the unpadded height, no recapture is needed.
        doReturn(TOOLBAR_HEIGHT + mHairlineHeight)
                .when(mControlContainer)
                .getToolbarCaptureHeight();
        clearInvocations(mControlContainer);

        mController.maybeForceBottomToolbarLayoutUpdateAndCapture(/* isNtpShowing= */ false);

        verify(mControlContainer, never()).doSynchronousLayout(anyBoolean());
    }

    @Test
    public void testTopInsetAcrossBottomTransitions() {
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.URL_1);
        mActivityTabSupplier.set(mTab);
        mIsNtpShowing.set(true);
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        assertControlsAtTop();

        int topInset = 50;
        mController.onToEdgeChange(topInset, /* consumeTopInset= */ true, LayoutType.BROWSING);
        assertEquals(topInset, mToolbarLayout.getEdgeToEdgeTopPadding());
        assertEquals(topInset, mToolbarLayout.getPaddingTop());

        // Leaving NTP (e.g. pending MVT load) moves toolbar to bottom and clears top padding.
        mIsNtpShowing.set(false);
        assertControlsAtBottom();
        assertEquals(0, mToolbarLayout.getPaddingTop());

        // Returning to customized NTP without another onToEdgeChange() restores top padding.
        mIsNtpShowing.set(true);
        assertControlsAtTop();
        assertEquals(topInset, mToolbarLayout.getPaddingTop());

        // Committing a regular page while at bottom clears the saved inset so returning to top
        // (e.g. focusing omnibox) does not re-apply NTP padding.
        mIsNtpShowing.set(false);
        assertControlsAtBottom();
        mController.onToEdgeChange(topInset, /* consumeTopInset= */ false, LayoutType.BROWSING);
        mIsOmniboxFocused.set(true);
        assertControlsAtTop();
        assertEquals(0, mToolbarLayout.getPaddingTop());
    }

    @Test
    public void testTopInsetDeferredWhileAtBottom() {
        when(mTab.getUrl()).thenReturn(JUnitTestGURLs.URL_1);
        mActivityTabSupplier.set(mTab);
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        assertControlsAtBottom();

        // Top inset updates while at the bottom are deferred until returning to the top.
        int topInset = 50;
        mController.onToEdgeChange(topInset, /* consumeTopInset= */ true, LayoutType.BROWSING);
        assertEquals(0, mToolbarLayout.getPaddingTop());

        mIsNtpShowing.set(true);
        assertControlsAtTop();
        assertEquals(topInset, mToolbarLayout.getPaddingTop());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_BOTTOM_SHEET + ":suppress_bottom_toolbar_while_open/true")
    public void testUpdateLayerVisibility_BottomSheetHalf() {
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        assertControlsAtBottom();

        ArgumentCaptor<BottomSheetObserver> observerCaptor =
                ArgumentCaptor.forClass(BottomSheetObserver.class);
        verify(mBottomSheetController).addObserver(observerCaptor.capture());
        BottomSheetObserver observer = observerCaptor.getValue();

        BottomSheetContent bottomSheetContent = mock(BottomSheetContent.class);
        when(bottomSheetContent.actsAsBrowserControls()).thenReturn(true);
        when(mBottomSheetController.getCurrentSheetContent()).thenReturn(bottomSheetContent);
        when(mBottomSheetController.getSheetState()).thenReturn(SheetState.HALF);

        observer.onSheetStateChanged(SheetState.HALF, StateChangeReason.NONE);

        BottomControlsLayer toolbarLayer =
                mBottomControlsStacker.getLayerForTesting(LayerType.BOTTOM_TOOLBAR);
        assertEquals(LayerVisibility.HIDDEN, toolbarLayer.getLayerVisibility());

        // Restore to HIDDEN
        when(mBottomSheetController.getSheetState()).thenReturn(SheetState.HIDDEN);
        observer.onSheetStateChanged(SheetState.HIDDEN, StateChangeReason.NONE);
        mBrowserControlsObserver.onBottomControlsHeightAnimationEnded();

        assertEquals(LayerVisibility.VISIBLE, toolbarLayer.getLayerVisibility());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_BOTTOM_SHEET + ":suppress_bottom_toolbar_while_open/true")
    public void testUpdateLayerVisibility_BottomSheetFull() {
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        assertControlsAtBottom();

        ArgumentCaptor<BottomSheetObserver> observerCaptor =
                ArgumentCaptor.forClass(BottomSheetObserver.class);
        verify(mBottomSheetController).addObserver(observerCaptor.capture());
        BottomSheetObserver observer = observerCaptor.getValue();

        BottomSheetContent bottomSheetContent = mock(BottomSheetContent.class);
        when(bottomSheetContent.actsAsBrowserControls()).thenReturn(true);
        when(mBottomSheetController.getCurrentSheetContent()).thenReturn(bottomSheetContent);
        when(mBottomSheetController.getSheetState()).thenReturn(SheetState.FULL);

        observer.onSheetStateChanged(SheetState.FULL, StateChangeReason.NONE);

        BottomControlsLayer toolbarLayer =
                mBottomControlsStacker.getLayerForTesting(LayerType.BOTTOM_TOOLBAR);
        assertEquals(LayerVisibility.HIDDEN, toolbarLayer.getLayerVisibility());
    }

    @Test
    public void testUpdateLayerVisibility_BottomSheetNotBrowserControls() {
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        assertControlsAtBottom();

        ArgumentCaptor<BottomSheetObserver> observerCaptor =
                ArgumentCaptor.forClass(BottomSheetObserver.class);
        verify(mBottomSheetController).addObserver(observerCaptor.capture());
        BottomSheetObserver observer = observerCaptor.getValue();

        BottomSheetContent bottomSheetContent = mock(BottomSheetContent.class);
        when(bottomSheetContent.actsAsBrowserControls()).thenReturn(false);
        when(mBottomSheetController.getCurrentSheetContent()).thenReturn(bottomSheetContent);
        when(mBottomSheetController.getSheetState()).thenReturn(SheetState.HALF);

        observer.onSheetStateChanged(SheetState.HALF, StateChangeReason.NONE);
        mBrowserControlsObserver.onBottomControlsHeightAnimationEnded();

        BottomControlsLayer toolbarLayer =
                mBottomControlsStacker.getLayerForTesting(LayerType.BOTTOM_TOOLBAR);
        assertEquals(LayerVisibility.VISIBLE, toolbarLayer.getLayerVisibility());
    }

    @Test
    public void testUpdateLayerVisibility_TopToolbar() {
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ true);
        assertControlsAtTop();

        ArgumentCaptor<BottomSheetObserver> observerCaptor =
                ArgumentCaptor.forClass(BottomSheetObserver.class);
        verify(mBottomSheetController).addObserver(observerCaptor.capture());
        BottomSheetObserver observer = observerCaptor.getValue();

        BottomSheetContent bottomSheetContent = mock(BottomSheetContent.class);
        when(bottomSheetContent.actsAsBrowserControls()).thenReturn(true);
        when(mBottomSheetController.getCurrentSheetContent()).thenReturn(bottomSheetContent);
        when(mBottomSheetController.getSheetState()).thenReturn(SheetState.HALF);

        observer.onSheetStateChanged(SheetState.HALF, StateChangeReason.NONE);

        BottomControlsLayer toolbarLayer =
                mBottomControlsStacker.getLayerForTesting(LayerType.BOTTOM_TOOLBAR);
        assertEquals(LayerVisibility.HIDDEN, toolbarLayer.getLayerVisibility());
    }

    @Test
    @Config(qualifiers = "sw400dp")
    public void testTopMarginFromTopControlsStacker() {
        int heightAboveToolbar = 24;
        when(mTopControlsStacker.getHeightFromLayerToTop(TopControlType.TOOLBAR))
                .thenReturn(heightAboveToolbar);

        // When controls are at bottom, topMargin should be 0.
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        assertControlsAtBottom();
        assertEquals(0, mControlContainerLayoutParams.topMargin);

        // When controls are at top, topMargin should match heightAboveToolbar.
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ true);
        assertControlsAtTop();
        assertEquals(heightAboveToolbar, mControlContainerLayoutParams.topMargin);
    }

    @Test
    public void testLayerVisibilityTransitions() {
        // Start at TOP.
        setUserToolbarAnchorPreference(true);
        assertControlsAtTop();

        BottomControlsLayer toolbarLayer =
                mBottomControlsStacker.getLayerForTesting(LayerType.BOTTOM_TOOLBAR);

        // Transition to BOTTOM.
        setUserToolbarAnchorPreference(false);

        // It should be in SHOWING state now.
        assertEquals(LayerVisibility.SHOWING, toolbarLayer.getLayerVisibility());

        // Trigger animation ended.
        mBrowserControlsObserver.onBottomControlsHeightAnimationEnded();

        // Should become VISIBLE.
        assertEquals(LayerVisibility.VISIBLE, toolbarLayer.getLayerVisibility());

        // Transition back to TOP.
        setUserToolbarAnchorPreference(true);

        // It should be in HIDING state now.
        assertEquals(LayerVisibility.HIDING, toolbarLayer.getLayerVisibility());

        // Trigger animation ended.
        mBrowserControlsObserver.onBottomControlsHeightAnimationEnded();

        // Should become HIDDEN.
        assertEquals(LayerVisibility.HIDDEN, toolbarLayer.getLayerVisibility());
    }

    @Test
    @Config(qualifiers = "sw400dp")
    public void testLayerVisibilityTransitions_Snap() {
        // Start at BOTTOM (pref is BOTTOM).
        setUserToolbarAnchorPreference(false);
        assertControlsAtBottom();
        mBrowserControlsObserver
                .onBottomControlsHeightAnimationEnded(); // Resolve initial SHOWING to VISIBLE

        BottomControlsLayer toolbarLayer =
                mBottomControlsStacker.getLayerForTesting(LayerType.BOTTOM_TOOLBAR);
        assertEquals(LayerVisibility.VISIBLE, toolbarLayer.getLayerVisibility());

        // Simulate Omnibox Focus -> Should SNAP to TOP.
        mIsOmniboxFocused.set(true);
        assertControlsAtTop();

        // It should be in HIDDEN state IMMEDIATELY, not HIDING.
        assertEquals(LayerVisibility.HIDDEN, toolbarLayer.getLayerVisibility());

        // Simulate Omnibox Unfocus -> Should SNAP to BOTTOM.
        mIsOmniboxFocused.set(false);
        assertControlsAtBottom();

        // It should be in VISIBLE state IMMEDIATELY, not SHOWING.
        assertEquals(LayerVisibility.VISIBLE, toolbarLayer.getLayerVisibility());
    }

    private void assertControlsAtBottom() {
        assertEquals(ControlsPosition.BOTTOM, mBrowserControlsSizer.getControlsPosition());
        assertEquals(0, mBrowserControlsSizer.getTopControlsHeight());
        assertEquals(TOOLBAR_HEIGHT, mBrowserControlsSizer.getBottomControlsHeight());
        assertEquals(Gravity.TOP, mHairlineLayoutParams.anchorGravity);
        assertEquals(Gravity.TOP, mHairlineLayoutParams.gravity);
        assertEquals(Gravity.START | Gravity.BOTTOM, mControlContainerLayoutParams.gravity);
        assertEquals(1, mToolbarLayoutParams.topMargin);
        assertEquals(Gravity.BOTTOM, mProgressBarLayoutParams.gravity);
        assertEquals(Gravity.NO_GRAVITY, mProgressBarLayoutParams.anchorGravity);
        assertEquals(View.NO_ID, mProgressBarLayoutParams.getAnchorId());
    }

    private void assertControlsAtTop() {
        assertEquals(ControlsPosition.TOP, mBrowserControlsSizer.getControlsPosition());
        assertEquals(TOOLBAR_HEIGHT, mBrowserControlsSizer.getTopControlsHeight());
        assertEquals(0, mBrowserControlsSizer.getBottomControlsHeight());
        assertEquals(Gravity.BOTTOM, mHairlineLayoutParams.anchorGravity);
        assertEquals(Gravity.BOTTOM, mHairlineLayoutParams.gravity);
        assertEquals(Gravity.START | Gravity.TOP, mControlContainerLayoutParams.gravity);
        assertEquals(1, mToolbarLayoutParams.bottomMargin);
        // In production the progress bar's TOP anchor/gravity is applied reactively via
        // TopControlsStacker -> ToolbarProgressBarLayer, which invokes
        // mController::updateProgressBarAnchor. That wiring isn't present in this controller-only
        // unit test, so emulate the reactive trigger here. When the parent is mid-layout the update
        // is posted rather than applied synchronously, so flush the looper before asserting.
        mController.updateProgressBarAnchor();
        RobolectricUtil.runAllBackgroundAndUi();
        boolean animatedProgressBarEnabled =
                ChromeFeatures.AndroidAnimatedProgressBarInBrowser.isEnabled()
                        && ChromeFeatureList.sAndroidApb144Patch4.isEnabled();
        assertEquals(
                animatedProgressBarEnabled ? Gravity.BOTTOM : Gravity.CENTER,
                mProgressBarLayoutParams.gravity);
        assertEquals(Gravity.BOTTOM, mProgressBarLayoutParams.anchorGravity);
        assertEquals(CONTROL_CONTAINER_ID, mProgressBarLayoutParams.getAnchorId());
    }

    @Test
    public void testCalculateStateTransition_hidden_snaps() {
        assertEquals(
                StateTransition.SNAP_TO_BOTTOM,
                ToolbarPositionController.calculateStateTransition(
                        /* prefStateChanged= */ true,
                        /* ntpShowing= */ false,
                        /* tabSwitcherShowing= */ false,
                        /* isOmniboxFocused= */ false,
                        /* isFindInPageShowing= */ false,
                        /* isPictureInPictureShowing= */ false,
                        /* isFormFieldFocusedWithKeyboardVisible= */ false,
                        /* isBrowserControlsHidden= */ true,
                        /* doesUserPreferTopToolbar= */ false,
                        /* currentPosition= */ ControlsPosition.TOP));

        assertEquals(
                StateTransition.SNAP_TO_TOP,
                ToolbarPositionController.calculateStateTransition(
                        /* prefStateChanged= */ true,
                        /* ntpShowing= */ false,
                        /* tabSwitcherShowing= */ false,
                        /* isOmniboxFocused= */ false,
                        /* isFindInPageShowing= */ false,
                        /* isPictureInPictureShowing= */ false,
                        /* isFormFieldFocusedWithKeyboardVisible= */ false,
                        /* isBrowserControlsHidden= */ true,
                        /* doesUserPreferTopToolbar= */ true,
                        /* currentPosition= */ ControlsPosition.BOTTOM));
    }

    // The anchor priority ladder now lives in ToolbarManager; this controller simply applies the
    // resolved anchor Id provided by the supplier.
    @Test
    @Config(qualifiers = "sw400dp")
    public void testUpdateProgressBarAnchor_usesSuppliedAnchorId() {
        mTopAnchorViewId = 789;

        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        assertControlsAtBottom();

        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ true);
        // Emulate the reactive stacker-driven anchor update (see assertControlsAtTop()).
        mController.updateProgressBarAnchor();
        assertEquals(789, mProgressBarLayoutParams.getAnchorId());
    }

    @Test
    public void testAnimatedPositionChange_observerHeightChangeFoldedIntoControlsPosition() {
        List<Integer> heightsSeenByObserver = addPositionDependentBottomLayer();

        // Animate to bottom: the observer's resize must not be pushed on its own, which would
        // interrupt the animation, but must be included in setControlsPosition().
        mBottomHeightChangeCount = 0;
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        assertEquals(1, mBottomHeightChangeCount);
        assertEquals(List.of(BAR_HEIGHT), heightsSeenByObserver);
        assertEquals(ControlsPosition.BOTTOM, mBrowserControlsSizer.getControlsPosition());
        assertEquals(
                TOOLBAR_HEIGHT + BAR_HEIGHT_WITH_BOTTOM_TOOLBAR,
                mBrowserControlsSizer.getBottomControlsHeight());

        // Animate to top.
        mBottomHeightChangeCount = 0;
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ true);
        assertEquals(1, mBottomHeightChangeCount);
        assertEquals(
                List.of(BAR_HEIGHT, TOOLBAR_HEIGHT + BAR_HEIGHT_WITH_BOTTOM_TOOLBAR),
                heightsSeenByObserver);
        assertEquals(ControlsPosition.TOP, mBrowserControlsSizer.getControlsPosition());
        assertEquals(BAR_HEIGHT, mBrowserControlsSizer.getBottomControlsHeight());
    }

    @Test
    public void testSnapPositionChange_observerHeightChangeNotDeferred() {
        mIsNtpShowing.set(true);
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);
        List<Integer> heightsSeenByObserver = addPositionDependentBottomLayer();

        // Snap to bottom: non-animated transitions keep pushing observer resizes immediately.
        mIsNtpShowing.set(false);
        assertEquals(List.of(BAR_HEIGHT_WITH_BOTTOM_TOOLBAR), heightsSeenByObserver);
        assertEquals(ControlsPosition.BOTTOM, mBrowserControlsSizer.getControlsPosition());
        assertEquals(
                TOOLBAR_HEIGHT + BAR_HEIGHT_WITH_BOTTOM_TOOLBAR,
                mBrowserControlsSizer.getBottomControlsHeight());
    }

    /**
     * Adds a bottom layer that, like the bottom bar, shrinks synchronously when the toolbar moves
     * to the bottom. Returns the bottom controls heights the sizer had right after each resize.
     */
    private List<Integer> addPositionDependentBottomLayer() {
        AtomicInteger layerHeight = new AtomicInteger(BAR_HEIGHT);
        mBottomControlsStacker.addLayer(
                new BottomControlsLayer() {
                    @Override
                    public int getType() {
                        return LayerType.BOTTOM_APP_BAR;
                    }

                    @Override
                    public int getScrollBehavior() {
                        return LayerScrollBehavior.DEFAULT_SCROLL_OFF;
                    }

                    @Override
                    public int getHeight() {
                        return layerHeight.get();
                    }

                    @Override
                    public int getLayerVisibility() {
                        return LayerVisibility.VISIBLE;
                    }
                });
        mBottomControlsStacker.requestLayerUpdate(false);
        assertEquals(BAR_HEIGHT, mBrowserControlsSizer.getBottomControlsHeight());

        List<Integer> heightsSeenByObserver = new ArrayList<>();
        mToolbarPosition.addSyncObserver(
                position -> {
                    layerHeight.set(
                            position == ControlsPosition.BOTTOM
                                    ? BAR_HEIGHT_WITH_BOTTOM_TOOLBAR
                                    : BAR_HEIGHT);
                    mBottomControlsStacker.requestLayerUpdate(false);
                    heightsSeenByObserver.add(mBrowserControlsSizer.getBottomControlsHeight());
                });
        return heightsSeenByObserver;
    }

    @Test
    @Config(qualifiers = "sw400dp")
    public void testPositionChange_syncsTopControlsStackerWithNonScrollableTopScalp() {
        int scalpHeight = 24;
        // Seed pre-switch topControlsMinHeight to 0 (stale relative to scalpHeight) to verify
        // setControlsPosition() propagates newTopMinHeight from mTopControlsStacker.
        mBrowserControlsSizer.setControlsPosition(
                ControlsPosition.TOP,
                TOOLBAR_HEIGHT + scalpHeight,
                /* newTopControlsMinHeight= */ 0,
                0,
                0,
                0,
                0);
        AtomicInteger expectedPreSwitchPosition = new AtomicInteger(ControlsPosition.TOP);
        AtomicInteger syncedPosition = new AtomicInteger(-1);
        stubTwoPhaseTopScalpStacker(
                scalpHeight, scalpHeight, expectedPreSwitchPosition, syncedPosition);

        // Non-animated switch to BOTTOM (via Settings) from resting offset (0).
        AddressBarPreference.setToolbarPositionAndSource(ToolbarPositionAndSource.BOTTOM_SETTINGS);
        RobolectricUtil.runAllBackgroundAndUi();

        InOrder inOrder = inOrder(mTopControlsStacker);
        inOrder.verify(mTopControlsStacker).updateLayerVisibilitiesAndSizes();
        inOrder.verify(mTopControlsStacker).getVisibleTopControlsTotalHeight();
        inOrder.verify(mTopControlsStacker).getVisibleTopControlsMinHeight();
        inOrder.verify(mTopControlsStacker).requestLayerUpdateSync(false);
        assertEquals(ControlsPosition.BOTTOM, mBrowserControlsSizer.getControlsPosition());
        assertEquals(scalpHeight, mBrowserControlsSizer.getTopControlsHeight());
        assertEquals(scalpHeight, mBrowserControlsSizer.getTopControlsMinHeight());
        assertEquals(0, mBrowserControlsSizer.getTopControlOffset());

        // Animated switch back to TOP (via long press) starts at -TOOLBAR_HEIGHT.
        expectedPreSwitchPosition.set(ControlsPosition.BOTTOM);
        syncedPosition.set(-1);
        clearInvocations(mTopControlsStacker);
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ true);

        inOrder = inOrder(mTopControlsStacker);
        inOrder.verify(mTopControlsStacker).updateLayerVisibilitiesAndSizes();
        inOrder.verify(mTopControlsStacker).getVisibleTopControlsTotalHeight();
        inOrder.verify(mTopControlsStacker).getVisibleTopControlsMinHeight();
        inOrder.verify(mTopControlsStacker).requestLayerUpdateSync(false);
        assertEquals(ControlsPosition.TOP, mBrowserControlsSizer.getControlsPosition());
        assertEquals(TOOLBAR_HEIGHT + scalpHeight, mBrowserControlsSizer.getTopControlsHeight());
        assertEquals(scalpHeight, mBrowserControlsSizer.getTopControlsMinHeight());
        assertEquals(-TOOLBAR_HEIGHT, mBrowserControlsSizer.getTopControlOffset());

        // Non-animated switch to BOTTOM and back to TOP (via Settings) keeps resting offset (0).
        mBrowserControlsSizer.setControlsPosition(
                ControlsPosition.TOP, TOOLBAR_HEIGHT + scalpHeight, scalpHeight, 0, 0, 0, 0);
        expectedPreSwitchPosition.set(ControlsPosition.TOP);
        syncedPosition.set(-1);
        AddressBarPreference.setToolbarPositionAndSource(ToolbarPositionAndSource.BOTTOM_SETTINGS);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(ControlsPosition.BOTTOM, mBrowserControlsSizer.getControlsPosition());
        assertEquals(scalpHeight, mBrowserControlsSizer.getTopControlsHeight());
        assertEquals(scalpHeight, mBrowserControlsSizer.getTopControlsMinHeight());
        assertEquals(0, mBrowserControlsSizer.getTopControlOffset());

        expectedPreSwitchPosition.set(ControlsPosition.BOTTOM);
        syncedPosition.set(-1);
        clearInvocations(mTopControlsStacker);
        AddressBarPreference.setToolbarPositionAndSource(ToolbarPositionAndSource.TOP_SETTINGS);
        RobolectricUtil.runAllBackgroundAndUi();

        inOrder = inOrder(mTopControlsStacker);
        inOrder.verify(mTopControlsStacker).updateLayerVisibilitiesAndSizes();
        inOrder.verify(mTopControlsStacker).getVisibleTopControlsTotalHeight();
        inOrder.verify(mTopControlsStacker).getVisibleTopControlsMinHeight();
        inOrder.verify(mTopControlsStacker).requestLayerUpdateSync(false);
        assertEquals(ControlsPosition.TOP, mBrowserControlsSizer.getControlsPosition());
        assertEquals(TOOLBAR_HEIGHT + scalpHeight, mBrowserControlsSizer.getTopControlsHeight());
        assertEquals(scalpHeight, mBrowserControlsSizer.getTopControlsMinHeight());
        assertEquals(0, mBrowserControlsSizer.getTopControlOffset());
    }

    @Test
    @Config(qualifiers = "sw400dp")
    public void testPositionChange_syncsTopControlsStackerWithScrollableTopScalp() {
        int scalpHeight = 24;
        mBrowserControlsSizer.setControlsPosition(
                ControlsPosition.TOP, TOOLBAR_HEIGHT + scalpHeight, 0, 0, 0, 0, 0);
        AtomicInteger expectedPreSwitchPosition = new AtomicInteger(ControlsPosition.TOP);
        AtomicInteger syncedPosition = new AtomicInteger(-1);
        stubTwoPhaseTopScalpStacker(
                scalpHeight, /* minHeight= */ 0, expectedPreSwitchPosition, syncedPosition);

        // Animated switch to BOTTOM (via long press) starting from visible top offset (0).
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ false);

        InOrder inOrder = inOrder(mTopControlsStacker);
        inOrder.verify(mTopControlsStacker).updateLayerVisibilitiesAndSizes();
        inOrder.verify(mTopControlsStacker).getVisibleTopControlsTotalHeight();
        inOrder.verify(mTopControlsStacker).getVisibleTopControlsMinHeight();
        inOrder.verify(mTopControlsStacker).requestLayerUpdateSync(false);
        assertEquals(ControlsPosition.BOTTOM, mBrowserControlsSizer.getControlsPosition());
        assertEquals(scalpHeight, mBrowserControlsSizer.getTopControlsHeight());
        assertEquals(0, mBrowserControlsSizer.getTopControlsMinHeight());
        assertEquals(0, mBrowserControlsSizer.getTopControlOffset());
        assertEquals(TOOLBAR_HEIGHT, mBrowserControlsSizer.getBottomControlOffset());

        // Animated switch back to TOP (via long press) starts at -TOOLBAR_HEIGHT.
        mBrowserControlsSizer.setControlsPosition(
                ControlsPosition.BOTTOM, scalpHeight, 0, 0, TOOLBAR_HEIGHT, 0, 0);
        expectedPreSwitchPosition.set(ControlsPosition.BOTTOM);
        syncedPosition.set(-1);
        clearInvocations(mTopControlsStacker);
        setUserToolbarAnchorPreference(/* showToolbarOnTop= */ true);

        inOrder = inOrder(mTopControlsStacker);
        inOrder.verify(mTopControlsStacker).updateLayerVisibilitiesAndSizes();
        inOrder.verify(mTopControlsStacker).getVisibleTopControlsTotalHeight();
        inOrder.verify(mTopControlsStacker).getVisibleTopControlsMinHeight();
        inOrder.verify(mTopControlsStacker).requestLayerUpdateSync(false);
        assertEquals(ControlsPosition.TOP, mBrowserControlsSizer.getControlsPosition());
        assertEquals(TOOLBAR_HEIGHT + scalpHeight, mBrowserControlsSizer.getTopControlsHeight());
        assertEquals(0, mBrowserControlsSizer.getTopControlsMinHeight());
        assertEquals(-TOOLBAR_HEIGHT, mBrowserControlsSizer.getTopControlOffset());
    }

    private void stubTwoPhaseTopScalpStacker(
            int scalpHeight,
            int minHeight,
            AtomicInteger expectedPreSwitchPosition,
            AtomicInteger syncedPosition) {
        doAnswer(
                        inv -> {
                            assertEquals(
                                    expectedPreSwitchPosition.get(),
                                    mBrowserControlsSizer.getControlsPosition());
                            syncedPosition.set(mToolbarPosition.get());
                            return null;
                        })
                .when(mTopControlsStacker)
                .updateLayerVisibilitiesAndSizes();
        when(mTopControlsStacker.getVisibleTopControlsTotalHeight())
                .thenAnswer(
                        inv -> {
                            int pos = syncedPosition.get();
                            assertTrue(pos != -1);
                            return pos == ControlsPosition.TOP
                                    ? TOOLBAR_HEIGHT + scalpHeight
                                    : scalpHeight;
                        });
        when(mTopControlsStacker.getVisibleTopControlsMinHeight()).thenReturn(minHeight);
        doAnswer(
                        inv -> {
                            int pos = syncedPosition.get();
                            int expectedHeight =
                                    pos == ControlsPosition.TOP
                                            ? TOOLBAR_HEIGHT + scalpHeight
                                            : scalpHeight;
                            assertEquals(pos, mBrowserControlsSizer.getControlsPosition());
                            assertEquals(
                                    expectedHeight, mBrowserControlsSizer.getTopControlsHeight());
                            assertEquals(
                                    minHeight, mBrowserControlsSizer.getTopControlsMinHeight());
                            return null;
                        })
                .when(mTopControlsStacker)
                .requestLayerUpdateSync(false);
    }
}
