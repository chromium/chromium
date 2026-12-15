// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.findinpage;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.animation.Animator;
import android.app.Activity;
import android.transition.ChangeBounds;
import android.transition.Transition;
import android.util.ArrayMap;
import android.view.KeyEvent;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup.MarginLayoutParams;
import android.widget.FrameLayout;

import org.jni_zero.JniUniquePtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.AnchorSide;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.HeightType;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiSpecs;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiSpecs.SideUiSize;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.UiUpdateRequest;
import org.chromium.chrome.browser.ui.side_ui.SideUiStateProvider;
import org.chromium.components.find_in_page.FindInPageBridge;
import org.chromium.components.find_in_page.FindInPageBridgeJni;
import org.chromium.components.find_in_page.SelectionAction;
import org.chromium.content_public.browser.ViewFocusChangeSuppression;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.base.EventForwarder;
import org.chromium.ui.base.LocalizationUtils;
import org.chromium.ui.base.UiAndroidFeatures;
import org.chromium.ui.base.WindowAndroid;

import java.util.Map;

/** Unit tests for {@link FindToolbarTablet}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(qualifiers = "sw600dp")
public class FindToolbarTabletUnitTest {
    private static final int SIDE_UI_WIDTH_PX = 250;
    private static final int POPUP_WIDTH_PX = 100;
    private static final int POPUP_HEIGHT_PX = 50;
    private static final int HTS_TOOLBAR_BOTTOM_PX = 96;
    private static final int VT_TOOLBAR_BOTTOM_PX = 56;

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private SideUiStateProvider mSideUiStateProvider;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private Tab mTab;
    @Mock private WebContents mWebContents;
    @Mock private EventForwarder mEventForwarder;
    @Mock private ViewFocusChangeSuppression mViewFocusChangeSuppression;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private KeyboardVisibilityDelegate mKeyboardDelegate;
    @Mock private BrowserControlsStateProvider mBrowserControlsStateProvider;
    @Mock private FindInPageBridge.Natives mFindInPageBridgeJni;

    private ActivityController<Activity> mActivityController;
    private View mAnchorView;
    private FindToolbarTablet mFindToolbarTablet;
    private int mBaseMarginEndPx;
    private int mYInsetPx;

    @Before
    public void setUp() {
        LocalizationUtils.setRtlForTesting(false);

        mActivityController = Robolectric.buildActivity(Activity.class).setup();
        Activity activity = mActivityController.get();
        activity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mAnchorView = new View(activity);

        mFindToolbarTablet =
                (FindToolbarTablet)
                        LayoutInflater.from(activity).inflate(R.layout.find_toolbar, null);
        mBaseMarginEndPx =
                activity.getResources()
                        .getDimensionPixelOffset(R.dimen.find_in_page_popup_margin_end);
        mYInsetPx = (int) (activity.getResources().getDisplayMetrics().density * 8.f);
        MarginLayoutParams layoutParams =
                new FrameLayout.LayoutParams(POPUP_WIDTH_PX, POPUP_HEIGHT_PX);
        layoutParams.setMarginEnd(mBaseMarginEndPx);
        mFindToolbarTablet.setLayoutParams(layoutParams);

        mFindToolbarTablet.setTabModelSelector(mTabModelSelector);
        mFindToolbarTablet.setWindowAndroid(mWindowAndroid);
    }

    @After
    public void tearDown() {
        mFindToolbarTablet.destroy();
        LocalizationUtils.setRtlForTesting(false);
    }

    // Horizontal Margin (Margin End) Tests

    @Test
    public void testOnSideUiSpecsChangeStarted_rightAnchorWebContentsHeightType_ltr() {
        SideUiSpecs specs = createSideUiSpecs(SIDE_UI_WIDTH_PX, HeightType.WEB_CONTENTS);

        mFindToolbarTablet.onSideUiSpecsChangeStarted(
                specs, UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));

        MarginLayoutParams lp = (MarginLayoutParams) mFindToolbarTablet.getLayoutParams();
        assertEquals(mBaseMarginEndPx + SIDE_UI_WIDTH_PX, lp.getMarginEnd());
    }

    @Test
    public void testOnSideUiSpecsChangeStarted_leftAnchorWebContentsHeightType_rtl() {
        LocalizationUtils.setRtlForTesting(true);
        Map<@AnchorSide Integer, SideUiSize> map = new ArrayMap<>();
        map.put(AnchorSide.LEFT, new SideUiSize(SIDE_UI_WIDTH_PX, HeightType.WEB_CONTENTS));
        SideUiSpecs specs = new SideUiSpecs(map);

        mFindToolbarTablet.onSideUiSpecsChangeStarted(
                specs, UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));

        MarginLayoutParams lp = (MarginLayoutParams) mFindToolbarTablet.getLayoutParams();
        assertEquals(mBaseMarginEndPx + SIDE_UI_WIDTH_PX, lp.getMarginEnd());
    }

    @Test
    public void testOnSideUiSpecsChangeStarted_bothSidesWebContentsHeightType_ltr() {
        Map<@AnchorSide Integer, SideUiSize> map = new ArrayMap<>();
        map.put(AnchorSide.LEFT, new SideUiSize(200, HeightType.WEB_CONTENTS));
        map.put(AnchorSide.RIGHT, new SideUiSize(SIDE_UI_WIDTH_PX, HeightType.WEB_CONTENTS));
        SideUiSpecs specs = new SideUiSpecs(map);

        mFindToolbarTablet.onSideUiSpecsChangeStarted(
                specs, UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));

        MarginLayoutParams lp = (MarginLayoutParams) mFindToolbarTablet.getLayoutParams();
        // In LTR, only the right-anchored side UI contributes to marginEnd.
        assertEquals(mBaseMarginEndPx + SIDE_UI_WIDTH_PX, lp.getMarginEnd());
    }

    @Test
    public void testOnSideUiSpecsChangeStarted_rightAnchorWebContentsHeightType_rtl() {
        LocalizationUtils.setRtlForTesting(true);
        SideUiSpecs specs = createSideUiSpecs(SIDE_UI_WIDTH_PX, HeightType.WEB_CONTENTS);

        mFindToolbarTablet.onSideUiSpecsChangeStarted(
                specs, UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));

        MarginLayoutParams lp = (MarginLayoutParams) mFindToolbarTablet.getLayoutParams();
        // In RTL, the end edge is on the left, so a right-anchored panel does not add marginEnd.
        assertEquals(mBaseMarginEndPx, lp.getMarginEnd());
    }

    @Test
    public void testOnSideUiSpecsChangeStarted_toolbarHeightType() {
        SideUiSpecs specs = createSideUiSpecs(SIDE_UI_WIDTH_PX, HeightType.TOOLBAR);

        mFindToolbarTablet.onSideUiSpecsChangeStarted(
                specs, UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));

        // Toolbar height type should NOT add margin to FindToolbarTablet because
        // ToolbarControlContainer already offsets itself.
        MarginLayoutParams lp = (MarginLayoutParams) mFindToolbarTablet.getLayoutParams();
        assertEquals(mBaseMarginEndPx, lp.getMarginEnd());
    }

    @Test
    public void testOnSideUiSpecsChangeStarted_closed() {
        SideUiSpecs specs = createSideUiSpecs(0, HeightType.NOT_APPLICABLE);

        mFindToolbarTablet.onSideUiSpecsChangeStarted(
                specs, UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));

        MarginLayoutParams lp = (MarginLayoutParams) mFindToolbarTablet.getLayoutParams();
        assertEquals(mBaseMarginEndPx, lp.getMarginEnd());
    }

    // Vertical Margin (Top Margin) Tests

    @Test
    public void testTopMargin_withHorizontalTabStrip() {
        setUpCurrentTab();
        mAnchorView.layout(0, 0, 0, HTS_TOOLBAR_BOTTOM_PX);
        mFindToolbarTablet.setAnchorView(mAnchorView);
        mFindToolbarTablet.setVisibility(View.GONE);
        mFindToolbarTablet.handleActivate();

        MarginLayoutParams lp = (MarginLayoutParams) mFindToolbarTablet.getLayoutParams();
        assertEquals(HTS_TOOLBAR_BOTTOM_PX - mYInsetPx, lp.topMargin);
    }

    @Test
    public void testTopMargin_withVerticalTabs() {
        setUpCurrentTab();
        mAnchorView.layout(0, 0, 0, VT_TOOLBAR_BOTTOM_PX);
        mFindToolbarTablet.setAnchorView(mAnchorView);
        mFindToolbarTablet.setVisibility(View.GONE);
        mFindToolbarTablet.handleActivate();

        MarginLayoutParams lp = (MarginLayoutParams) mFindToolbarTablet.getLayoutParams();
        assertEquals(VT_TOOLBAR_BOTTOM_PX - mYInsetPx, lp.topMargin);
    }

    @Test
    public void testTopMarginAndSideUi_withVerticalTabs() {
        setUpCurrentTab();
        // Vertical Tabs suppresses HTS (height = 56px) and opens on LEFT anchor side in LTR.
        mAnchorView.layout(0, 0, 0, VT_TOOLBAR_BOTTOM_PX);
        mFindToolbarTablet.setAnchorView(mAnchorView);

        Map<@AnchorSide Integer, SideUiSize> map = new ArrayMap<>();
        map.put(AnchorSide.LEFT, new SideUiSize(SIDE_UI_WIDTH_PX, HeightType.WEB_CONTENTS));
        SideUiSpecs vtSpecs = new SideUiSpecs(map);

        mFindToolbarTablet.onSideUiSpecsChangeStarted(
                vtSpecs, UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));
        mFindToolbarTablet.setVisibility(View.GONE);
        mFindToolbarTablet.handleActivate();

        MarginLayoutParams lp = (MarginLayoutParams) mFindToolbarTablet.getLayoutParams();
        assertEquals(VT_TOOLBAR_BOTTOM_PX - mYInsetPx, lp.topMargin);
        // VT on the left does not add margin to the end (right) in LTR.
        assertEquals(mBaseMarginEndPx, lp.getMarginEnd());
    }

    @Test
    public void testTopMargin_nullAnchorView() {
        setUpCurrentTab();
        mFindToolbarTablet.setAnchorView(null);
        mFindToolbarTablet.setVisibility(View.GONE);
        mFindToolbarTablet.handleActivate();

        MarginLayoutParams lp = (MarginLayoutParams) mFindToolbarTablet.getLayoutParams();
        assertEquals(0, lp.topMargin);
    }

    // Transition Animation Tests

    @Test
    public void testOnPreSideUiSpecsChange_visibleReturnsChangeBounds() {
        mFindToolbarTablet.setVisibility(View.VISIBLE);
        SideUiSpecs specs = createSideUiSpecs(SIDE_UI_WIDTH_PX, HeightType.WEB_CONTENTS);

        Transition transition =
                mFindToolbarTablet.onPreSideUiSpecsChange(
                        specs,
                        UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));

        assertNotNull(transition);
        assertEquals(ChangeBounds.class, transition.getClass());
    }

    @Test
    public void testOnPreSideUiSpecsChange_goneReturnsNull() {
        mFindToolbarTablet.setVisibility(View.GONE);
        SideUiSpecs specs = createSideUiSpecs(SIDE_UI_WIDTH_PX, HeightType.WEB_CONTENTS);

        Transition transition =
                mFindToolbarTablet.onPreSideUiSpecsChange(
                        specs,
                        UiUpdateRequest.getRequestForTesting(/* suppressAnimations= */ true));

        assertNull(transition);
    }

    // Observer & Lifecycle Tests

    @Test
    public void testSetSideUiStateProvider_attachesAndDetachesObserver() {
        when(mSideUiStateProvider.getCurrentSideUiSpecs())
                .thenReturn(createSideUiSpecs(0, HeightType.NOT_APPLICABLE));

        mFindToolbarTablet.setSideUiStateProvider(mSideUiStateProvider);
        verify(mSideUiStateProvider).addObserver(mFindToolbarTablet);

        mFindToolbarTablet.destroy();
        verify(mSideUiStateProvider).removeObserver(mFindToolbarTablet);
    }

    @Test
    @EnableFeatures(UiAndroidFeatures.ANDROID_UNIFIED_KEYBOARD_SHORTCUTS)
    public void testFindNext() {
        View otherView = setUpFindToolbarForInteraction("pitts");
        assertTrue(mFindToolbarTablet.mFindQuery.hasWindowFocus());

        // Hidden with restored query: activates, focuses input, and searches without showing
        // keyboard.
        assertFalse(mFindToolbarTablet.mFindQuery.hasFocus());
        mFindToolbarTablet.findNext(/* forward= */ false);
        assertEquals(View.VISIBLE, mFindToolbarTablet.getVisibility());
        assertTrue(mFindToolbarTablet.mFindQuery.hasFocus());
        verify(mKeyboardDelegate, never()).showKeyboard(any());
        verify(mKeyboardDelegate).hideKeyboard(mFindToolbarTablet.mFindQuery);
        verify(mFindInPageBridgeJni).startFinding(any(), eq("pitts"), eq(false), eq(false));
        verify(mFindInPageBridgeJni).activateFindInPageResultForAccessibility(any());

        // With unified shortcuts enabled, F3 on FindQuery bubbles up instead of being handled
        // locally, while Enter still triggers finding.
        clearInvocations(mFindInPageBridgeJni);
        assertFalse(
                mFindToolbarTablet.mFindQuery.onKeyDown(
                        KeyEvent.KEYCODE_F3,
                        new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_F3)));
        verify(mFindInPageBridgeJni, never())
                .startFinding(any(), anyString(), anyBoolean(), anyBoolean());
        assertTrue(
                mFindToolbarTablet.mFindQuery.onKeyDown(
                        KeyEvent.KEYCODE_ENTER,
                        new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ENTER)));
        verify(mFindInPageBridgeJni).startFinding(any(), eq("pitts"), eq(true), eq(false));

        // Shown with non-empty query: focuses input and steps forward while keeping the soft
        // keyboard hidden.
        otherView.requestFocus();
        assertFalse(mFindToolbarTablet.mFindQuery.hasFocus());
        clearInvocations(mFindInPageBridgeJni, mKeyboardDelegate);
        mFindToolbarTablet.findNext(/* forward= */ true);
        assertTrue(mFindToolbarTablet.mFindQuery.hasFocus());
        verify(mKeyboardDelegate, never()).showKeyboard(any());
        verify(mKeyboardDelegate).hideKeyboard(mFindToolbarTablet.mFindQuery);
        verify(mFindInPageBridgeJni).startFinding(any(), eq("pitts"), eq(true), eq(false));

        // Shown with empty query: focuses input and shows keyboard without starting a search.
        mFindToolbarTablet.setFindQuery("");
        mFindToolbarTablet.mFindQuery.clearFocus();
        clearInvocations(mFindInPageBridgeJni, mKeyboardDelegate);
        mFindToolbarTablet.findNext(/* forward= */ true);
        assertTrue(mFindToolbarTablet.mFindQuery.hasFocus());
        verify(mKeyboardDelegate).showKeyboard(mFindToolbarTablet.mFindQuery);
        verify(mFindInPageBridgeJni, never())
                .startFinding(any(), anyString(), anyBoolean(), anyBoolean());

        // Standard activate() restores text, focuses input, and shows keyboard without searching.
        mFindToolbarTablet.deactivate();
        clearInvocations(mFindInPageBridgeJni, mKeyboardDelegate);
        mFindToolbarTablet.activate();
        assertTrue(mFindToolbarTablet.mFindQuery.hasFocus());
        verify(mKeyboardDelegate).showKeyboard(mFindToolbarTablet.mFindQuery);
        verify(mFindInPageBridgeJni, never())
                .startFinding(any(), anyString(), anyBoolean(), anyBoolean());
    }

    @Test
    public void testCtrlEnter() {
        setUpFindToolbarForInteraction("link");
        mFindToolbarTablet.activate();
        ShadowLooper.idleMainLooper();
        clearInvocations(mFindInPageBridgeJni);

        // Ctrl+Shift+Enter steps backwards instead of closing/activating.
        assertTrue(
                dispatchToolbarKey(
                        KeyEvent.ACTION_DOWN,
                        KeyEvent.KEYCODE_ENTER,
                        KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON));
        assertEquals(View.VISIBLE, mFindToolbarTablet.getVisibility());
        verify(mFindInPageBridgeJni).startFinding(any(), eq("link"), eq(false), eq(false));
        verify(mFindInPageBridgeJni, never()).stopFinding(any(), anyInt());

        // Ctrl+Enter activates even when a non-query child holds focus and consumes key-up.
        mFindToolbarTablet.mFindNextButton.setEnabled(true);
        mFindToolbarTablet.mFindNextButton.setFocusable(true);
        mFindToolbarTablet.mFindNextButton.setFocusableInTouchMode(true);
        mFindToolbarTablet.mFindNextButton.requestFocus();
        assertTrue(mFindToolbarTablet.mFindNextButton.hasFocus());
        clearInvocations(mFindInPageBridgeJni);
        assertTrue(
                dispatchToolbarKey(
                        KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ENTER, KeyEvent.META_CTRL_ON));
        assertTrue(
                dispatchToolbarKey(
                        KeyEvent.ACTION_UP, KeyEvent.KEYCODE_ENTER, KeyEvent.META_CTRL_ON));
        assertEquals(View.GONE, mFindToolbarTablet.getVisibility());
        verify(mFindInPageBridgeJni).stopFinding(any(), eq(SelectionAction.ACTIVATE));
    }

    @Test
    public void testForwardPageScrollKeysToWebpage() {
        activateForScrollKeyTests();

        assertScrollKeyForwarded(KeyEvent.KEYCODE_DPAD_UP, 0);
        assertScrollKeyForwarded(KeyEvent.KEYCODE_DPAD_DOWN, 0);
        assertScrollKeyForwarded(KeyEvent.KEYCODE_PAGE_UP, 0);
        assertScrollKeyForwarded(KeyEvent.KEYCODE_PAGE_DOWN, 0);
        assertScrollKeyForwarded(KeyEvent.KEYCODE_MOVE_HOME, KeyEvent.META_CTRL_ON);
        assertScrollKeyForwarded(KeyEvent.KEYCODE_MOVE_END, KeyEvent.META_CTRL_ON);
        assertScrollKeyForwarded(
                KeyEvent.KEYCODE_DPAD_UP, KeyEvent.META_CTRL_ON | KeyEvent.META_ALT_ON);
        assertScrollKeyForwarded(
                KeyEvent.KEYCODE_DPAD_DOWN, KeyEvent.META_CTRL_ON | KeyEvent.META_ALT_ON);
    }

    @Test
    public void testForwardPageScrollKeys_ignoresNonScrollModifiers() {
        setUpFindToolbarForInteraction("");
        mFindToolbarTablet.activate();

        sendQueryKey(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_MOVE_HOME, 0);
        sendQueryKey(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_DPAD_DOWN, KeyEvent.META_SHIFT_ON);
        assertFalse(
                sendQueryKey(
                        KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_PAGE_DOWN, KeyEvent.META_CTRL_ON));
        verify(mWebContents, never()).clearFocusedElement();
        verify(mWebContents, never()).getEventForwarder();
    }

    @Test
    public void testForwardPageScrollKeys_tracksForwardedKeyReleases() {
        activateForScrollKeyTests();

        assertFalse(sendQueryKey(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_DPAD_UP, 0));
        verify(mWebContents, never()).clearFocusedElement();
        verify(mEventForwarder, never()).dispatchKeyEvent(any());

        assertTrue(
                sendQueryKey(
                        KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_MOVE_HOME, KeyEvent.META_CTRL_ON));
        assertTrue(sendQueryKey(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_MOVE_HOME, 0));
        assertFalse(sendQueryKey(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_MOVE_HOME, 0));
    }

    @Test
    public void testForwardPageScrollKeys_blockedAndClearedOnDeactivate() {
        activateForScrollKeyTests();

        assertTrue(sendQueryKey(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_DPAD_UP, 0));
        mFindToolbarTablet.deactivate();
        assertFalse(sendQueryKey(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_DPAD_UP, 0));
        mFindToolbarTablet.activate();
        assertFalse(sendQueryKey(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_DPAD_UP, 0));
    }

    @Test
    public void testForwardPageScrollKeys_blockedWhenInputSuppressed() {
        setUpFindToolbarForInteraction("");
        when(mWebContents.getOrSetUserData(eq(ViewFocusChangeSuppression.class), any()))
                .thenReturn(mViewFocusChangeSuppression);
        when(mViewFocusChangeSuppression.isSuppressed()).thenReturn(true);
        mFindToolbarTablet.activate();

        assertFalse(sendQueryKey(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_DPAD_UP, 0));
        verify(mWebContents, never()).clearFocusedElement();
        verify(mWebContents, never()).getEventForwarder();
    }

    private void setUpCurrentTab() {
        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);
        when(mTab.getWebContents()).thenReturn(mWebContents);
        when(mTab.isNativePage()).thenReturn(false);
    }

    private View setUpFindToolbarForInteraction(String previousFindText) {
        setUpCurrentTab();
        FindInPageBridgeJni.setInstanceForTesting(mFindInPageBridgeJni);
        when(mFindInPageBridgeJni.init(any(), any()))
                .thenAnswer(inv -> JniUniquePtr.createForTesting(1L));
        when(mFindInPageBridgeJni.getPreviousFindText(any())).thenReturn(previousFindText);
        when(mTabModelSelector.getCurrentTabModelSupplier())
                .thenReturn(ObservableSuppliers.createMonotonic());
        when(mWindowAndroid.getKeyboardDelegate()).thenReturn(mKeyboardDelegate);
        doAnswer(
                        inv -> {
                            inv.<Animator>getArgument(0).end();
                            return null;
                        })
                .when(mWindowAndroid)
                .startAnimationOverContent(any());

        Activity activity = mActivityController.get();
        FrameLayout root = new FrameLayout(activity);
        View otherView = new View(activity);
        otherView.setFocusable(true);
        otherView.setFocusableInTouchMode(true);
        root.addView(otherView);
        mFindToolbarTablet.setLayoutParams(
                new FrameLayout.LayoutParams(
                        FrameLayout.LayoutParams.MATCH_PARENT,
                        FrameLayout.LayoutParams.WRAP_CONTENT));
        root.addView(mFindToolbarTablet);
        activity.setContentView(root);
        mActivityController.windowFocusChanged(true);
        ShadowLooper.idleMainLooper();
        mFindToolbarTablet.setSecondaryUiContainer(root);
        mFindToolbarTablet.setBrowserControlsStateProvider(mBrowserControlsStateProvider);
        mFindToolbarTablet.setAnchorView(mAnchorView);
        return otherView;
    }

    private boolean dispatchToolbarKey(int action, int keyCode, int metaState) {
        return mFindToolbarTablet.dispatchKeyEvent(
                new KeyEvent(0, 0, action, keyCode, 0, metaState));
    }

    private void activateForScrollKeyTests() {
        setUpFindToolbarForInteraction("");
        when(mWebContents.getOrSetUserData(eq(ViewFocusChangeSuppression.class), any()))
                .thenReturn(mViewFocusChangeSuppression);
        when(mWebContents.getEventForwarder()).thenReturn(mEventForwarder);
        when(mEventForwarder.dispatchKeyEvent(any())).thenReturn(true);
        mFindToolbarTablet.activate();
    }

    private void assertScrollKeyForwarded(int keyCode, int metaState) {
        clearInvocations(mWebContents, mEventForwarder);
        KeyEvent down = new KeyEvent(0, 0, KeyEvent.ACTION_DOWN, keyCode, 0, metaState);
        KeyEvent up = new KeyEvent(0, 0, KeyEvent.ACTION_UP, keyCode, 0, metaState);
        assertTrue(mFindToolbarTablet.mFindQuery.onKeyDown(keyCode, down));
        assertTrue(mFindToolbarTablet.mFindQuery.onKeyUp(keyCode, up));
        InOrder order = inOrder(mWebContents, mEventForwarder);
        order.verify(mWebContents).clearFocusedElement();
        order.verify(mEventForwarder).dispatchKeyEvent(down);
        order.verify(mEventForwarder).dispatchKeyEvent(up);
        verify(mWebContents, times(1)).clearFocusedElement();
    }

    private boolean sendQueryKey(int action, int keyCode, int metaState) {
        KeyEvent event = new KeyEvent(0, 0, action, keyCode, 0, metaState);
        return action == KeyEvent.ACTION_DOWN
                ? mFindToolbarTablet.mFindQuery.onKeyDown(keyCode, event)
                : mFindToolbarTablet.mFindQuery.onKeyUp(keyCode, event);
    }

    private SideUiSpecs createSideUiSpecs(int rightWidth, @HeightType int rightHeightType) {
        Map<@AnchorSide Integer, SideUiSize> map = new ArrayMap<>();
        map.put(AnchorSide.RIGHT, new SideUiSize(rightWidth, rightHeightType));
        return new SideUiSpecs(map);
    }
}
