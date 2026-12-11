// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.ui.mojom.VirtualKeyboardMode;

/** Unit tests for {@link VirtualKeyboardState}. */
@RunWith(BaseRobolectricTestRunner.class)
public class VirtualKeyboardStateUnitTest {
    @Test
    public void testNewState_hasDefaultModeAndNoStableHeight() {
        // Act: create a state.
        VirtualKeyboardState state = new VirtualKeyboardState();

        // Assert: the mode is the default, which does not resize the WebContents. No stable
        // height is recorded, and the geometry change was not fired.
        assertEquals(VirtualKeyboardMode.RESIZES_VISUAL, state.getMode());
        assertTrue(state.isOutsetWebContentsMode());
        assertFalse(state.isInsetWebContentsMode());
        assertNull(state.getLastStableOutsetModeHeight());
        assertFalse(state.hasGeometryChangeFired());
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
        assertFalse(state.isInsetWebContentsMode());
    }

    @Test
    public void testSetMode_resizesContent_isInsetWebContentsMode() {
        // Arrange: a state with the default mode.
        VirtualKeyboardState state = new VirtualKeyboardState();

        // Act: set RESIZES_CONTENT.
        boolean changed = state.setMode(VirtualKeyboardMode.RESIZES_CONTENT);

        // Assert: the mode changed, and it resizes the WebContents. No stable height is recorded
        // for the closed or the open keyboard.
        assertTrue(changed);
        assertEquals(VirtualKeyboardMode.RESIZES_CONTENT, state.getMode());
        assertFalse(state.isOutsetWebContentsMode());
        assertTrue(state.isInsetWebContentsMode());
        assertNull(state.getKeyboardClosedHeight());
        assertNull(state.getKeyboardOpenHeight());
    }

    @Test
    public void testSetMode_newMode_clearsStableHeight() {
        // Arrange: a state with the default mode and a stable height.
        VirtualKeyboardState state = new VirtualKeyboardState();
        state.setLastStableOutsetModeHeight(900);

        // Act: set another mode that does not resize the WebContents.
        state.setMode(VirtualKeyboardMode.OVERLAYS_CONTENT);

        // Assert: the stable height is cleared.
        assertNull(state.getLastStableOutsetModeHeight());
    }

    @Test
    public void testSetMode_sameMode_keepsStableHeight() {
        // Arrange: a state with the default mode and a stable height.
        VirtualKeyboardState state = new VirtualKeyboardState();
        state.setLastStableOutsetModeHeight(900);

        // Act: set the mode that the state already has.
        boolean changed = state.setMode(VirtualKeyboardMode.RESIZES_VISUAL);

        // Assert: nothing changed.
        assertFalse(changed);
        assertEquals(Integer.valueOf(900), state.getLastStableOutsetModeHeight());
    }

    @Test
    public void testSetMode_awayFromResizesContentAndBack_clearsClosedAndOpenHeight() {
        // Arrange: a state in RESIZES_CONTENT mode with a closed and an open height.
        VirtualKeyboardState state = createResizesContentState(900, 500);

        // Act: set another mode, then set RESIZES_CONTENT again.
        state.setMode(VirtualKeyboardMode.RESIZES_VISUAL);
        state.setMode(VirtualKeyboardMode.RESIZES_CONTENT);

        // Assert: both heights are cleared.
        assertNull(state.getKeyboardClosedHeight());
        assertNull(state.getKeyboardOpenHeight());
    }

    @Test
    public void testOnViewportSizeChanged_notKeyboardTransition_clearsClosedAndOpenHeight() {
        // Arrange: a state in RESIZES_CONTENT mode with a closed and an open height.
        VirtualKeyboardState state = createResizesContentState(900, 500);

        // Act: the viewport size changes, and the keyboard is not the reason.
        state.onViewportSizeChanged(/* isKeyboardTransition= */ false);

        // Assert: both heights are cleared.
        assertNull(state.getKeyboardClosedHeight());
        assertNull(state.getKeyboardOpenHeight());
    }

