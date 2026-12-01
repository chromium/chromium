// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.overlays.strip;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutUtils.getDimensionDp;

import android.animation.Animator;
import android.animation.AnimatorListenerAdapter;
import android.animation.AnimatorSet;
import android.app.Activity;
import android.content.res.Resources;
import android.graphics.Rect;
import android.view.MotionEvent;
import android.view.View;

import androidx.annotation.ColorInt;

import org.jni_zero.JniPtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.CallbackUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.MathUtils;
import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.compositor.LayerTitleCache;
import org.chromium.chrome.browser.compositor.layouts.LayoutRenderHost;
import org.chromium.chrome.browser.compositor.layouts.LayoutUpdateHost;
import org.chromium.chrome.browser.compositor.layouts.components.TintedCompositorButton;
import org.chromium.chrome.browser.compositor.layouts.components.TintedCompositorTextButton;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutTrailingButtonsCoordinator.StripLayoutTrailingButtonsObserver;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicActivityIcon;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.glic.GlicKeyedService;
import org.chromium.chrome.browser.glic.GlicKeyedService.GlicInvocationSource;
import org.chromium.chrome.browser.glic.GlicKeyedServiceFactory;
import org.chromium.chrome.browser.glic.GlicNudgeActivity;
import org.chromium.chrome.browser.glic.GlicPrefNames;
import org.chromium.chrome.browser.glic.GlicUtils;
import org.chromium.chrome.browser.glic.SecondaryAction;
import org.chromium.chrome.browser.glic.SecondaryIcon;
import org.chromium.chrome.browser.glic.toolbar_button.GlicActivityRowData;
import org.chromium.chrome.browser.glic.toolbar_button.GlicButtonDelegate;
import org.chromium.chrome.browser.glic.toolbar_button.GlicSplitButtonDelegate;
import org.chromium.chrome.browser.glic.toolbar_button.GlicSplitButtonDelegateBridge;
import org.chromium.chrome.browser.glic.toolbar_button.GlicSplitButtonDelegateBridgeJni;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.layouts.animation.CompositorAnimationHandler;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTask;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTaskFeature;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTaskFeature.InitInfo;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTaskTracker;
import org.chromium.chrome.browser.ui.browser_window.NativeBrowserWindowInterface;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiId;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiShowability;
import org.chromium.chrome.browser.ui.side_ui.SideUiObserver;
import org.chromium.chrome.browser.ui.side_ui.SideUiStateProvider;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.prefs.PrefChangeRegistrarJni;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.user_prefs.UserPrefsJni;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.base.LocalizationUtils;

import java.lang.ref.WeakReference;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.Set;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.function.Supplier;

@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures({ChromeFeatureList.GLIC, ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL})
public class StripLayoutTrailingButtonsCoordinatorTest {
    private static final float DEFAULT_AVAILABLE_SPACE_DP = 1000f;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private LayoutUpdateHost mUpdateHost;
    @Mock private LayoutRenderHost mRenderHost;
    @Mock private LayerTitleCache mLayerTitleCache;
    @Mock private GlicKeyedService mGlicKeyedService;
    @Mock private GlicButtonDelegate mGlicClickHandler;
    @Mock private ActivityWindowAndroid mWindowAndroid;
    @Mock private Profile mProfile;
    @Mock private UserPrefs.Natives mUserPrefsJniMock;
    @Mock private PrefChangeRegistrar.Natives mPrefChangeRegistrarJniMock;
    @Mock private PrefService mPrefService;
    @Mock private StripLayoutTrailingButtonsObserver mObserver;
    @Mock private ChromeAndroidTaskTracker mTaskTracker;
    @Mock private ChromeAndroidTask mTask;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabModel mIncognitoTabModel;
    @Mock private GlicSplitButtonDelegateBridge.Natives mGlicSplitButtonDelegateBridgeJniMock;
    @Mock private SideUiStateProvider mSideUiStateProvider;
    @Mock private Callback<Boolean> mGlicPanelStateObserver;
    @Mock private JniPtr<NativeBrowserWindowInterface> mBrowserWindow;

    @Captor private ArgumentCaptor<List<Animator>> mAnimatorsListCaptor;

    private final OneshotSupplierImpl<SideUiStateProvider> mSideUiStateProviderSupplier =
            new OneshotSupplierImpl<>();
    private final long mBwiPtr = 123L;

    private Activity mActivity;
    private View mToolbarContainerView;
    private StripLayoutTrailingButtonsCoordinator mCoordinator;
    private TintedCompositorButton mModelSelectorButton;
    private TintedCompositorTextButton mGlicButton;
    private TintedCompositorButton mGlicDismissButton;
    private TintedCompositorTextButton mGlicActorButton;
    private boolean mIsIncognito;
    private boolean mGlicIphShowing;
    private float mAvailableSpaceDp = DEFAULT_AVAILABLE_SPACE_DP;

