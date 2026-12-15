// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.ui.mojom.VirtualKeyboardMode;

/**
 * Unit tests for {@link VirtualKeyboardState}.
 *
 * <p>VirtualKeyboardLiveHeightOnceSettled is disabled for all tests, except for the tests that
 * enable it.
 */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures(ChromeFeatureList.VIRTUAL_KEYBOARD_LIVE_HEIGHT_ONCE_SETTLED)
public class VirtualKeyboardStateUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    // Reports a hidden keyboard with a settled inset and no animation, unless a test changes it.
    @Mock private VirtualKeyboardState.KeyboardStateProvider mKeyboardStateProvider;

    @Test
    public void testNewState_hasDefaultMode() {
        // Act: create a state.
        VirtualKeyboardState state = new VirtualKeyboardState();

        // Assert: the mode is the default, which does not resize the WebContents. No overlay
        // rect was sent yet, so the flag for an empty last overlay rect is set.
        assertEquals(VirtualKeyboardMode.RESIZES_VISUAL, state.getMode());
        assertTrue(state.isOutsetWebContentsMode());
        assertTrue(state.isLastOverlayRectEmpty());
    }

    @Test
    public void testSetMode_overlaysContent_isOutsetWebContentsMode() {
        // Arrange: a state with the default mode.
        VirtualKeyboardState state = new VirtualKeyboardState();

        // Act: set OVERLAYS_CONTENT.
        boolean changed = state.setMode(VirtualKeyboardMode.OVERLAYS_CONTENT);

        // Assert: the mode changed, and it does not resize the WebContents either.
        assertTrue(changed);
        assertEquals(VirtualKeyboardMode.OVERLAYS_CONTENT, state.getMode());
        assertTrue(state.isOutsetWebContentsMode());
    }

    @Test
    public void testSetMode_resizesContent_isNotOutsetWebContentsMode() {
        // Arrange: a state with the default mode.
        VirtualKeyboardState state = new VirtualKeyboardState();

        // Act: set RESIZES_CONTENT.
        boolean changed = state.setMode(VirtualKeyboardMode.RESIZES_CONTENT);

        // Assert: the mode changed, and it resizes the WebContents.
        assertTrue(changed);
        assertEquals(VirtualKeyboardMode.RESIZES_CONTENT, state.getMode());
        assertFalse(state.isOutsetWebContentsMode());
    }

    @Test
    public void testSetMode_newMode_clearsStableHeight() {
        // Arrange: a state with the default mode and a stable height of 900.
        VirtualKeyboardState state = new VirtualKeyboardState();
        clampWebContentsHeight(state, 900);

        // Act: set another mode that does not resize the WebContents.
        state.setMode(VirtualKeyboardMode.OVERLAYS_CONTENT);

        // Assert: the stable height is cleared. A height is not clamped to it while the keyboard
        // is visible.
        when(mKeyboardStateProvider.isKeyboardVisible()).thenReturn(true);
        assertEquals(950, clampWebContentsHeight(state, 950));
    }

    @Test
    public void testSetMode_sameMode_keepsStableHeight() {
        // Arrange: a state with the default mode and a stable height of 900.
        VirtualKeyboardState state = new VirtualKeyboardState();
        clampWebContentsHeight(state, 900);

        // Act: set the mode that the state already has.
        boolean changed = state.setMode(VirtualKeyboardMode.RESIZES_VISUAL);

        // Assert: nothing changed. A height is still clamped to the stable height while the
        // keyboard is visible.
        assertFalse(changed);
        when(mKeyboardStateProvider.isKeyboardVisible()).thenReturn(true);
        assertEquals(900, clampWebContentsHeight(state, 950));
    }

    @Test
    public void testSetMode_awayFromResizesContentAndBack_clearsClosedHeight() {
        // Arrange: a state in RESIZES_CONTENT mode with a closed height of 900 and an open
        // height of 500.
        VirtualKeyboardState state = createResizesContentState(900, 500);

        // Act: set another mode, then set RESIZES_CONTENT again.
        state.setMode(VirtualKeyboardMode.RESIZES_VISUAL);
        state.setMode(VirtualKeyboardMode.RESIZES_CONTENT);

        // Assert: a taller height is not clamped to the closed height while the keyboard is
        // visible.
        when(mKeyboardStateProvider.isKeyboardVisible()).thenReturn(true);
        assertEquals(1000, clampWebContentsHeight(state, 1000));
    }

    @Test
    public void testOnTabChanged_resetsIsLastOverlayRectEmpty() {
        // Arrange: a state whose tab got a non-empty overlay rect last.
        VirtualKeyboardState state = new VirtualKeyboardState();
        state.setIsLastOverlayRectEmpty(false);
        assertFalse(state.isLastOverlayRectEmpty());

        // Act: the foreground tab changes.
        state.onTabChanged();

        // Assert: the flag is reset for the new tab, which got no overlay rect yet.
        assertTrue(state.isLastOverlayRectEmpty());
    }

    @Test
    public void testOnTabChanged_keepsModeAndStableHeight() {
        // Arrange: a state with a mode that is not the default and a stable height of 900.
        VirtualKeyboardState state = new VirtualKeyboardState();
        state.setMode(VirtualKeyboardMode.OVERLAYS_CONTENT);
        clampWebContentsHeight(state, 900);

        // Act: the foreground tab changes.
        state.onTabChanged();

        // Assert: the mode and the stable height stay.
        assertEquals(VirtualKeyboardMode.OVERLAYS_CONTENT, state.getMode());
        when(mKeyboardStateProvider.isKeyboardVisible()).thenReturn(true);
        assertEquals(900, clampWebContentsHeight(state, 950));
    }

    @Test
    public void testOnTabChanged_resizesContent_keepsClosedAndOpenHeight() {
        // Arrange: a state in RESIZES_CONTENT mode with a closed height of 900 and an open
        // height of 500.
        VirtualKeyboardState state = createResizesContentState(900, 500);

        // Act: the foreground tab changes.
        state.onTabChanged();

        // Assert: both heights stay. They still clamp a taller height while the keyboard is
        // visible, and a smaller height while it is hidden.
        when(mKeyboardStateProvider.isKeyboardVisible()).thenReturn(true);
        assertEquals(900, clampWebContentsHeight(state, 1000));
        when(mKeyboardStateProvider.isKeyboardVisible()).thenReturn(false);
        assertEquals(500, clampWebContentsHeight(state, 400));
    }

    @Test
    public void testOnViewportSizeChanged_notKeyboardTransition_clearsClosedHeight() {
        // Arrange: a state in RESIZES_CONTENT mode with a closed height of 900 and an open
        // height of 500.
        VirtualKeyboardState state = createResizesContentState(900, 500);

        // Act: the viewport size changes, and the keyboard is not the reason.
        state.onViewportSizeChanged(/* isKeyboardTransition= */ false);

        // Assert: a taller height is not clamped to the closed height while the keyboard is
        // visible.
        when(mKeyboardStateProvider.isKeyboardVisible()).thenReturn(true);
        assertEquals(1000, clampWebContentsHeight(state, 1000));
    }

    @Test
    public void testOnViewportSizeChanged_notKeyboardTransition_clearsOpenHeight() {
        // Arrange: a state in RESIZES_CONTENT mode with a closed height of 900 and an open
        // height of 500.
        VirtualKeyboardState state = createResizesContentState(900, 500);

        // Act: the viewport size changes, and the keyboard is not the reason.
        state.onViewportSizeChanged(/* isKeyboardTransition= */ false);

        // Assert: a smaller height is not clamped to the open height while the keyboard is
        // hidden.
        assertEquals(400, clampWebContentsHeight(state, 400));
    }

    @Test
    public void testOnViewportSizeChanged_keyboardTransition_keepsClosedAndOpenHeight() {
        // Arrange: a state in RESIZES_CONTENT mode with a closed height of 900 and an open
        // height of 500.
        VirtualKeyboardState state = createResizesContentState(900, 500);

        // Act: the viewport size changes, and the keyboard can be the reason.
        state.onViewportSizeChanged(/* isKeyboardTransition= */ true);

        // Assert: both heights stay. They still clamp a taller height while the keyboard is
        // visible, and a smaller height while it is hidden.
        when(mKeyboardStateProvider.isKeyboardVisible()).thenReturn(true);
        assertEquals(900, clampWebContentsHeight(state, 1000));
        when(mKeyboardStateProvider.isKeyboardVisible()).thenReturn(false);
        assertEquals(500, clampWebContentsHeight(state, 400));
    }

    @Test
    public void testOnViewportSizeChanged_notKeyboardTransition_keepsStableHeightOfOutsetMode() {
        // Arrange: a state with the default mode and a stable height of 900.
        VirtualKeyboardState state = new VirtualKeyboardState();
        clampWebContentsHeight(state, 900);

        // Act: the viewport size changes, and the keyboard is not the reason.
        state.onViewportSizeChanged(/* isKeyboardTransition= */ false);

        // Assert: a height is still clamped to the stable height while the keyboard is visible.
        when(mKeyboardStateProvider.isKeyboardVisible()).thenReturn(true);
        assertEquals(900, clampWebContentsHeight(state, 950));
    }

    @Test
    public void testClearStableWebContentsHeights_clearsStableHeightOfOutsetMode() {
        // Arrange: a state with the default mode and a stable height of 900.
        VirtualKeyboardState state = new VirtualKeyboardState();
        clampWebContentsHeight(state, 900);

        // Act: clear the stable heights.
        state.clearStableWebContentsHeights();

        // Assert: a height is not clamped to the stable height while the keyboard is visible.
        when(mKeyboardStateProvider.isKeyboardVisible()).thenReturn(true);
        assertEquals(950, clampWebContentsHeight(state, 950));
    }

    @Test
    public void testClearStableWebContentsHeights_resizesContent_clearsClosedHeight() {
        // Arrange: a state in RESIZES_CONTENT mode with a closed height of 900 and an open
        // height of 500.
        VirtualKeyboardState state = createResizesContentState(900, 500);

        // Act: clear the stable heights.
        state.clearStableWebContentsHeights();

        // Assert: a taller height is not clamped to the closed height while the keyboard is
        // visible.
        when(mKeyboardStateProvider.isKeyboardVisible()).thenReturn(true);
        assertEquals(1000, clampWebContentsHeight(state, 1000));
    }

    // Tests of clampWebContentsHeight() in the modes in which the keyboard does not resize the
    // WebContents (RESIZES_VISUAL, which is the default, and OVERLAYS_CONTENT). The state
    // remembers one stable height.

    @Test
    public void testClampWebContentsHeight_keyboardSettled_returnsHeight() {
        // Arrange: a state with the default mode. The keyboard is hidden and its inset is
        // settled.
        VirtualKeyboardState state = new VirtualKeyboardState();

        // Act: clamp two heights in a row.
        int firstHeight = clampWebContentsHeight(state, 900);
        int secondHeight = clampWebContentsHeight(state, 950);

        // Assert: each height is returned as it is.
        assertEquals(900, firstHeight);
        assertEquals(950, secondHeight);
    }

    @Test
    public void testClampWebContentsHeight_keyboardVisible_returnsStableHeight() {
        // Arrange: a state with a stable height of 900. The keyboard is visible.
        VirtualKeyboardState state = new VirtualKeyboardState();
        clampWebContentsHeight(state, 900);
        when(mKeyboardStateProvider.isKeyboardVisible()).thenReturn(true);

        // Act: clamp another height.
        int height = clampWebContentsHeight(state, 950);

        // Assert: the stable height is returned.
        assertEquals(900, height);
    }

    @Test
    public void testClampWebContentsHeight_keyboardCompensationActive_returnsStableHeight() {
        // Arrange: a state with a stable height of 900. The keyboard inset is negative.
        VirtualKeyboardState state = new VirtualKeyboardState();
        clampWebContentsHeight(state, 900);
        when(mKeyboardStateProvider.isKeyboardCompensationActive()).thenReturn(true);

        // Act: clamp another height.
        int height = clampWebContentsHeight(state, 950);

        // Assert: the stable height is returned.
        assertEquals(900, height);
    }

    @Test
    public void testClampWebContentsHeight_keyboardInsetInTransition_returnsStableHeight() {
        // Arrange: a state with a stable height of 900. The latest keyboard inset is not applied
        // yet.
        VirtualKeyboardState state = new VirtualKeyboardState();
        clampWebContentsHeight(state, 900);
        when(mKeyboardStateProvider.isKeyboardInsetTransitionInProgress()).thenReturn(true);

        // Act: clamp another height.
        int height = clampWebContentsHeight(state, 950);

        // Assert: the stable height is returned.
        assertEquals(900, height);
    }

    @Test
    public void testClampWebContentsHeight_keyboardVisible_noStableHeight_returnsHeight() {
        // Arrange: a state that has no stable height. The keyboard is visible.
        VirtualKeyboardState state = new VirtualKeyboardState();
        when(mKeyboardStateProvider.isKeyboardVisible()).thenReturn(true);

        // Act: clamp two heights in a row.
        int firstHeight = clampWebContentsHeight(state, 500);
        int secondHeight = clampWebContentsHeight(state, 600);

        // Assert: each height is returned as it is. The first height did not become the stable
        // height.
        assertEquals(500, firstHeight);
        assertEquals(600, secondHeight);
    }

    @Test
    public void testClampWebContentsHeight_keyboardHidesToSmallerHeight_returnsHeight() {
        // Arrange: a state that has no stable height. A height of 500 was clamped while the
        // keyboard was visible.
        VirtualKeyboardState state = new VirtualKeyboardState();
        when(mKeyboardStateProvider.isKeyboardVisible()).thenReturn(true);
        clampWebContentsHeight(state, 500);

        // Act: the keyboard hides. Clamp a smaller height.
        when(mKeyboardStateProvider.isKeyboardVisible()).thenReturn(false);
        int height = clampWebContentsHeight(state, 400);

        // Assert: the smaller height is returned. The height from while the keyboard was visible
        // is not a lower limit, as it is in RESIZES_CONTENT mode.
        assertEquals(400, height);
    }

    @Test
    public void testClampWebContentsHeight_overlaysContent_keyboardVisible_returnsStableHeight() {
        // Arrange: a state in OVERLAYS_CONTENT mode with a stable height of 900. The keyboard is
        // visible.
        VirtualKeyboardState state = new VirtualKeyboardState();
        state.setMode(VirtualKeyboardMode.OVERLAYS_CONTENT);
        clampWebContentsHeight(state, 900);
        when(mKeyboardStateProvider.isKeyboardVisible()).thenReturn(true);

        // Act: clamp another height.
        int height = clampWebContentsHeight(state, 950);

        // Assert: the stable height is returned.
        assertEquals(900, height);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.VIRTUAL_KEYBOARD_TRANSIENT_INNER_HEIGHT_FIX)
    public void testClampWebContentsHeight_innerHeightFixDisabled_returnsHeight() {
        // Arrange: a height of 900 was clamped.
        VirtualKeyboardState state = new VirtualKeyboardState();
        clampWebContentsHeight(state, 900);

        // Act: clamp another height.
        int height = clampWebContentsHeight(state, 950);

        // Assert: with the fix disabled, the height is returned as it is without consulting the
        // keyboard state.
        assertEquals(950, height);
        verifyNoInteractions(mKeyboardStateProvider);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.VIRTUAL_KEYBOARD_LIVE_HEIGHT_ONCE_SETTLED)
    public void testClampWebContentsHeight_liveHeight_animationRunning_returnsStableHeight() {
        // Arrange: a state with a stable height of 900. A keyboard animation is running.
        VirtualKeyboardState state = new VirtualKeyboardState();
        clampWebContentsHeight(state, 900);
        when(mKeyboardStateProvider.isKeyboardAnimationRunning()).thenReturn(true);

        // Act: clamp another height.
        int height = clampWebContentsHeight(state, 950);

        // Assert: the stable height is returned.
        assertEquals(900, height);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.VIRTUAL_KEYBOARD_LIVE_HEIGHT_ONCE_SETTLED)
    public void testClampWebContentsHeight_liveHeight_noAnimation_returnsAndRecordsHeight() {
        // Arrange: a state with a stable height of 900 and no keyboard animation running.
        VirtualKeyboardState state = new VirtualKeyboardState();
        clampWebContentsHeight(state, 900);

        // Act: clamp another height. Then a keyboard animation starts, and a third height is
        // clamped.
        int heightWithoutAnimation = clampWebContentsHeight(state, 950);
        when(mKeyboardStateProvider.isKeyboardAnimationRunning()).thenReturn(true);
        int heightDuringAnimation = clampWebContentsHeight(state, 1000);

        // Assert: without an animation, the height is returned as it is regardless of keyboard
        // visibility. It became the stable height, so it is returned during the animation.
        assertEquals(950, heightWithoutAnimation);
        assertEquals(950, heightDuringAnimation);
        verify(mKeyboardStateProvider, never()).isKeyboardVisible();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.VIRTUAL_KEYBOARD_LIVE_HEIGHT_ONCE_SETTLED)
    public void testClampWebContentsHeight_liveHeight_noStableHeight_recordsHeightInAnimation() {
        // Arrange: a state that has no stable height. A keyboard animation is running.
        VirtualKeyboardState state = new VirtualKeyboardState();
        when(mKeyboardStateProvider.isKeyboardAnimationRunning()).thenReturn(true);

        // Act: clamp two heights in a row.
        int firstHeight = clampWebContentsHeight(state, 900);
        int secondHeight = clampWebContentsHeight(state, 950);

        // Assert: the first height is returned as it is and became the stable height, so it is
        // returned for the second height too.
        assertEquals(900, firstHeight);
        assertEquals(900, secondHeight);
    }

    // Tests of clampWebContentsHeight() in RESIZES_CONTENT mode. The state remembers a stable
    // height for the closed keyboard and one for the open keyboard.

    @Test
    public void testClampWebContentsHeight_resizesContent_keyboardVisible_clampsToClosedHeight() {
        // Arrange: a state in RESIZES_CONTENT mode. A height of 900 was clamped while the
        // keyboard was hidden, so it is the closed height. The keyboard is visible now.
        VirtualKeyboardState state = new VirtualKeyboardState();
        state.setMode(VirtualKeyboardMode.RESIZES_CONTENT);
        clampWebContentsHeight(state, 900);
        when(mKeyboardStateProvider.isKeyboardVisible()).thenReturn(true);

        // Act: clamp a taller height.
        int height = clampWebContentsHeight(state, 1000);

        // Assert: the closed height is returned.
        assertEquals(900, height);
    }

    @Test
    public void testClampWebContentsHeight_resizesContent_keyboardHidden_clampsToOpenHeight() {
        // Arrange: a state in RESIZES_CONTENT mode with a closed height of 900. The keyboard is
        // visible.
        VirtualKeyboardState state = new VirtualKeyboardState();
        state.setMode(VirtualKeyboardMode.RESIZES_CONTENT);
        clampWebContentsHeight(state, 900);
        when(mKeyboardStateProvider.isKeyboardVisible()).thenReturn(true);

        // Act: clamp a smaller height. Then the keyboard hides, and an even smaller height is
        // clamped.
        int heightWithKeyboard = clampWebContentsHeight(state, 500);
        when(mKeyboardStateProvider.isKeyboardVisible()).thenReturn(false);
        int heightWithoutKeyboard = clampWebContentsHeight(state, 400);

        // Assert: the height with the keyboard is returned as it is. It became the open height,
        // so it is returned after the keyboard hid.
        assertEquals(500, heightWithKeyboard);
        assertEquals(500, heightWithoutKeyboard);
    }

    @Test
    public void testClampWebContentsHeight_resizesContent_aboveClosedHeight_isNotOpenHeight() {
        // Arrange: a state in RESIZES_CONTENT mode with a closed height of 900. While the
        // keyboard was visible, a taller height was clamped to the closed height.
        VirtualKeyboardState state = new VirtualKeyboardState();
        state.setMode(VirtualKeyboardMode.RESIZES_CONTENT);
        clampWebContentsHeight(state, 900);
        when(mKeyboardStateProvider.isKeyboardVisible()).thenReturn(true);
        assertEquals(900, clampWebContentsHeight(state, 1000));

        // Act: the keyboard hides. Clamp a height that is less than the closed height.
        when(mKeyboardStateProvider.isKeyboardVisible()).thenReturn(false);
        int height = clampWebContentsHeight(state, 850);

        // Assert: the height is returned as it is. The clamped height did not become the open
        // height, which would be a lower limit now.
        assertEquals(850, height);
    }

    @Test
    public void testClampWebContentsHeight_resizesContent_belowOpenHeight_isNotClosedHeight() {
        // Arrange: a state in RESIZES_CONTENT mode with a closed height of 900 and an open
        // height of 500. While the keyboard was hidden, a smaller height was clamped to the open
        // height.
        VirtualKeyboardState state = createResizesContentState(900, 500);
        assertEquals(500, clampWebContentsHeight(state, 400));

        // Act: the keyboard shows. Clamp a height between the open and the closed height.
        when(mKeyboardStateProvider.isKeyboardVisible()).thenReturn(true);
        int height = clampWebContentsHeight(state, 700);

        // Assert: the height is returned as it is. The clamped height did not become the closed
        // height, which would be an upper limit now.
        assertEquals(700, height);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.VIRTUAL_KEYBOARD_RESIZES_CONTENT_TRANSIENT_OVERSHOOT_FIX)
    public void testClampWebContentsHeight_resizesContent_overshootFixDisabled_returnsHeight() {
        // Arrange: a state in RESIZES_CONTENT mode. A height of 900 was clamped.
        VirtualKeyboardState state = new VirtualKeyboardState();
        state.setMode(VirtualKeyboardMode.RESIZES_CONTENT);
        clampWebContentsHeight(state, 900);

        // Act: clamp a taller height.
        int height = clampWebContentsHeight(state, 1000);

        // Assert: with the fix disabled, the height is returned as it is without consulting the
        // keyboard state.
        assertEquals(1000, height);
        verifyNoInteractions(mKeyboardStateProvider);
    }

    /** Clamps {@code webContentsHeight} with the keyboard state of the mock provider. */
    private int clampWebContentsHeight(VirtualKeyboardState state, int webContentsHeight) {
        return state.clampWebContentsHeight(webContentsHeight, mKeyboardStateProvider);
    }

    /**
     * Returns a state in RESIZES_CONTENT mode with {@code closedHeight} as the stable height for
     * the closed keyboard and {@code openHeight} as the stable height for the open keyboard. Leaves
     * the keyboard hidden.
     */
    private VirtualKeyboardState createResizesContentState(int closedHeight, int openHeight) {
        VirtualKeyboardState state = new VirtualKeyboardState();
        state.setMode(VirtualKeyboardMode.RESIZES_CONTENT);
        clampWebContentsHeight(state, closedHeight);
        when(mKeyboardStateProvider.isKeyboardVisible()).thenReturn(true);
        clampWebContentsHeight(state, openHeight);
        when(mKeyboardStateProvider.isKeyboardVisible()).thenReturn(false);
        return state;
    }
}