    @Test
    public void testOnViewportSizeChanged_keyboardTransition_keepsClosedAndOpenHeight() {
        // Arrange: a state in RESIZES_CONTENT mode with a closed and an open height.
        VirtualKeyboardState state = createResizesContentState(900, 500);

        // Act: the viewport size changes, and the keyboard can be the reason.
        state.onViewportSizeChanged(/* isKeyboardTransition= */ true);

        // Assert: both heights stay.
        assertEquals(Integer.valueOf(900), state.getKeyboardClosedHeight());
        assertEquals(Integer.valueOf(500), state.getKeyboardOpenHeight());
    }

    @Test
    public void testOnViewportSizeChanged_notKeyboardTransition_keepsStableHeightOfOutsetMode() {
        // Arrange: a state with the default mode and a stable height.
        VirtualKeyboardState state = new VirtualKeyboardState();
        state.setLastStableOutsetModeHeight(900);

        // Act: the viewport size changes, and the keyboard is not the reason.
        state.onViewportSizeChanged(/* isKeyboardTransition= */ false);

        // Assert: the stable height stays.
        assertEquals(Integer.valueOf(900), state.getLastStableOutsetModeHeight());
    }

    @Test
    public void testClearStableWebContentsHeights_clearsStableHeightOfOutsetMode() {
        // Arrange: a state with the default mode and a stable height.
        VirtualKeyboardState state = new VirtualKeyboardState();
        state.setLastStableOutsetModeHeight(900);

        // Act: clear the stable heights.
        state.clearStableWebContentsHeights();

        // Assert: the stable height is cleared.
        assertNull(state.getLastStableOutsetModeHeight());
    }

    @Test
    public void testClearStableWebContentsHeights_clearsClosedAndOpenHeight() {
        // Arrange: a state in RESIZES_CONTENT mode with a closed and an open height.
        VirtualKeyboardState state = createResizesContentState(900, 500);

        // Act: clear the stable heights.
        state.clearStableWebContentsHeights();

        // Assert: both heights are cleared.
        assertNull(state.getKeyboardClosedHeight());
        assertNull(state.getKeyboardOpenHeight());
    }

    @Test
    public void testOnTabChanged_resetsGeometryChangeFired() {
        // Arrange: a state whose tab was told the keyboard geometry.
        VirtualKeyboardState state = new VirtualKeyboardState();
        state.setHasGeometryChangeFired(true);
        assertTrue(state.hasGeometryChangeFired());

        // Act: the foreground tab changes.
        state.onTabChanged();

        // Assert: the flag is reset for the new tab.
        assertFalse(state.hasGeometryChangeFired());
    }

    @Test
    public void testOnTabChanged_keepsModeAndStableHeight() {
        // Arrange: a state with a mode that is not the default and a stable height.
        VirtualKeyboardState state = new VirtualKeyboardState();
        state.setMode(VirtualKeyboardMode.OVERLAYS_CONTENT);
        state.setLastStableOutsetModeHeight(900);

        // Act: the foreground tab changes.
        state.onTabChanged();

        // Assert: the mode and the stable height stay.
        assertEquals(VirtualKeyboardMode.OVERLAYS_CONTENT, state.getMode());
        assertEquals(Integer.valueOf(900), state.getLastStableOutsetModeHeight());
    }

    /**
     * Returns a state in RESIZES_CONTENT mode with {@code closedHeight} as the stable height for
     * the closed keyboard and {@code openHeight} as the stable height for the open keyboard.
     */
    private static VirtualKeyboardState createResizesContentState(
            int closedHeight, int openHeight) {
        VirtualKeyboardState state = new VirtualKeyboardState();
        state.setMode(VirtualKeyboardMode.RESIZES_CONTENT);
        state.setKeyboardClosedHeight(closedHeight);
        state.setKeyboardOpenHeight(openHeight);
        return state;
    }
}