    @Before
    public void setUp() {
        GlicEnabling.setEnabledForTesting(ChromeFeatureList.isEnabled(ChromeFeatureList.GLIC));
        GlicUtils.setIsSidePanelFormFactorForTesting(true);
        GlicSplitButtonDelegateBridgeJni.setInstanceForTesting(
                mGlicSplitButtonDelegateBridgeJniMock);
        when(mGlicSplitButtonDelegateBridgeJniMock.create(any(), any())).thenReturn(1L);
        CompositorAnimationHandler.setTestingMode(true);
        when(mUpdateHost.getAnimationHandler())
                .thenReturn(new CompositorAnimationHandler(CallbackUtils.emptyRunnable()));

        PrefChangeRegistrarJni.setInstanceForTesting(mPrefChangeRegistrarJniMock);
        when(mPrefChangeRegistrarJniMock.init(any(), any())).thenReturn(1L);

        UserPrefsJni.setInstanceForTesting(mUserPrefsJniMock);
        when(mUserPrefsJniMock.get(mProfile)).thenReturn(mPrefService);
        when(mPrefService.getBoolean(GlicPrefNames.GLIC_PINNED_TO_TABSTRIP)).thenReturn(true);

        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);

        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));
        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(new UnownedUserDataHost());
        mToolbarContainerView = new View(mActivity);
        when(mTaskTracker.get(anyInt())).thenReturn(mTask);
        when(mTask.getNativeBrowserWindowPtr(any(), any())).thenReturn(mBwiPtr);
        doAnswer(
                        invocation -> {
                            Supplier<ChromeAndroidTaskFeature> factory = invocation.getArgument(1);
                            ChromeAndroidTaskFeature feature = factory.get();
                            InitInfo info =
                                    new InitInfo(
                                            mBwiPtr,
                                            mBrowserWindow,
                                            /* isVisible= */ true,
                                            new Rect(),
                                            new Rect(),
                                            /* displayId= */ 0);
                            feature.onAddedToTask(info);
                            return null;
                        })
                .when(mTask)
                .addFeature(any(), any());
        when(mTabModelSelector.getModel(true)).thenReturn(mIncognitoTabModel);
        when(mIncognitoTabModel.getCount()).thenReturn(0);
        when(mSideUiStateProvider.canShowSideUi(SideUiId.SIDE_PANEL)).thenReturn(true);
        mSideUiStateProviderSupplier.set(mSideUiStateProvider);

        when(mLayerTitleCache.getUpdatedGlicButtonText(any(), anyBoolean(), anyBoolean()))
                .thenReturn(123);
        when(mLayerTitleCache.getButtonTextWidth(any())).thenReturn(100);

        initializeCoordinator();
    }

    private void initializeCoordinator() {
        if (mCoordinator != null) {
            mCoordinator.destroy();
        }
        mAvailableSpaceDp = DEFAULT_AVAILABLE_SPACE_DP;
        mCoordinator =
                new StripLayoutTrailingButtonsCoordinator(
                        mActivity,
                        mUpdateHost,
                        mRenderHost,
                        mWindowAndroid,
                        /* density= */ 1.0f,
                        mToolbarContainerView,
                        /* isInMultiWindowMode= */ false,
                        /* isTopResumedActivity= */ false,
                        mTaskTracker,
                        mIsIncognito,
                        () -> mTabModelSelector,
                        mSideUiStateProviderSupplier,
                        () -> mAvailableSpaceDp,
                        () -> 100f,
                        () -> {},
                        (isFocused, view) -> {},
                        mGlicClickHandler,
                        (isFocused, view) -> {},
                        () -> mGlicIphShowing,
                        mGlicPanelStateObserver,
                        mObserver);
        ShadowLooper.idleMainLooper();
        mCoordinator.onProfileAvailable(mProfile);
        mCoordinator.setLayerTitleCache(mLayerTitleCache);
        onSizeChanged(DEFAULT_AVAILABLE_SPACE_DP);
        mGlicButton = mCoordinator.getGlicButton();
        mGlicDismissButton = mGlicButton != null ? mGlicButton.getDismissButton() : null;
        mGlicActorButton = mCoordinator.getGlicActorButton();
        mModelSelectorButton = mCoordinator.getModelSelectorButton();
    }

    private void onSizeChanged(float width) {
        mAvailableSpaceDp = width;
        if (mCoordinator != null) {
            mCoordinator.onSizeChanged(width, 0f, 0f, 0f);
        }
    }

    @After
    public void tearDown() {
        DeviceInfo.resetIsDesktopForTesting();
        CompositorAnimationHandler.setTestingMode(false);
        if (mCoordinator != null) {
            mCoordinator.destroy();
        }
        DeviceInfo.resetIsDesktopForTesting();
    }

    // =========================================================================================
    // Model Selector Button (MSB) Unit Tests
    // =========================================================================================

    @Test
    public void testModelSelectorButton_VisibilityWhenIncognitoTabsExist() {
        when(mIncognitoTabModel.getCount()).thenReturn(1);
        assertTrue(
                "MSB should be visible when incognito tabs exist",
                mCoordinator.shouldModelSelectorButtonBeVisible());
        mCoordinator.updateTrailingButtons();
        assertTrue("MSB view should be visible", mModelSelectorButton.isVisible());
    }

    @Test
    public void testModelSelectorButton_VisibilityWhenNoIncognitoTabs() {
        when(mIncognitoTabModel.getCount()).thenReturn(0);
        assertFalse(
                "MSB should not be visible when no incognito tabs exist",
                mCoordinator.shouldModelSelectorButtonBeVisible());
        mCoordinator.updateTrailingButtons();
        assertFalse("MSB view should be hidden", mModelSelectorButton.isVisible());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testModelSelectorButton_NotCreatedWhenIncognitoAsWindowEnabled() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        initializeCoordinator();
        assertNull(
                "Model selector button should not be created when Incognito as window is enabled",
                mModelSelectorButton);
        assertFalse(
                "MSB should not be visible when Incognito as window is enabled",
                mCoordinator.shouldModelSelectorButtonBeVisible());
    }

    @Test
    public void testModelSelectorButtonDrawX() {
        // Set model selector button position.
        mCoordinator.setGlicButtonVisible(false);
        showModelSelectorButton();

        // Verify model selector button x-position.
        // width(1000) - endPadding(8) - width(32) = 960
        assertEquals(
                "Model selector button x-position is not as expected",
                960.f,
                mModelSelectorButton.getDrawX(),
                0.0);
    }

    @Test
    public void testModelSelectorButtonDrawX_Rtl() {
        // Set model selector button position.
        LocalizationUtils.setRtlForTesting(true);
        mCoordinator.setGlicButtonVisible(false);
        showModelSelectorButton();

        // Verify model selector button x-position.
        // leftPadding(0) + endPadding(8) = 8
        assertEquals(
                "Model selector button x-position is not as expected",
                8.f, // BUTTON_END_PADDING
                mModelSelectorButton.getDrawX(),
                0.0);
    }

    @Test
    public void testModelSelectorButtonDrawY() {
        // Set model selector button position.
        showModelSelectorButton();

        // Verify model selector button y-position.
        assertEquals(
                "Model selector button y-position is not as expected",
                3.f,
                mModelSelectorButton.getDrawY(),
                0.0);
    }

    @Test
    public void testModelSelectorButtonHoverHighlightProperties() {
        // Set model selector button position.
        showModelSelectorButton();

        // Verify model selector button background resource id.
        assertEquals(
                "Model selector button background resource id is not as expected",
                R.drawable.bg_circle_tab_strip_button,
                mModelSelectorButton.getBackgroundResourceId());

        TintedCompositorButton msb = mModelSelectorButton;

        // Verify model selector button hover highlight default tint.
        msb.setHovered(true);
        @ColorInt
        int hoverBackgroundDefaultColor =
                mActivity.getColor(R.color.tab_strip_button_bg_hover_tint);
        assertEquals(
                "Model selector button hover highlight default tint is not as expected",
                hoverBackgroundDefaultColor,
                msb.getBackgroundTint());

        // Verify model selector button hover highlight pressed tint.
        msb.setHovered(false);
        msb.setPressed(true, true);
        @ColorInt
        int hoverBackgroundPressedColor =
                mActivity.getColor(R.color.tab_strip_button_bg_peripheral_pressed_tint);
        assertEquals(
                "Model selector button hover highlight pressed tint is not as expected",
                hoverBackgroundPressedColor,
                msb.getBackgroundTint());

        // Verify incognito properties.
        mCoordinator.onTabModelSwitched(/* incognito= */ true);

        // Verify model selector button incognito hover highlight default tint.
        msb.setPressed(false);
        msb.setHovered(true);
        @ColorInt
        int hoverBackgroundDefaultIncognitoColor =
                mActivity.getColor(R.color.tab_strip_button_bg_incognito_hover_tint);
        assertEquals(
                "Model selector button incognito hover highlight default tint is not as expected",
                hoverBackgroundDefaultIncognitoColor,
                msb.getBackgroundTint());

        // Verify model selector button incognito hover highlight pressed tint.
        msb.setHovered(false);
        msb.setPressed(true, true);
        @ColorInt
        int hoverBackgroundPressedIncognitoColor =
                mActivity.getColor(R.color.tab_strip_button_bg_incognito_peripheral_pressed_tint);
        assertEquals(
                "Model selector button incognito hover highlight pressed tint is not as expected",
                hoverBackgroundPressedIncognitoColor,
                msb.getBackgroundTint());
    }

    @Test
    public void testModelSelectorButtonHoverEnter() {
        showModelSelectorButton();

        int x = (int) mModelSelectorButton.getDrawX();
        // Hover enters. Mouse position within MSB range(32dp width + 12dp click slop).
        mCoordinator.onHoverEvent(x + 1, 0);
        assertTrue("Model selector button should be hovered", mModelSelectorButton.isHovered());

        // Verify model selector button is NOT hovered when mouse is not on the button.
        // Mouse position out of MSB range(32dp width + 12dp click slop).
        mCoordinator.onHoverEvent(x + 45, 0);
        assertFalse(
                "Model selector button should NOT be hovered", mModelSelectorButton.isHovered());
    }

    @Test
    public void testModelSelectorButtonHoverOnDown() {
        showModelSelectorButton();

        // Verify model selector button is in pressed state when click is from mouse.
        mCoordinator.onDown(mModelSelectorButton.getDrawX() + 1, 0, 1);
        assertTrue(
                "Model selector button should be pressed from mouse",
                mModelSelectorButton.isPressedFromMouse());
    }

    // =========================================================================================
    // Glic Primary Button Unit Tests
    // =========================================================================================

    @Test
    public void testGlicButtonDrawX_Ltr() {
        assertNotNull("Glic button should be created.", mGlicButton);
        showGlicButton();

        // Verify Glic button x-position.
        // width(1000) - endSlop(6) - width(42) = 952
        assertEquals(
                "Glic button LTR x-position is not as expected",
                952.f,
                mGlicButton.getDrawX(),
                0.0);
    }

    @Test
    public void testGlicButtonDrawX_Rtl() {
        assertNotNull("Glic button should be created.", mGlicButton);
        LocalizationUtils.setRtlForTesting(true);
        showGlicButton();

        // Verify Glic button x-position.
        // leftPadding(0) + endSlop(6) = 6
        assertEquals(
                "Glic button RTL x-position is not as expected",
                6.f, // GLIC_BUTTON_END_SLOP
                mGlicButton.getDrawX(),
                0.0);
    }

    @Test
    public void testGlicButtonDrawY() {
        assertNotNull("Glic button should be created.", mGlicButton);
        showGlicButton();

        // Verify Glic button y-position.
        assertEquals("Glic button y-position is not as expected", 3.f, mGlicButton.getDrawY(), 0.0);
    }

    @Test
    public void testGlicButtonHoverHighlightProperties() {
        assertNotNull("Glic button should be created.", mGlicButton);
        assertEquals(
                "Glic button background resource id is not as expected",
                Resources.ID_NULL,
                mGlicButton.getBackgroundResourceId());

        // Standard hover default tint.
        mGlicButton.setHovered(true);
        @ColorInt
        int hoverDefaultColor = mActivity.getColor(R.color.tab_strip_glic_button_bg_hover_tint);
        assertEquals(
                "Glic button hover default tint is not as expected",
                hoverDefaultColor,
                mGlicButton.getBackgroundTint());

        // Standard hover pressed tint.
        mGlicButton.setHovered(false);
        mGlicButton.setPressed(true, true);
        @ColorInt
        int pressedColor = mActivity.getColor(R.color.tab_strip_glic_button_bg_pressed_tint);
        assertEquals(
                "Glic button hover pressed tint is not as expected",
                pressedColor,
                mGlicButton.getBackgroundTint());

        // Switch to incognito mode.
        mCoordinator.onTabModelSwitched(/* incognito= */ true);

        mGlicButton.setPressed(false);
        mGlicButton.setHovered(true);
        @ColorInt
        int incognitoHoverColor =
                mActivity
                        .getColorStateList(R.color.tab_strip_glic_button_bg_incognito_tint_list)
                        .getDefaultColor();
        assertEquals(
                "Glic button incognito hover default tint is not as expected",
                incognitoHoverColor,
                mGlicButton.getBackgroundTint());

        mGlicButton.setHovered(false);
        mGlicButton.setPressed(true, true);
        assertEquals(
                "Glic button incognito pressed tint is not as expected",
                incognitoHoverColor,
                mGlicButton.getBackgroundTint());
    }

    @Test
    public void testGlicButtonHoverEnterAndOnDown() {
        assertNotNull("Glic button should be created.", mGlicButton);
        showGlicButton();

        int x = (int) mGlicButton.getDrawX();
        mCoordinator.onHoverEvent(x + 1, 0);
        assertTrue("Glic button should be hovered", mGlicButton.isHovered());

        // Button has 4dp start click slop, so -5dp is outside button touch target.
        mCoordinator.onHoverEvent(x - 5, 0);
        assertFalse("Glic button should not be hovered outside slop", mGlicButton.isHovered());

        mCoordinator.onDown(mGlicButton.getDrawX() + 1, 0, 1);
        assertTrue("Glic button should be pressed from mouse", mGlicButton.isPressedFromMouse());
    }

    @Test
    public void testSetGlicButtonText() {
        showGlicButton();
        float initialWidth = mGlicButton.getWidth();

        mCoordinator.setNudgeLabelForTesting("Glic Text");
        onSizeChanged(DEFAULT_AVAILABLE_SPACE_DP);

        verify(mLayerTitleCache, Mockito.atLeastOnce())
                .getUpdatedGlicButtonText(Mockito.eq("Glic Text"), Mockito.eq(false), anyBoolean());
        assertTrue(
                "Glic button width should increase to accommodate text.",
                mGlicButton.getWidth() > initialWidth);

        mCoordinator.setNudgeLabelForTesting(null);
        float minCondensedWidth =
                mCoordinator.calculateMinRequiredWidthForGlicButton(
                        /* text= */ null, /* showDismissButton= */ false);
        onSizeChanged(minCondensedWidth);

        assertEquals(
                "Glic button width should return to original singular icon width.",
                initialWidth,
                mGlicButton.getWidth(),
                MathUtils.EPSILON);
    }

    @Test
    public void testGlicHighlightedState_GlicUiShowHide() {
        assertNotNull("Glic button should be created.", mGlicButton);
        assertFalse(
                "Glic button should not be highlighted initially.", mGlicButton.isHighlighted());

        // Simulate Glic UI opening event.
        mCoordinator.getGlicSplitButtonDelegateForTesting().setGlicPanelIsOpen(true);

        // Verify button is in highlighted state.
        assertTrue(
                "Glic button should be highlighted when UI is shown globally.",
                mGlicButton.isHighlighted());

        // Simulate Glic UI hiding event.
        mCoordinator.getGlicSplitButtonDelegateForTesting().setGlicPanelIsOpen(false);

        // Verify button returns to non-highlighted state.
        assertFalse(
                "Glic button should not be highlighted when UI is hidden globally.",
                mGlicButton.isHighlighted());
    }

    @Test
    public void testGlicActorHighlightedState_TaskMenuShowHide() {
        showGlicActorButton();
        assertNotNull("Glic Actor button should be created.", mGlicActorButton);
        assertFalse(
                "Glic Actor button should not be highlighted initially.",
                mGlicActorButton.isHighlighted());

        GlicActivityRowData rowData =
                GlicActivityRowData.forTask(
                        /* taskId= */ 1,
                        "Test Task",
                        "Working on your task…",
                        GlicActivityIcon.CURSOR_SPARK,
                        /* isEnabled= */ true,
                        /* hasTab= */ true,
                        /* needsReview= */ false,
                        /* isHighlighted= */ false,
                        /* tabId= */ 123);

        // Simulate clicking the actor button to trigger native click handler
        float actorX = mGlicActorButton.getDrawX() + mGlicActorButton.getWidth() / 2;
        float actorY = mGlicActorButton.getDrawY() + mGlicActorButton.getHeight() / 2;
        mCoordinator.click(0L, actorX, actorY, 0, 0);

        verify(mGlicSplitButtonDelegateBridgeJniMock).onGlicActorButtonClicked(anyLong());

        // Simulate native showing the activity list bubble / menu
        GlicSplitButtonDelegate delegate = mCoordinator.getGlicSplitButtonDelegateForTesting();
        delegate.showActivityListBubble(
                Arrays.asList(
                        rowData,
                        GlicActivityRowData.forConversation(
                                "conv-1",
                                "Background chat",
                                /* subtitle= */ "",
                                GlicActivityIcon.CHAT_SPARK,
                                /* isHighlighted= */ false)));

        // Verify button is in highlighted state and task menu is showing
        assertTrue(
                "Glic Actor button should be highlighted after task menu is shown.",
                mGlicActorButton.isHighlighted());
        assertTrue("Glic task menu should be showing.", mCoordinator.isMenuShowing());

        // Simulate native dismissing the task menu
        delegate.closeActorTaskListBubble();

        // Verify button returns to non-highlighted state
        assertFalse(
                "Glic Actor button should not be highlighted after task menu is dismissed.",
                mGlicActorButton.isHighlighted());
    }

    @Test
    public void testGlicSplitButtonDelegate_ActorTaskIcon() {
        GlicSplitButtonDelegate delegate = mCoordinator.getGlicSplitButtonDelegateForTesting();
        assertNotNull("Glic split button delegate should be created.", delegate);

        // Initially actor button is hidden.
        assertFalse(
                "Actor button should be hidden initially.",
                mCoordinator.shouldGlicActorBeVisible());

        // Show actor icon and trigger actor nudge text.
        delegate.showGlicActorTaskIcon();
        delegate.triggerGlicActorNudge("Acting on 1 tab");
        assertTrue(
                "Actor button should be visible after showGlicActorTaskIcon.",
                mCoordinator.shouldGlicActorBeVisible());
        assertTrue("Actor nudge should be showing.", delegate.getIsShowingGlicActorTaskIconNudge());
        assertEquals(
                "Actor button text should match nudge.",
                "Acting on 1 tab",
                mGlicActorButton.getText());
        assertNull(
                "Glic button text should collapse while actor button is showing.",
                mGlicButton.getText());

        // Calling showGlicActorTaskIcon() transitions back to default icon-only state, clearing
        // the nudge label while keeping the actor button visible.
        delegate.showGlicActorTaskIcon();
        assertTrue("Actor button should remain visible.", mCoordinator.shouldGlicActorBeVisible());
        assertFalse(
                "Actor nudge should be cleared when returning to default icon state.",
                delegate.getIsShowingGlicActorTaskIconNudge());
        assertNull("Actor button text should be cleared.", mGlicActorButton.getText());

        // Hide actor icon: actor button hides, nudge clears, and Glic button text restores.
        delegate.hideGlicActorTaskIcon();
        assertFalse(
                "Actor button should be hidden after hideGlicActorTaskIcon.",
                mCoordinator.shouldGlicActorBeVisible());
        assertFalse(
                "Actor nudge should not be showing after hide.",
                delegate.getIsShowingGlicActorTaskIconNudge());
    }

    @Test
    public void testGlicSplitButtonDelegate_UpdateSplitButtonUi() {
        GlicSplitButtonDelegate delegate = mCoordinator.getGlicSplitButtonDelegateForTesting();
        assertNotNull("Glic split button delegate should be created.", delegate);
        String askGeminiText =
                mActivity.getString(R.string.glic_button_entrypoint_ask_gemini_label);

        // Initial drawable should be the actor cursor spark.
        assertEquals(R.drawable.ic_arrow_selector_spark_16dp, mGlicActorButton.getResourceId());
        assertEquals(askGeminiText, mGlicButton.getText());

        // CHEVRON swaps to chevron drawable, clears actor nudge text, and keeps primary Ask Gemini
        // text expanded when wide enough.
        delegate.updateSplitButtonUi(
                SecondaryAction.CHEVRON, SecondaryIcon.NONE, /* secondaryLabel= */ "");
        assertTrue(
                "Actor button should remain visible for SecondaryAction.CHEVRON.",
                mCoordinator.shouldGlicActorBeVisible());
        assertFalse(
                "Actor nudge should be cleared for SecondaryAction.CHEVRON.",
                delegate.getIsShowingGlicActorTaskIconNudge());
        assertNull("Actor button text should be cleared.", mGlicActorButton.getText());
        assertEquals(
                "Actor button drawable should swap to chevron for SecondaryAction.CHEVRON.",
                R.drawable.ic_keyboard_arrow_down_16dp,
                mGlicActorButton.getResourceId());
        assertEquals(
                "Primary Glic button text should stay expanded for SecondaryAction.CHEVRON.",
                askGeminiText,
                mGlicButton.getText());

        // TEXT with CURSOR_SPARK swaps back to cursor spark drawable, sets status label, and
        // collapses primary button text.
        delegate.updateSplitButtonUi(
                SecondaryAction.TEXT, SecondaryIcon.CURSOR_SPARK, "Acting on 1 tab");
        assertTrue(
                "Actor button should be visible for SecondaryAction.TEXT.",
                mCoordinator.shouldGlicActorBeVisible());
        assertTrue("Actor nudge should be showing.", delegate.getIsShowingGlicActorTaskIconNudge());
        assertEquals(
                "Actor button text should match label.",
                "Acting on 1 tab",
                mGlicActorButton.getText());
        assertEquals(
                "Actor button drawable should swap to cursor spark for CURSOR_SPARK.",
                R.drawable.ic_arrow_selector_spark_16dp,
                mGlicActorButton.getResourceId());
        assertNull(
                "Primary Glic button text should collapse for SecondaryAction.TEXT.",
                mGlicButton.getText());

        // CHAT_SPARK and TASK_SPARK swap to their respective 16dp drawables and update nudge text.
        delegate.updateSplitButtonUi(
                SecondaryAction.TEXT, SecondaryIcon.CHAT_SPARK, "Response ready");
        assertEquals(
                "Actor button text should match chat label.",
                "Response ready",
                mGlicActorButton.getText());
        assertEquals(
                "Actor button drawable should swap to chat spark for CHAT_SPARK.",
                R.drawable.ic_chat_spark_16dp,
                mGlicActorButton.getResourceId());

        delegate.updateSplitButtonUi(SecondaryAction.TEXT, SecondaryIcon.TASK_SPARK, "Task done");
        assertEquals(
                "Actor button text should match task done label.",
                "Task done",
                mGlicActorButton.getText());
        assertEquals(
                "Actor button drawable should swap to task spark for TASK_SPARK.",
                R.drawable.ic_task_spark_16dp,
                mGlicActorButton.getResourceId());

        // Transitioning back to CHEVRON restores chevron drawable and re-expands primary button.
        delegate.updateSplitButtonUi(
                SecondaryAction.CHEVRON, SecondaryIcon.NONE, /* secondaryLabel= */ "");
        assertTrue(
                "Actor button should remain visible for SecondaryAction.CHEVRON.",
                mCoordinator.shouldGlicActorBeVisible());
        assertFalse(
                "Actor nudge should be cleared for SecondaryAction.CHEVRON.",
                delegate.getIsShowingGlicActorTaskIconNudge());
        assertEquals(R.drawable.ic_keyboard_arrow_down_16dp, mGlicActorButton.getResourceId());
        assertNull("Actor button text should be cleared.", mGlicActorButton.getText());
        assertEquals(askGeminiText, mGlicButton.getText());

        // Legacy actor methods reset secondary action back to spark and collapse primary button.
        delegate.showGlicActorTaskIcon();
        assertEquals(R.drawable.ic_arrow_selector_spark_16dp, mGlicActorButton.getResourceId());
        assertNull(mGlicButton.getText());

        // NONE hides the actor button, clears the nudge, and restores primary button text.
        delegate.updateSplitButtonUi(
                SecondaryAction.NONE, SecondaryIcon.NONE, /* secondaryLabel= */ "");
        assertFalse(
                "Actor button should be hidden for SecondaryAction.NONE.",
                mCoordinator.shouldGlicActorBeVisible());
        assertFalse(
                "Actor nudge should not be showing for SecondaryAction.NONE.",
                delegate.getIsShowingGlicActorTaskIconNudge());
        assertEquals(askGeminiText, mGlicButton.getText());
    }

    @Test
    public void testGlicSplitButtonDelegate_SecondaryTextEmptyLabelClearsPrimaryNudge() {
        GlicSplitButtonDelegate delegate = mCoordinator.getGlicSplitButtonDelegateForTesting();
        String askGeminiText =
                mActivity.getString(R.string.glic_button_entrypoint_ask_gemini_label);

        // Trigger primary nudge, then show active actor icon (empty label) via legacy API.
        delegate.onTriggerGlicNudgeUi("Primary nudge", "", "");
        assertTrue(delegate.getIsShowingGlicNudge());
        assertEquals("Primary nudge", mGlicButton.getText());

        delegate.showGlicActorTaskIcon();
        assertFalse(delegate.getIsShowingGlicNudge());
        assertNull(mGlicButton.getText());

        // Subsequent CHEVRON transition must not resurrect the stale primary nudge.
        delegate.updateSplitButtonUi(
                SecondaryAction.CHEVRON, SecondaryIcon.NONE, /* secondaryLabel= */ "");
        assertFalse(delegate.getIsShowingGlicNudge());
        assertEquals(askGeminiText, mGlicButton.getText());

        // Repeat with updateSplitButtonUi(SecondaryAction.TEXT, ..., "") -> NONE transition.
        delegate.onTriggerGlicNudgeUi("Second primary nudge", "", "");
        assertTrue(delegate.getIsShowingGlicNudge());
        assertEquals("Second primary nudge", mGlicButton.getText());

        delegate.updateSplitButtonUi(
                SecondaryAction.TEXT, SecondaryIcon.CURSOR_SPARK, /* secondaryLabel= */ "");
        assertFalse(delegate.getIsShowingGlicNudge());

        delegate.updateSplitButtonUi(
                SecondaryAction.NONE, SecondaryIcon.NONE, /* secondaryLabel= */ "");
        assertFalse(delegate.getIsShowingGlicNudge());
        assertEquals(askGeminiText, mGlicButton.getText());
    }

    @Test
    public void testGlicSplitButtonDelegate_ChevronCollapsesPrimaryOnNarrowScreen() {
        GlicSplitButtonDelegate delegate = mCoordinator.getGlicSplitButtonDelegateForTesting();
        String askGeminiText =
                mActivity.getString(R.string.glic_button_entrypoint_ask_gemini_label);
        float minFullWidth =
                mCoordinator.calculateMinRequiredWidthForGlicButton(
                        askGeminiText, /* showDismissButton= */ false);
        float minCondensedWidth =
                mCoordinator.calculateMinRequiredWidthForGlicButton(
                        /* text= */ null, /* showDismissButton= */ false);

        onSizeChanged(minFullWidth);
        delegate.updateSplitButtonUi(
                SecondaryAction.CHEVRON, SecondaryIcon.NONE, /* secondaryLabel= */ "");
        assertEquals(askGeminiText, mGlicButton.getText());
        assertEquals(R.drawable.ic_keyboard_arrow_down_16dp, mGlicActorButton.getResourceId());

        // Narrow screen: primary collapses to icon-only while chevron stays visible.
        onSizeChanged(minFullWidth - 1.f);
        assertTrue(mGlicButton.isVisible());
        assertTrue(mGlicActorButton.isVisible());
        assertNull(mGlicButton.getText());
        assertEquals(R.drawable.ic_keyboard_arrow_down_16dp, mGlicActorButton.getResourceId());

        // Very narrow screen (< minCondensedWidth): both hide.
        onSizeChanged(minCondensedWidth - 1.f);
        assertFalse(mGlicButton.isVisible());
        assertFalse(mGlicActorButton.isVisible());

        // Resizing back to minCondensedWidth restores condensed primary + chevron.
        onSizeChanged(minCondensedWidth);
        assertTrue(mGlicButton.isVisible());
        assertTrue(mGlicActorButton.isVisible());
        assertNull(mGlicButton.getText());
        assertEquals(R.drawable.ic_keyboard_arrow_down_16dp, mGlicActorButton.getResourceId());

        // Resizing back to minFullWidth restores full Ask Gemini label + chevron.
        onSizeChanged(minFullWidth);
        assertTrue(mGlicButton.isVisible());
        assertTrue(mGlicActorButton.isVisible());
        assertEquals(askGeminiText, mGlicButton.getText());
        assertEquals(R.drawable.ic_keyboard_arrow_down_16dp, mGlicActorButton.getResourceId());
    }

    @Test
    public void testGlicNudge_ShownAlongsideChevronAndClearedOnSecondaryText() {
        GlicSplitButtonDelegate delegate = mCoordinator.getGlicSplitButtonDelegateForTesting();
        delegate.onTriggerGlicNudgeUi("Summarize page", "", "");
        delegate.updateSplitButtonUi(
                SecondaryAction.CHEVRON, SecondaryIcon.NONE, /* secondaryLabel= */ "");
        ShadowLooper.idleMainLooper();

        assertTrue(delegate.getIsShowingGlicNudge());
        assertTrue(mGlicDismissButton.isVisible());
        assertEquals("Summarize page", mGlicButton.getText());
        assertTrue(mGlicActorButton.isVisible());
        assertEquals(R.drawable.ic_keyboard_arrow_down_16dp, mGlicActorButton.getResourceId());

        // Tapping the start edge of the chevron should hit mGlicActorButton rather than being
        // swallowed by mGlicDismissButton's end touch slop.
        float chevronStartEdgeX = mGlicActorButton.getDrawX() + 1.f;
        float chevronCenterY = mGlicActorButton.getDrawY() + mGlicActorButton.getHeight() / 2;
        assertFalse(
                "Dismiss button touch target should not overlap the chevron start edge.",
                mGlicDismissButton.checkClickedOrHovered(chevronStartEdgeX, chevronCenterY));
        assertTrue(mCoordinator.click(0L, chevronStartEdgeX, chevronCenterY, 0, 0));
        verify(mGlicSplitButtonDelegateBridgeJniMock).onGlicActorButtonClicked(anyLong());
        verify(mGlicSplitButtonDelegateBridgeJniMock, never())
                .onNudgeActivity(anyLong(), eq(GlicNudgeActivity.NUDGE_DISMISSED));

        // Transitioning to SecondaryAction.TEXT clears the primary nudge so clicking primary uses
        // TOP_CHROME_BUTTON instead of NUDGE.
        delegate.updateSplitButtonUi(
                SecondaryAction.TEXT, SecondaryIcon.CHAT_SPARK, "Response ready");
        ShadowLooper.idleMainLooper();

        assertFalse(delegate.getIsShowingGlicNudge());
        assertFalse(mGlicDismissButton.isVisible());
        assertNull(mGlicButton.getText());
        assertEquals("Response ready", mGlicActorButton.getText());
        assertEquals(R.drawable.ic_chat_spark_16dp, mGlicActorButton.getResourceId());

        float glicX = mGlicButton.getDrawX() + mGlicButton.getWidth() / 2;
        float glicY = mGlicButton.getDrawY() + mGlicButton.getHeight() / 2;
        mCoordinator.click(0L, glicX, glicY, 0, 0);
        verify(mGlicClickHandler)
                .onClick(/* preventClose= */ false, GlicInvocationSource.TOP_CHROME_BUTTON);

        // Returning to NONE restores default Ask Gemini rather than the cleared primary nudge.
        delegate.updateSplitButtonUi(
                SecondaryAction.NONE, SecondaryIcon.NONE, /* secondaryLabel= */ "");
        ShadowLooper.idleMainLooper();
        assertEquals(
                mActivity.getString(R.string.glic_button_entrypoint_ask_gemini_label),
                mGlicButton.getText());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.GLIC_ACTIVITY_HUB)
    public void
            testGlicSplitButtonDelegate_ChevronShrinkRetainsDrawableAndNarrowSecondaryAlertA11y() {
        GlicSplitButtonDelegate delegate = mCoordinator.getGlicSplitButtonDelegateForTesting();
        delegate.updateSplitButtonUi(
                SecondaryAction.CHEVRON, SecondaryIcon.NONE, /* secondaryLabel= */ "");
        ShadowLooper.idleMainLooper();
        assertEquals(R.drawable.ic_keyboard_arrow_down_16dp, mGlicActorButton.getResourceId());
        assertEquals(
                mActivity.getString(R.string.actor_task_indicator_tooltip),
                mGlicActorButton.getAccessibilityDescription());

        // Direct CHEVRON -> NONE transition shrinks while retaining chevron drawable until hidden.
        CompositorAnimationHandler.setTestingMode(false);
        delegate.updateSplitButtonUi(
                SecondaryAction.NONE, SecondaryIcon.NONE, /* secondaryLabel= */ "");
        assertEquals(R.drawable.ic_keyboard_arrow_down_16dp, mGlicActorButton.getResourceId());
        CompositorAnimationHandler.setTestingMode(true);
        delegate.updateSplitButtonUi(
                SecondaryAction.NONE, SecondaryIcon.NONE, /* secondaryLabel= */ "");
        ShadowLooper.idleMainLooper();
        assertFalse(mGlicActorButton.isVisible());
        assertEquals(0.0f, mGlicActorButton.getOpacity(), MathUtils.EPSILON);

        // SecondaryAction.TEXT with empty label has no nudge pill and keeps default tooltip.
        delegate.updateSplitButtonUi(
                SecondaryAction.TEXT, SecondaryIcon.CURSOR_SPARK, /* secondaryLabel= */ "");
        ShadowLooper.idleMainLooper();
        assertFalse(delegate.getIsShowingGlicActorTaskIconNudge());
        assertNull(mGlicActorButton.getText());
        assertEquals(
                mActivity.getString(R.string.actor_task_indicator_tooltip),
                mGlicActorButton.getAccessibilityDescription());

        // Narrow screen condenses rendered text on TEXT alert, while retaining a11y description.
        float minResponseWidth =
                mCoordinator.calculateMinRequiredWidthForGlicButton(
                        "Response ready", /* showDismissButton= */ false);
        onSizeChanged(minResponseWidth - 1.f);
        delegate.updateSplitButtonUi(
                SecondaryAction.TEXT, SecondaryIcon.CHAT_SPARK, "Response ready");
        ShadowLooper.idleMainLooper();
        assertTrue(mGlicActorButton.isVisible());
        assertNull(mGlicActorButton.getText());
        assertEquals("Response ready", mGlicActorButton.getAccessibilityDescription());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC_ACTIVITY_HUB)
    public void testGlicActivityHubTooltip_DefaultAndAlertTextOverrides() {
        String expectedTooltip = mActivity.getString(R.string.glic_activity_indicator_tooltip);
        assertEquals(expectedTooltip, mGlicActorButton.getAccessibilityDescription());

        // Hovering in default/chevron state shows the Activity Hub tooltip on the container.
        GlicSplitButtonDelegate delegate = mCoordinator.getGlicSplitButtonDelegateForTesting();
        delegate.updateSplitButtonUi(
                SecondaryAction.CHEVRON, SecondaryIcon.NONE, /* secondaryLabel= */ "");
        ShadowLooper.idleMainLooper();
        mCoordinator.updateButtonPositions();
        assertEquals(expectedTooltip, mGlicActorButton.getAccessibilityDescription());

        float actorX = mGlicActorButton.getDrawX() + mGlicActorButton.getWidth() / 2;
        float actorY = mGlicActorButton.getDrawY() + mGlicActorButton.getHeight() / 2;
        assertTrue(mCoordinator.onHoverEvent(actorX, actorY));
        assertEquals(expectedTooltip, mToolbarContainerView.getTooltipText());

        // Active alert label overrides both accessibility description and hover tooltip.
        delegate.updateSplitButtonUi(SecondaryAction.TEXT, SecondaryIcon.TASK_SPARK, "Task done");
        ShadowLooper.idleMainLooper();
        assertEquals("Task done", mGlicActorButton.getAccessibilityDescription());
        assertEquals("Task done", mToolbarContainerView.getTooltipText());

        // Returning to CHEVRON restores the Activity Hub tooltip.
        delegate.updateSplitButtonUi(
                SecondaryAction.CHEVRON, SecondaryIcon.NONE, /* secondaryLabel= */ "");
        ShadowLooper.idleMainLooper();
        assertEquals(expectedTooltip, mGlicActorButton.getAccessibilityDescription());
        assertEquals(expectedTooltip, mToolbarContainerView.getTooltipText());
    }

    @Test
    public void testShowActivityListBubble_EmptyRowsIsNoOp() {
        GlicSplitButtonDelegate delegate = mCoordinator.getGlicSplitButtonDelegateForTesting();
        delegate.showActivityListBubble(Collections.emptyList());

        verifyNoInteractions(mGlicClickHandler);
        assertFalse(mCoordinator.isMenuShowing());
        assertFalse(mGlicActorButton.isHighlighted());
    }

    @Test
    public void testGlicDismissNudgeButton() {
        GlicSplitButtonDelegate delegate = mCoordinator.getGlicSplitButtonDelegateForTesting();
        assertNotNull("Glic nudge delegate should be created.", delegate);
        assertFalse("Nudge should not be showing initially.", delegate.getIsShowingGlicNudge());

        // 1. Trigger the nudge via delegate method.
        delegate.onTriggerGlicNudgeUi("Glic Nudge Text", "", "");

        // Verify initial state: Delegate reports showing, Dismiss button visible, Glic button text
        // correct.
        assertTrue("Nudge should be showing after triggering.", delegate.getIsShowingGlicNudge());
        assertNotNull("Dismiss button should exist", mGlicDismissButton);
        assertTrue("Dismiss button should be visible", mGlicDismissButton.isVisible());
        assertEquals("Glic text should match setup text", "Glic Nudge Text", mGlicButton.getText());

        // 2. Simulate user pressing the dismiss button.
        mGlicDismissButton.handleClick(
                /* time= */ 0, /* motionEventButtonState= */ 0, /* modifiers= */ 0);

        // Verify dismiss button hides, delegate reports not showing, and Glic button text restores
        // to default.
        assertFalse(
                "Nudge should not be showing after handleClick dismissal.",
                delegate.getIsShowingGlicNudge());
        assertFalse("Dismiss button should have hidden", mGlicDismissButton.isVisible());
        assertEquals(
                "Glic button text should have been restored to default",
                mActivity.getString(R.string.glic_button_entrypoint_ask_gemini_label),
                mGlicButton.getText());

        // 3. Verify programmatic hide via delegate API directly.
        delegate.onTriggerGlicNudgeUi("Second Nudge Text", "", "");
        assertTrue("Nudge should be showing again.", delegate.getIsShowingGlicNudge());
        delegate.onHideGlicNudgeUi();
        assertFalse(
                "Nudge should not be showing after programmatic hide.",
                delegate.getIsShowingGlicNudge());
        assertFalse("Dismiss button should not be visible.", mGlicDismissButton.isVisible());
        assertEquals(
                "Glic text should have been restored to default.",
                mActivity.getString(R.string.glic_button_entrypoint_ask_gemini_label),
                mGlicButton.getText());
    }

    @Test
    public void testGlicButton_DegradationOnNarrowScreen() {
        String askGeminiText =
                mActivity.getString(R.string.glic_button_entrypoint_ask_gemini_label);
        float minFullWidth =
                mCoordinator.calculateMinRequiredWidthForGlicButton(
                        askGeminiText, /* showDismissButton= */ false);
        float minCondensedWidth =
                mCoordinator.calculateMinRequiredWidthForGlicButton(
                        /* text= */ null, /* showDismissButton= */ false);

        // 1. Wide screen (>= minFullWidth): Glic button is visible with full text.
        onSizeChanged(minFullWidth);
        assertTrue("Glic button should be visible on wide screen.", mGlicButton.isVisible());
        assertEquals(
                "Glic button text should be set on wide screen.",
                askGeminiText,
                mGlicButton.getText());
        assertEquals(
                "Glic button accessibility description should match text on wide screen.",
                askGeminiText,
                mGlicButton.getAccessibilityDescription());

        // 2. Narrow screen (minCondensedWidth <= width < minFullWidth): Glic button is visible,
        // but text collapses.
        onSizeChanged(minFullWidth - 1.f);
        assertTrue("Glic button should remain visible when condensed.", mGlicButton.isVisible());
        assertNull(
                "Glic button text should collapse (become null) on narrow screen.",
                mGlicButton.getText());
        assertEquals(
                "Glic button width should collapse to bg width on narrow screen.",
                mActivity.getResources().getDimension(R.dimen.tab_strip_glic_button_bg_width),
                mGlicButton.getWidth(),
                0.0f);
        assertEquals(
                "Glic button accessibility description should fall back to default when condensed.",
                mActivity.getString(R.string.glic_tab_strip_button_tooltip),
                mGlicButton.getAccessibilityDescription());

        // 3. Very narrow screen (< minCondensedWidth): Glic button hides completely.
        onSizeChanged(minCondensedWidth - 1.f);
        assertFalse(
                "Glic button should be hidden when strip is too narrow for condensed button.",
                mGlicButton.isVisible());

        // 4. Resize back to wide screen: Glic button is restored with full text.
        onSizeChanged(minFullWidth);
        assertTrue("Glic button should be restored on wide screen.", mGlicButton.isVisible());
        assertEquals(
                "Glic button text should be restored on wide screen.",
                askGeminiText,
                mGlicButton.getText());
        assertEquals(
                "Glic button accessibility description should be restored on wide screen.",
                askGeminiText,
                mGlicButton.getAccessibilityDescription());
    }

    @Test
    public void testGlicNudge_FallsBackToDefaultTextOnNarrowScreen() {
        String askGeminiText =
                mActivity.getString(R.string.glic_button_entrypoint_ask_gemini_label);
        String nudgeLabel = "Summarize page";
        when(mLayerTitleCache.getButtonTextWidth(nudgeLabel)).thenReturn(150);
        when(mLayerTitleCache.getButtonTextWidth(askGeminiText)).thenReturn(80);

        mCoordinator.setNudgeLabelForTesting(nudgeLabel);
        float minNudgeWidth =
                mCoordinator.calculateMinRequiredWidthForGlicButton(
                        nudgeLabel, /* showDismissButton= */ true);
        float minFullWidth =
                mCoordinator.calculateMinRequiredWidthForGlicButton(
                        askGeminiText, /* showDismissButton= */ false);

        assertTrue(
                "Nudge with longer text should require more width than standard full button.",
                minNudgeWidth > minFullWidth);

        // 1. Width >= minNudgeWidth: Nudge label and dismiss button visible.
        onSizeChanged(minNudgeWidth);
        assertTrue(mGlicButton.isVisible());
        assertTrue(mGlicDismissButton.isVisible());
        assertEquals(nudgeLabel, mGlicButton.getText());

        // 2. minFullWidth <= Width < minNudgeWidth: Nudge dismisses, falls back to "Ask Gemini".
        onSizeChanged(minNudgeWidth - 1.f);
        assertTrue(mGlicButton.isVisible());
        assertFalse(mGlicDismissButton.isVisible());
        assertEquals(askGeminiText, mGlicButton.getText());

        // 3. Width < minFullWidth: "Ask Gemini" collapses to icon-only.
        onSizeChanged(minFullWidth - 1.f);
        assertTrue(mGlicButton.isVisible());
        assertFalse(mGlicDismissButton.isVisible());
        assertNull(mGlicButton.getText());

        // 4. Resize back to wide screen >= minNudgeWidth: Nudge label and dismiss button restored.
        onSizeChanged(minNudgeWidth);
        assertTrue(mGlicButton.isVisible());
        assertTrue(mGlicDismissButton.isVisible());
        assertEquals(nudgeLabel, mGlicButton.getText());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.GLIC_ACTIVITY_HUB)
    public void testCalculateMinRequiredWidthForGlicButton_ShowDismissButton_ActivityHubDisabled() {
        String nudgeLabel = "Summarize page";
        when(mLayerTitleCache.getButtonTextWidth(nudgeLabel)).thenReturn(150);

        float bgWidth = getDimensionDp(mActivity, R.dimen.tab_strip_glic_button_bg_width);
        float actorFootprint =
                bgWidth + getDimensionDp(mActivity, R.dimen.tab_strip_glic_actor_button_gap);
        float minCondensedWithoutDismiss =
                mCoordinator.calculateMinRequiredWidthForGlicButton(
                        /* text= */ null, /* showDismissButton= */ false);
        float expectedNudgeOnlyWidth =
                calculateExpectedGlicNudgeWidthDp(150)
                        + (minCondensedWithoutDismiss - bgWidth - actorFootprint);

        float actualMinWidth =
                mCoordinator.calculateMinRequiredWidthForGlicButton(
                        nudgeLabel, /* showDismissButton= */ true);
        assertEquals(expectedNudgeOnlyWidth, actualMinWidth, MathUtils.EPSILON);

        onSizeChanged(actualMinWidth);
        mCoordinator
                .getGlicSplitButtonDelegateForTesting()
                .onTriggerGlicNudgeUi(nudgeLabel, "", "");
        assertTrue(mGlicDismissButton.isVisible());
        assertEquals(nudgeLabel, mGlicButton.getText());

        onSizeChanged(actualMinWidth - 1.f);
        assertFalse(mGlicDismissButton.isVisible());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC_ACTIVITY_HUB)
    public void testCalculateMinRequiredWidthForGlicButton_ShowDismissButton_ActivityHubEnabled() {
        String nudgeLabel = "Summarize page";
        when(mLayerTitleCache.getButtonTextWidth(nudgeLabel)).thenReturn(150);

        float bgWidth = getDimensionDp(mActivity, R.dimen.tab_strip_glic_button_bg_width);
        float minCondensedWithoutDismiss =
                mCoordinator.calculateMinRequiredWidthForGlicButton(
                        /* text= */ null, /* showDismissButton= */ false);
        // minCondensedWithoutDismiss already contains actorButtonFootprint + start/end slop.
        float expectedWithActorFootprint =
                calculateExpectedGlicNudgeWidthDp(150) + (minCondensedWithoutDismiss - bgWidth);

        float actualMinWidth =
                mCoordinator.calculateMinRequiredWidthForGlicButton(
                        nudgeLabel, /* showDismissButton= */ true);
        assertEquals(expectedWithActorFootprint, actualMinWidth, MathUtils.EPSILON);

        GlicSplitButtonDelegate delegate = mCoordinator.getGlicSplitButtonDelegateForTesting();
        delegate.updateSplitButtonUi(
                SecondaryAction.CHEVRON, SecondaryIcon.NONE, /* secondaryLabel= */ "");
        delegate.onTriggerGlicNudgeUi(nudgeLabel, "", "");
        onSizeChanged(actualMinWidth);
        ShadowLooper.idleMainLooper();

        assertTrue(mGlicActorButton.isVisible());
        assertTrue(mGlicDismissButton.isVisible());
        assertEquals(nudgeLabel, mGlicButton.getText());
    }

    private float calculateExpectedGlicNudgeWidthDp(int textWidthPx) {
        return getDimensionDp(mActivity, R.dimen.tab_strip_glic_button_start_padding)
                + getDimensionDp(mActivity, R.dimen.tab_strip_glic_icon_width)
                + getDimensionDp(mActivity, R.dimen.tab_strip_glic_icon_text_padding)
                + (textWidthPx / mActivity.getResources().getDisplayMetrics().density)
                + getDimensionDp(mActivity, R.dimen.tab_strip_glic_button_shortened_end_padding)
                + getDimensionDp(mActivity, R.dimen.tab_strip_glic_dismiss_icon_width);
    }

    @Test
    public void testGlicNudge_HiddenAndSuppressedWhenActorTaskActive() {
        // 1. Display a Glic nudge initially with no active actor task.
        String initialNudgeLabel = "Summarize page";
        mCoordinator.setNudgeLabelForTesting(initialNudgeLabel);
        ShadowLooper.idleMainLooper();

        assertTrue("Glic button should be visible.", mGlicButton.isVisible());
        assertTrue(
                "Dismiss button should be visible when nudge is shown.",
                mGlicDismissButton.isVisible());
        assertEquals(
                "Glic text should show nudge label.", initialNudgeLabel, mGlicButton.getText());
        assertFalse("Actor button should not be visible initially.", mGlicActorButton.isVisible());

        // 2. An actor task starts: actor button should appear, and nudge / dismiss button should
        // hide.
        mCoordinator.getGlicSplitButtonDelegateForTesting().showGlicActorTaskIcon();
        ShadowLooper.idleMainLooper();

        assertTrue("Actor button should become visible.", mGlicActorButton.isVisible());
        assertNull(
                "Glic text should collapse (null) when actor task starts.", mGlicButton.getText());
        assertFalse(
                "Dismiss button should hide when actor task starts.",
                mGlicDismissButton.isVisible());

        // 3. Attempt to trigger a new Glic nudge while the Actor task is active: should remain
        // suppressed.
        mCoordinator.setNudgeLabelForTesting("Second nudge text");
        mCoordinator.onSizeChanged(1000f, 0f, 0f, 0f);
        ShadowLooper.idleMainLooper();

        assertNull(
                "Glic text should remain collapsed (null) when actor task is active.",
                mGlicButton.getText());
        assertFalse(
                "Dismiss button should remain hidden when actor task is active.",
                mGlicDismissButton.isVisible());
    }

    @Test
    public void testOnLongPress_OnGlicButton() {
        doTestGlicButtonContextMenuTriggered(/* viaSecondaryClick= */ false);
    }

    @Test
    public void testSecondaryClick_OnGlicButton() {
        doTestGlicButtonContextMenuTriggered(/* viaSecondaryClick= */ true);
    }

    private void doTestGlicButtonContextMenuTriggered(boolean viaSecondaryClick) {
        float x = mGlicButton.getDrawX() + mGlicButton.getWidth() / 2;
        float y = mGlicButton.getDrawY() + mGlicButton.getHeight() / 2;

        boolean handled =
                viaSecondaryClick
                        ? mCoordinator.click(0L, x, y, MotionEvent.BUTTON_SECONDARY, 0)
                        : mCoordinator.onLongPress(x, y);
        assertTrue("Context menu trigger should be handled.", handled);
        assertFalse(
                "Glic button should not be pressed after context menu is shown.",
                mGlicButton.isPressed());
        assertTrue("Glic context menu should be showing.", mCoordinator.isMenuShowing());
    }

    @Test
    public void testOpenContextMenu_glicButton() {
        assertFalse(
                "Should return false when Glic button is not keyboard focused.",
                mCoordinator.openKeyboardFocusedContextMenu(mActivity));

        mGlicButton.setKeyboardFocused(true);
        assertTrue(
                "Should return true when Glic button is keyboard focused.",
                mCoordinator.openKeyboardFocusedContextMenu(mActivity));
        assertTrue("Glic context menu should be showing.", mCoordinator.isMenuShowing());
    }

    @Test
    public void testGlicButtonWidth_NoText_DesktopDensity() {
        doTestButtonWidthNoText(/* isActor= */ false, /* isDesktopDensity= */ true);
    }

    @Test
    public void testGlicButtonWidth_NoText_NonDesktopDensity() {
        doTestButtonWidthNoText(/* isActor= */ false, /* isDesktopDensity= */ false);
    }

    @Test
    public void testGlicButton_PrefChangeUpdatesVisibility_Incognito() {
        mCoordinator.onTabModelSwitched(true);
        assertTrue(
                "Glic button should initially be visible when pinned.",
                mCoordinator.shouldGlicBeVisible());

        // Simulate unpinning in preferences.
        when(mPrefService.getBoolean(GlicPrefNames.GLIC_PINNED_TO_TABSTRIP)).thenReturn(false);
        mCoordinator.onGlicPrefChanged();

        assertFalse(
                "Glic button should be hidden after unpinning.",
                mCoordinator.shouldGlicBeVisible());
        assertFalse("Glic button visible property should be false.", mGlicButton.isVisible());

        // Simulate re-pinning in preferences.
        when(mPrefService.getBoolean(GlicPrefNames.GLIC_PINNED_TO_TABSTRIP)).thenReturn(true);
        mCoordinator.onGlicPrefChanged();

        assertTrue(
                "Glic button should be visible again after pinning.",
                mCoordinator.shouldGlicBeVisible());
        assertTrue("Glic button visible property should be true.", mGlicButton.isVisible());
    }

    // =========================================================================================
    // Glic Actor Button Unit Tests
    // =========================================================================================

    @Test
    public void testGlicActorButtonDrawX_Ltr() {
        assertNotNull("Glic Actor button should be created.", mGlicActorButton);
        showGlicActorButton();

        // Verify Glic Actor button x-position.
        // width(1000) - endSlop(6) - width(42) = 952
        assertEquals(
                "Glic Actor button LTR x-position is not as expected",
                952.f,
                mGlicActorButton.getDrawX(),
                0.0);
    }

    @Test
    public void testGlicActorButtonDrawX_Rtl() {
        assertNotNull("Glic Actor button should be created.", mGlicActorButton);
        LocalizationUtils.setRtlForTesting(true);
        showGlicActorButton();

        // Verify Glic Actor button x-position.
        // leftPadding(0) + endSlop(6) = 6
        assertEquals(
                "Glic Actor button RTL x-position is not as expected",
                6.f, // GLIC_BUTTON_END_SLOP
                mGlicActorButton.getDrawX(),
                0.0);
    }

    @Test
    public void testGlicActorButtonDrawY() {
        assertNotNull("Glic Actor button should be created.", mGlicActorButton);
        showGlicActorButton();

        // Verify Glic Actor button y-position.
        assertEquals(
                "Glic Actor button y-position is not as expected",
                3.f,
                mGlicActorButton.getDrawY(),
                0.0);
    }

    @Test
    public void testGlicActorButtonHoverHighlightProperties() {
        showGlicActorButton();
        assertNotNull("Glic Actor button should be created.", mGlicActorButton);
        assertEquals(
                "Glic Actor button background resource id is not as expected",
                Resources.ID_NULL,
                mGlicActorButton.getBackgroundResourceId());

        mGlicActorButton.setHovered(true);
        @ColorInt
        int hoverDefaultColor = mActivity.getColor(R.color.tab_strip_glic_button_bg_hover_tint);
        assertEquals(
                "Glic Actor button hover default tint is not as expected",
                hoverDefaultColor,
                mGlicActorButton.getBackgroundTint());

        mGlicActorButton.setHovered(false);
        mGlicActorButton.setPressed(true, true);
        @ColorInt
        int pressedColor = mActivity.getColor(R.color.tab_strip_glic_button_bg_pressed_tint);
        assertEquals(
                "Glic Actor button hover pressed tint is not as expected",
                pressedColor,
                mGlicActorButton.getBackgroundTint());
    }

    @Test
    public void testGlicActorButtonHoverEnterAndOnDown() {
        assertNotNull("Glic Actor button should be created.", mGlicActorButton);
        showGlicActorButton();

        int x = (int) mGlicActorButton.getDrawX();
        mCoordinator.onHoverEvent(x + 1, 0);
        assertTrue("Glic Actor button should be hovered", mGlicActorButton.isHovered());

        // Button has 4dp start click slop, so -5dp is outside button touch target.
        mCoordinator.onHoverEvent(x - 5, 0);
        assertFalse(
                "Glic Actor button should not be hovered outside slop",
                mGlicActorButton.isHovered());

        // Verify mouse touch down sets isPressedFromMouse.
        mCoordinator.onDown(mGlicActorButton.getDrawX() + 1, 0, 1);
        assertTrue(
                "Glic Actor button should be pressed from mouse",
                mGlicActorButton.isPressedFromMouse());
    }

    @Test
    public void testGlicActorButton_DegradationOnNarrowScreen() {
        showGlicActorButton();

        String actorNudgeLabel = "Task done";
        float minActorNudgeWidth =
                mCoordinator.calculateMinRequiredWidthForGlicButton(
                        actorNudgeLabel, /* showDismissButton= */ false);

        // 1. Trigger actor nudge on a wide screen >= minActorNudgeWidth
        onSizeChanged(minActorNudgeWidth);
        mCoordinator.getGlicSplitButtonDelegateForTesting().triggerGlicActorNudge(actorNudgeLabel);
        ShadowLooper.idleMainLooper();

        assertTrue("Actor button should be visible.", mGlicActorButton.isVisible());
        assertEquals(
                "Actor button text should be set on wide screen.",
                actorNudgeLabel,
                mGlicActorButton.getText());
        assertEquals(
                "Actor button accessibility description should match text on wide screen.",
                actorNudgeLabel,
                mGlicActorButton.getAccessibilityDescription());

        // 2. Narrow screen (minCondensedWidth <= width < minActorNudgeWidth): Actor text collapses.
        float minCondensedWidth =
                mCoordinator.calculateMinRequiredWidthForGlicButton(
                        /* text= */ null, /* showDismissButton= */ false);
        onSizeChanged(minActorNudgeWidth - 1.f);

        assertTrue(
                "Actor button should remain visible when condensed.", mGlicActorButton.isVisible());
        assertNull(
                "Actor button text should collapse (become null) on narrow screen.",
                mGlicActorButton.getText());
        assertEquals(
                "Actor button accessibility description should keep nudge label when condensed.",
                actorNudgeLabel,
                mGlicActorButton.getAccessibilityDescription());

        // 3. Very narrow screen (< minCondensedWidth): Actor button hides completely.
        onSizeChanged(minCondensedWidth - 1.f);

        assertFalse(
                "Actor button should be hidden when strip is too narrow for condensed button.",
                mGlicActorButton.isVisible());

        // 4. Resize back to wide screen >= minActorNudgeWidth: Actor button is restored with text.
        onSizeChanged(minActorNudgeWidth);

        assertTrue("Actor button should be restored on wide screen.", mGlicActorButton.isVisible());
        assertEquals(
                "Actor button text should be restored on wide screen.",
                actorNudgeLabel,
                mGlicActorButton.getText());
        assertEquals(
                "Actor button accessibility description should be restored on wide screen.",
                actorNudgeLabel,
                mGlicActorButton.getAccessibilityDescription());
    }

    @Test
    public void testSetGlicActorButtonText() {
        showGlicActorButton();
        float initialWidth = mGlicActorButton.getWidth();

        // Trigger actor nudge on wide screen
        onSizeChanged(DEFAULT_AVAILABLE_SPACE_DP);
        mCoordinator.getGlicSplitButtonDelegateForTesting().triggerGlicActorNudge("Task done");

        verify(mLayerTitleCache, Mockito.atLeastOnce())
                .getUpdatedGlicButtonText(any(), Mockito.eq(true), anyBoolean());
        assertTrue(
                "Actor button width should increase to accommodate text.",
                mGlicActorButton.getWidth() > initialWidth);

        // Clear actor nudge label
        mCoordinator.getGlicSplitButtonDelegateForTesting().setGlicActorNudgeLabel(null);
        assertEquals(
                "Actor button width should return to original singular icon width.",
                initialWidth,
                mGlicActorButton.getWidth(),
                MathUtils.EPSILON);
    }

    @Test
    public void testActorButtonStateChangedLifecycle() {
        GlicSplitButtonDelegate delegate = mCoordinator.getGlicSplitButtonDelegateForTesting();

        // --- 1. Start State: Inactive ---
        assertFalse("Initially, Glic Actor button should be hidden.", mGlicActorButton.isVisible());
        assertEquals(
                "Initially, Glic primary button text should be default.",
                mActivity.getString(R.string.glic_button_entrypoint_ask_gemini_label),
                mGlicButton.getText());

        // --- 2. Transition: Active (task starts acting) ---
        delegate.showGlicActorTaskIcon();
        ShadowLooper.idleMainLooper();

        // Verify actor button is shown (with no text) and primary button text is cleared.
        assertTrue("Actor button should become visible.", mGlicActorButton.isVisible());
        assertNull("Actor button text should be null in active state.", mGlicActorButton.getText());
        assertNull(
                "Primary Glic button text should be null when actor button is active.",
                mGlicButton.getText());

        // --- 3. Transition: Done (task finishes) ---
        String taskCompleteText = "Task done";
        delegate.triggerGlicActorNudge(taskCompleteText);
        ShadowLooper.idleMainLooper();

        // Verify actor button is still visible and text becomes "Done".
        assertTrue("Actor button should remain visible.", mGlicActorButton.isVisible());
        assertEquals(
                "Actor button text should become 'Task done'.",
                taskCompleteText,
                mGlicActorButton.getText());
        assertNull(
                "Primary Glic button text should remain null in done state.",
                mGlicButton.getText());

        // --- 4. Transition: Return to Inactive (task is dismissed/cancelled) ---
        delegate.hideGlicActorTaskIcon();
        ShadowLooper.idleMainLooper();

        // Verify actor button hides and primary Glic button text is restored.
        assertFalse("Actor button should collapse and hide.", mGlicActorButton.isVisible());
        assertEquals(
                "Primary Glic button text should be restored to default.",
                mActivity.getString(R.string.glic_button_entrypoint_ask_gemini_label),
                mGlicButton.getText());
    }

    // =========================================================================================
    // Shared Coordinator & Multi-Button Interaction Unit Tests
    // =========================================================================================

    @Test
    @DisableFeatures(ChromeFeatureList.GLIC)
    public void testGlicButtonsDisabled() {
        assertNull("Glic button should not be created when feature is disabled.", mGlicButton);
        assertNull(
                "Glic Actor button should not be created when feature is disabled.",
                mGlicActorButton);
    }

    @Test
    public void testGlicButtonsEnabled() {
        assertNotNull("Glic button should be created when feature is enabled.", mGlicButton);
        assertNotNull(
                "Glic Actor button should be created when feature is enabled.", mGlicActorButton);
    }

    @Test
    public void testGlicButtonsUnfocusedOpacity() {
        assertNotNull("Glic button should be created.", mGlicButton);
        assertNotNull("Glic Actor button should be created.", mGlicActorButton);
        // Hidden actor button stays at 0 opacity even when unfocused opacity updates.
        mCoordinator.updateGlicButtonOpacity(
                /* isInMultiWindowMode= */ true, /* isTopResumedActivity= */ true);
        assertEquals(0.0f, mGlicActorButton.getOpacity(), MathUtils.EPSILON);

        showGlicActorButton();

        // Focused state in multi-window mode
        mCoordinator.updateGlicButtonOpacity(
                /* isInMultiWindowMode= */ true, /* isTopResumedActivity= */ true);
        assertEquals(
                "Glic button opacity should be 1.0 when focused in multi-window mode.",
                1.0f,
                mGlicButton.getOpacity(),
                MathUtils.EPSILON);
        assertEquals(
                "Glic button clickable threshold should be 1.0 when focused.",
                1.0f,
                mGlicButton.getClickableOpacityThreshold(),
                MathUtils.EPSILON);
        assertEquals(
                "Glic Actor button opacity should be 1.0 when focused.",
                1.0f,
                mGlicActorButton.getOpacity(),
                MathUtils.EPSILON);
        assertEquals(
                "Glic Actor button clickable threshold should be 1.0 when focused.",
                1.0f,
                mGlicActorButton.getClickableOpacityThreshold(),
                MathUtils.EPSILON);

        // Unfocused state in multi-window mode
        mCoordinator.updateGlicButtonOpacity(
                /* isInMultiWindowMode= */ true, /* isTopResumedActivity= */ false);
        assertEquals(
                "Glic button opacity should be 0.65 when unfocused in multi-window mode.",
                0.65f,
                mGlicButton.getOpacity(),
                MathUtils.EPSILON);
        assertEquals(
                "Glic button clickable threshold should be 0.65 when unfocused.",
                0.65f,
                mGlicButton.getClickableOpacityThreshold(),
                MathUtils.EPSILON);
        assertEquals(
                "Glic Actor button opacity should be 0.65 when unfocused.",
                0.65f,
                mGlicActorButton.getOpacity(),
                MathUtils.EPSILON);
        assertEquals(
                "Glic Actor button clickable threshold should be 0.65 when unfocused.",
                0.65f,
                mGlicActorButton.getClickableOpacityThreshold(),
                MathUtils.EPSILON);

        // Unfocused state in fullscreen mode
        mCoordinator.updateGlicButtonOpacity(
                /* isInMultiWindowMode= */ false, /* isTopResumedActivity= */ false);
        assertEquals(
                "Glic button opacity should be 1.0 when unfocused in fullscreen mode.",
                1.0f,
                mGlicButton.getOpacity(),
                MathUtils.EPSILON);
        assertEquals(
                "Glic button clickable threshold should be 1.0 in fullscreen mode.",
                1.0f,
                mGlicButton.getClickableOpacityThreshold(),
                MathUtils.EPSILON);
        assertEquals(
                "Glic Actor button opacity should be 1.0 when unfocused in fullscreen mode.",
                1.0f,
                mGlicActorButton.getOpacity(),
                MathUtils.EPSILON);
        assertEquals(
                "Glic Actor button clickable threshold should be 1.0 in fullscreen mode.",
                1.0f,
                mGlicActorButton.getClickableOpacityThreshold(),
                MathUtils.EPSILON);
    }

    @Test
    public void testGlicActorButtonWidth_NoText_DesktopDensity() {
        doTestButtonWidthNoText(/* isActor= */ true, /* isDesktopDensity= */ true);
    }

    @Test
    public void testGlicActorButtonWidth_NoText_NonDesktopDensity() {
        doTestButtonWidthNoText(/* isActor= */ true, /* isDesktopDensity= */ false);
    }

    @Test
    public void testGlicButtons_VisibleInIncognito() {
        // Setup an active actor task so shouldGlicActorBeVisible() would normally return true.
        mCoordinator.getGlicSplitButtonDelegateForTesting().showGlicActorTaskIcon();
        assertTrue("Glic button should be visible initially.", mCoordinator.shouldGlicBeVisible());
        assertTrue(
                "Glic Actor button should be visible initially when tasks are active.",
                mCoordinator.shouldGlicActorBeVisible());

        mIsIncognito = true;
        mCoordinator.onTabModelSwitched(true);

        assertTrue(
                "Glic primary button should be visible even when supplier indicates incognito"
                        + " window.",
                mCoordinator.shouldGlicBeVisible());
        assertFalse(
                "Glic Actor button should NOT be visible in incognito window, even with active"
                        + " tasks.",
                mCoordinator.shouldGlicActorBeVisible());
    }

    @Test
    public void testOnTabModelSwitched() {
        // 1. Trigger the nudge in normal mode.
        mCoordinator
                .getGlicSplitButtonDelegateForTesting()
                .onTriggerGlicNudgeUi("Glic Nudge Text", "", "");

        // Verify initial state.
        assertEquals(
                "Glic button text should match nudge text.",
                "Glic Nudge Text",
                mGlicButton.getText());
        assertTrue("Dismiss button should be visible.", mGlicDismissButton.isVisible());

        int initialTint = mGlicButton.getTint();
        int initialBgTint = mGlicButton.getBackgroundTint();

        // 2. Switch to incognito mode.
        mIsIncognito = true;
        mCoordinator.onTabModelSwitched(true);

        // Verify that:
        // - Glic button text is reset to default in incognito mode.
        assertEquals(
                "Glic button text should be restored to default in incognito mode.",
                mActivity.getString(R.string.glic_button_entrypoint_ask_gemini_label),
                mGlicButton.getText());
        // - Dismiss nudge button is hidden in incognito mode.
        assertFalse(
                "Glic dismiss nudge button should be hidden in incognito mode.",
                mGlicDismissButton.isVisible());
        // - Tints are updated for incognito mode.
        assertTrue("Tint should change in incognito mode.", initialTint != mGlicButton.getTint());
        assertTrue(
                "Background tint should change in incognito mode.",
                initialBgTint != mGlicButton.getBackgroundTint());

        // 3. Switch back to normal mode.
        mIsIncognito = false;
        mCoordinator.onTabModelSwitched(false);

        // Verify that:
        // - Glic button text is restored to nudge text when returning to normal mode.
        assertEquals(
                "Glic button text should be restored to nudge text.",
                "Glic Nudge Text",
                mGlicButton.getText());
        // - Dismiss nudge button is visible again when returning to normal mode.
        assertTrue("Dismiss button should be visible again.", mGlicDismissButton.isVisible());
        // - Tints are restored.
        assertEquals("Tint should be restored.", initialTint, mGlicButton.getTint());
        assertEquals(
                "Background tint should be restored.",
                initialBgTint,
                mGlicButton.getBackgroundTint());
    }

    @Test
    public void testOnTabModelSwitched_DismissesActivityHubMenu() {
        GlicSplitButtonDelegate delegate = mCoordinator.getGlicSplitButtonDelegateForTesting();
        delegate.showActivityListBubble(
                Collections.singletonList(
                        GlicActivityRowData.forConversation(
                                "conv-1",
                                "Background chat",
                                /* subtitle= */ "",
                                GlicActivityIcon.CHAT_SPARK,
                                /* isHighlighted= */ false)));
        assertTrue("Activity Hub menu should be showing.", mCoordinator.isMenuShowing());

        mIsIncognito = true;
        mCoordinator.onTabModelSwitched(/* incognito= */ true);

        assertFalse(
                "Activity Hub menu should be dismissed when tab model switches.",
                mCoordinator.isMenuShowing());
        assertFalse(
                "Glic Actor button should not remain highlighted after menu dismissal.",
                mGlicActorButton.isHighlighted());
    }

    @Test
    public void testGlicButtons_HiddenWhenSidePanelNotShowable() {
        assertTrue("Glic button should be visible initially.", mCoordinator.shouldGlicBeVisible());

        when(mSideUiStateProvider.canShowSideUi(SideUiId.SIDE_PANEL)).thenReturn(false);

        // Notify observer of updates
        ArgumentCaptor<SideUiObserver> observerCaptor =
                ArgumentCaptor.forClass(SideUiObserver.class);
        verify(mSideUiStateProvider).addObserver(observerCaptor.capture());
        observerCaptor
                .getValue()
                .onShowableSideUisUpdated(
                        new SideUiShowability(Set.of(), Set.of(SideUiId.SIDE_PANEL)));

        assertFalse(
                "Glic button should be hidden when side panel is not showable.",
                mCoordinator.shouldGlicBeVisible());
        assertFalse(
                "Glic Actor button should also be hidden when side panel is not showable.",
                mCoordinator.shouldGlicActorBeVisible());
    }

    @Test
    public void testStandardClick_TrailingButtons() {
        showGlicActorButton();
        assertNotNull("Glic Actor button should be created.", mGlicActorButton);

        // 1. Test click routing on Glic Button coordinates
        float glicX = mGlicButton.getDrawX() + mGlicButton.getWidth() / 2;
        float glicY = mGlicButton.getDrawY() + mGlicButton.getHeight() / 2;
        boolean glicHandled = mCoordinator.click(0L, glicX, glicY, 0, 0);
        assertTrue("Click on Glic coordinates should be handled.", glicHandled);
        verify(mGlicClickHandler, Mockito.times(1))
                .onClick(
                        /* preventClose= */ false,
                        GlicKeyedService.GlicInvocationSource.TOP_CHROME_BUTTON);

        // 2. Test click routing on Glic Actor Button coordinates
        float actorX = mGlicActorButton.getDrawX() + mGlicActorButton.getWidth() / 2;
        float actorY = mGlicActorButton.getDrawY() + mGlicActorButton.getHeight() / 2;
        boolean actorHandled = mCoordinator.click(0L, actorX, actorY, 0, 0);
        assertTrue("Click on Glic Actor coordinates should be handled.", actorHandled);
    }

    @Test
    public void testOnDown_TrailingButtons() {
        assertNotNull("Glic button should be created.", mGlicButton);
        showGlicActorButton();
        assertNotNull("Glic Actor button should be created.", mGlicActorButton);

        // 1. Simulate tactile touch-down on Glic button
        float glicX = mGlicButton.getDrawX() + mGlicButton.getWidth() / 2;
        float glicY = mGlicButton.getDrawY() + mGlicButton.getHeight() / 2;
        boolean glicPressed = mCoordinator.onDown(glicX, glicY, 0);
        assertTrue("Touch down on Glic coordinates should be handled.", glicPressed);
        assertTrue("Glic button should be pressed.", mGlicButton.isPressed());

        // 2. Simulate tactile touch-down on Glic Actor button
        float actorX = mGlicActorButton.getDrawX() + mGlicActorButton.getWidth() / 2;
        float actorY = mGlicActorButton.getDrawY() + mGlicActorButton.getHeight() / 2;
        boolean actorPressed = mCoordinator.onDown(actorX, actorY, 0);
        assertTrue("Touch down on Glic Actor coordinates should be handled.", actorPressed);
        assertTrue("Glic Actor button should be pressed.", mGlicActorButton.isPressed());
    }

    @Test
    public void testHoverLifecycle_TrailingButtons() {
        assertNotNull("Glic button should be created.", mGlicButton);
        showGlicActorButton();
        assertNotNull("Glic Actor button should be created.", mGlicActorButton);

        float glicX = mGlicButton.getDrawX() + mGlicButton.getWidth() / 2;
        float glicY = mGlicButton.getDrawY() + mGlicButton.getHeight() / 2;
        float actorX = mGlicActorButton.getDrawX() + mGlicActorButton.getWidth() / 2;
        float actorY = mGlicActorButton.getDrawY() + mGlicActorButton.getHeight() / 2;

        // 1. Pointer moves into Glic primary bounds
        boolean handled1 = mCoordinator.onHoverEvent(glicX, glicY);
        assertTrue("Hovering Glic should be handled.", handled1);
        assertTrue("Glic should be in hovered state.", mGlicButton.isHovered());
        assertFalse("Glic Actor should not be hovered yet.", mGlicActorButton.isHovered());
        verify(mRenderHost, Mockito.atLeastOnce()).requestRender();
        Mockito.clearInvocations(mRenderHost);

        // 2. Pointer sweeps over onto Companion Actor bounds directly
        boolean handled2 = mCoordinator.onHoverEvent(actorX, actorY);
        assertTrue("Hovering Glic Actor bounds should be handled.", handled2);
        assertFalse("Glic should clear hover state.", mGlicButton.isHovered());
        assertTrue("Glic Actor should acquire hover state.", mGlicActorButton.isHovered());
        verify(mRenderHost, Mockito.atLeastOnce()).requestRender();
        Mockito.clearInvocations(mRenderHost);

        // 3. Pointer completely leaves the trailing buttons area
        mCoordinator.onHoverExit();
        assertFalse("Glic should remain unhovered.", mGlicButton.isHovered());
        assertFalse(
                "Glic Actor hover state must reset to false upon exit.",
                mGlicActorButton.isHovered());
        verify(mRenderHost, Mockito.atLeastOnce()).requestRender();
    }

    @Test
    public void testGlicButtonsAnimations() {
        assertNotNull("Glic button should be created.", mGlicButton);
        assertNotNull("Glic Actor button should be created.", mGlicActorButton);

        // Create a unified spy of the coordinator for sequential transition verification
        StripLayoutTrailingButtonsCoordinator coordinatorSpy = Mockito.spy(mCoordinator);

        // 1. Test Glic Button Expansion Transition (Simulating contextual cueing nudge)
        coordinatorSpy.setNudgeLabelForTesting("Glic Nudge");
        Mockito.verify(coordinatorSpy, Mockito.atLeastOnce())
                .startAnimations(mAnimatorsListCaptor.capture(), Mockito.any());
        assertEquals(
                "Glic button expansion should queue 3 animators concurrently (width, opacity,"
                        + " dismiss slide).",
                3,
                mAnimatorsListCaptor.getValue().size());

        Mockito.clearInvocations(coordinatorSpy);

        // 2. Test Glic Button Shrink/Collapse Transition (Simulating contextual cueing nudge
        // dismissal)
        coordinatorSpy.setNudgeLabelForTesting(null);
        Mockito.verify(coordinatorSpy, Mockito.atLeastOnce())
                .startAnimations(mAnimatorsListCaptor.capture(), Mockito.any());
        assertEquals(
                "Glic button shrink transition should queue 2 animators concurrently (width,"
                        + " opacity).",
                2,
                mAnimatorsListCaptor.getValue().size());

        Mockito.clearInvocations(coordinatorSpy);

        // 3. Test Glic Actor Button Expansion Transition (Simulating actor task nudge)
        showGlicActorButton();
        coordinatorSpy.setActorNudgeLabelForTesting("Tasks need attention");
        Mockito.verify(coordinatorSpy, Mockito.atLeastOnce())
                .startAnimations(mAnimatorsListCaptor.capture(), Mockito.any());
        assertEquals(
                "Glic Actor button expansion should queue 2 animators concurrently (width,"
                        + " opacity).",
                2,
                mAnimatorsListCaptor.getValue().size());
    }

    @Test
    public void testGlicActorButton_RapidChevronNoneChevronTransitionCancelsAnimatorSet() {
        GlicSplitButtonDelegate delegate = mCoordinator.getGlicSplitButtonDelegateForTesting();
        delegate.updateSplitButtonUi(
                SecondaryAction.CHEVRON, SecondaryIcon.NONE, /* secondaryLabel= */ "");
        ShadowLooper.idleMainLooper();
        assertTrue(mGlicActorButton.isVisible());

        // Start an animated hide (NONE) with testing mode off so the shrink AnimatorSet stays
        // in flight with its hide endAction.
        CompositorAnimationHandler.setTestingMode(false);
        delegate.updateSplitButtonUi(
                SecondaryAction.NONE, SecondaryIcon.NONE, /* secondaryLabel= */ "");
        AnimatorSet shrinkAnimatorSet = mCoordinator.getGlicActorButtonAnimatorSetForTesting();
        assertNotNull("Shrink AnimatorSet should be tracked while running.", shrinkAnimatorSet);
        assertTrue("Shrink AnimatorSet should still be running.", shrinkAnimatorSet.isRunning());
        AtomicBoolean shrinkCanceled = new AtomicBoolean();
        shrinkAnimatorSet.addListener(
                new AnimatorListenerAdapter() {
                    @Override
                    public void onAnimationCancel(Animator animation) {
                        shrinkCanceled.set(true);
                    }
                });

        // Rapidly transition back to CHEVRON before the shrink finishes.
        delegate.updateSplitButtonUi(
                SecondaryAction.CHEVRON, SecondaryIcon.NONE, /* secondaryLabel= */ "");
        assertTrue(
                "Enclosing shrink AnimatorSet should be canceled on rapid transition.",
                shrinkCanceled.get());
        assertFalse(
                "Canceled shrink AnimatorSet should stop running.", shrinkAnimatorSet.isRunning());
        assertTrue(
                "Stale hide endAction must not hide the actor button.",
                mGlicActorButton.isVisible());

        AnimatorSet expandAnimatorSet = mCoordinator.getGlicActorButtonAnimatorSetForTesting();
        assertNotNull("New CHEVRON AnimatorSet should be tracked.", expandAnimatorSet);
        assertNotSame(shrinkAnimatorSet, expandAnimatorSet);
        assertTrue(expandAnimatorSet.isRunning());

        expandAnimatorSet.end();
        assertTrue(
                "Actor button should remain visible after transition completes.",
                mGlicActorButton.isVisible());
        assertEquals(1.0f, mGlicActorButton.getOpacity(), MathUtils.EPSILON);
        assertNull(
                "Completed AnimatorSet reference should be cleared.",
                mCoordinator.getGlicActorButtonAnimatorSetForTesting());
    }

    @Test
    public void testNonAnimatedUpdate_CancelsActorAnimatorSetOnlyWhenTargetWidthDiffers() {
        GlicSplitButtonDelegate delegate = mCoordinator.getGlicSplitButtonDelegateForTesting();
        delegate.updateSplitButtonUi(
                SecondaryAction.CHEVRON, SecondaryIcon.NONE, /* secondaryLabel= */ "");
        ShadowLooper.idleMainLooper();
        assertTrue(mGlicActorButton.isVisible());

        // Start an animated expansion to TEXT with testing mode off so the AnimatorSet stays
        // in flight.
        CompositorAnimationHandler.setTestingMode(false);
        delegate.updateSplitButtonUi(
                SecondaryAction.TEXT, SecondaryIcon.CHAT_SPARK, "Response ready");
        AnimatorSet runningSet = mCoordinator.getGlicActorButtonAnimatorSetForTesting();
        assertNotNull("Expansion AnimatorSet should be tracked while running.", runningSet);
        assertTrue(runningSet.isRunning());
        AtomicBoolean canceled = new AtomicBoolean();
        runningSet.addListener(
                new AnimatorListenerAdapter() {
                    @Override
                    public void onAnimationCancel(Animator animation) {
                        canceled.set(true);
                    }
                });

        // A non-animated update with the same target width preserves the in-flight AnimatorSet.
        mCoordinator.updateTrailingButtons();
        assertFalse(
                "AnimatorSet should continue smoothly when target width matches.", canceled.get());
        assertSame(runningSet, mCoordinator.getGlicActorButtonAnimatorSetForTesting());
        assertTrue(runningSet.isRunning());

        // Shrinking available space changes the target actor width (text collapses), so the
        // non-animated update cancels and clears the enclosing AnimatorSet.
        float minTextWidth =
                mCoordinator.calculateMinRequiredWidthForGlicButton(
                        "Response ready", /* showDismissButton= */ false);
        onSizeChanged(minTextWidth - 1.f);
        assertTrue(
                "Enclosing AnimatorSet should be canceled when non-animated target width differs.",
                canceled.get());
        assertFalse(runningSet.isRunning());
        assertNull(mCoordinator.getGlicActorButtonAnimatorSetForTesting());
    }

    @Test
    public void testGlicButtonCheckClickedOrHovered_OnDismissButton() {
        showGlicButton();
        mGlicDismissButton.setVisible(true);
        mGlicDismissButton.setOpacity(1.0f);

        // Configure positions of the Glic button and its nested close button
        mGlicButton.setDrawX(100.f);
        mGlicButton.setDrawY(0.f);
        mGlicButton.setWidth(100.f);
        mGlicButton.setHeight(40.f);

        mGlicDismissButton.setDrawX(180.f);
        mGlicDismissButton.setDrawY(10.f);
        mGlicDismissButton.setWidth(20.f);
        mGlicDismissButton.setHeight(20.f);

        // 1. Verify that a touch on the close button returns false for the main Glic button
        assertFalse(
                "Glic button should not claim touch inside the close button boundaries.",
                mGlicButton.checkClickedOrHovered(190.f, 20.f));

        // 2. Verify that a touch outside the close button but inside the Glic button returns true
        assertTrue(
                "Glic button should claim touch inside its main body boundaries.",
                mGlicButton.checkClickedOrHovered(120.f, 20.f));

        // 3. Verify that the coordinator still registers a hover when touching the close button
        assertTrue(
                "Coordinator should register hover when touching the close button.",
                mCoordinator.checkClickedOrHovered(190.f, 20.f));
    }

    @Test
    public void testGetTrailingButtonsWidthWithPadding() {
        // 1. No buttons visible.
        mCoordinator.setGlicButtonVisible(false);
        assertEquals(
                "Width should be 0 when no buttons visible.",
                0.0f,
                mCoordinator.getTrailingButtonsWidthWithPadding(),
                0.0);

        // 2. MSB only (Tablet desired touch target = 48).
        showModelSelectorButton();
        assertEquals(
                "Width should match MSB touch target size on tablet.",
                48.0f,
                mCoordinator.getTrailingButtonsWidthWithPadding(),
                0.0);

        // 3. MSB (48) + Glic (width(42) + startSlop(4) + endSlop(6)) = 100.
        showGlicButton();
        assertEquals(
                "Width should match MSB + Glic.",
                100.0f,
                mCoordinator.getTrailingButtonsWidthWithPadding(),
                0.0);

        // 4. MSB (48) + Glic (52) + gap(2) + Actor(42) = 144.
        showGlicActorButton();
        assertEquals(
                "Width should match MSB + Glic + Actor with gap.",
                144.0f,
                mCoordinator.getTrailingButtonsWidthWithPadding(),
                0.0);

        // 5. Desktop density (MSB touch target shrinks to 32).
        DeviceInfo.setIsDesktopForTesting(true);
        mCoordinator.setGlicButtonVisible(false);
        mCoordinator.setGlicActorButtonVisible(false, /* animate= */ false);
        assertEquals(
                "Width should match MSB touch target size on desktop.",
                32.0f,
                mCoordinator.getTrailingButtonsWidthWithPadding(),
                0.0);
    }

    @Test
    public void testSetGlicPanelIsOpen_notifiesObserver() {
        GlicSplitButtonDelegate splitButtonDelegate =
                mCoordinator.getGlicSplitButtonDelegateForTesting();
        assertNotNull("Split button delegate should be created.", splitButtonDelegate);

        // Open the panel.
        splitButtonDelegate.setGlicPanelIsOpen(true);
        verify(mGlicPanelStateObserver).onResult(true);

        // Close the panel.
        splitButtonDelegate.setGlicPanelIsOpen(false);
        verify(mGlicPanelStateObserver).onResult(false);
    }

    // =========================================================================================
    // Private Helper Methods
    // =========================================================================================

    private void showGlicButton() {
        mCoordinator.setGlicButtonVisible(true);
        mGlicButton.setWidth(getDimensionDp(mActivity, R.dimen.tab_strip_glic_button_bg_width));
        mGlicButton.setOpacity(1.0f);
        mCoordinator.updateButtonPositions();
    }

    private void showGlicActorButton() {
        mCoordinator.setIsActorTaskIconVisibleForTesting(true);
        mCoordinator.setGlicActorButtonVisible(true, /* animate= */ false);
        mGlicActorButton.setWidth(
                getDimensionDp(mActivity, R.dimen.tab_strip_glic_button_bg_width));
        mGlicActorButton.setOpacity(1.0f);
        mCoordinator.updateButtonPositions();
    }

    private void showModelSelectorButton() {
        mModelSelectorButton.setVisible(true);
        mModelSelectorButton.setOpacity(1.0f);
        mCoordinator.updateButtonPositions();
    }

    private void doTestButtonWidthNoText(boolean isActor, boolean isDesktopDensity) {
        DeviceInfo.setIsDesktopForTesting(isDesktopDensity);
        initializeCoordinator();
        if (isActor) {
            showGlicActorButton();
        }
        TintedCompositorTextButton button = isActor ? mGlicActorButton : mGlicButton;
        assertNotNull("Button should be created.", button);

        // Collapse text on narrow screen.
        float minCondensedWidth =
                mCoordinator.calculateMinRequiredWidthForGlicButton(
                        /* text= */ null, /* showDismissButton= */ false);
        onSizeChanged(minCondensedWidth);

        float expectedWidth =
                isDesktopDensity
                        ? getDimensionDp(mActivity, R.dimen.tab_strip_button_bg_size)
                        : getDimensionDp(mActivity, R.dimen.tab_strip_glic_button_bg_width);
        String densityDesc = isDesktopDensity ? "desktop" : "non-desktop";
        assertEquals(
                "Button width without text should match expected width on "
                        + densityDesc
                        + " density.",
                expectedWidth,
                button.getWidth(),
                MathUtils.EPSILON);
    }
}
