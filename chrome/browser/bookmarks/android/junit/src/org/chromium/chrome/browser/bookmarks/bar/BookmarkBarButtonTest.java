// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks.bar;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.graphics.Point;
import android.os.SystemClock;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.LayoutInflater;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.ViewGroup.MarginLayoutParams;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.bookmarks.R;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;
import org.chromium.ui.util.ClickWithMetaStateCallback;

import java.util.concurrent.TimeUnit;

/** Unit tests for the {@link BookmarkBarButton}. */
@RunWith(BaseRobolectricTestRunner.class)
public class BookmarkBarButtonTest {
    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private ClickWithMetaStateCallback mClickCallback;
    @Mock private View.OnLongClickListener mLongClickListener;
    @Mock private Callback<View> mDragStartCallback;

    private Activity mActivity;
    private BookmarkBarButton mButton;

    @Before
    public void setUp() {
        mActivityScenarioRule.getScenario().onActivity((activity) -> mActivity = activity);
        mButton =
                (BookmarkBarButton)
                        LayoutInflater.from(mActivity)
                                .inflate(R.layout.bookmark_bar_button, /* root= */ null);
        mActivity.setContentView(mButton);
        mButton.setClickCallback(mClickCallback);
        ShadowLooper.idleMainLooper();
        mButton.setFocusableInTouchMode(/* focusableInTouchMode= */ true);
        assertTrue(mButton.requestFocus());
    }

    @Test
    public void testOnGenericMotionEvent_MiddleClick() {
        // Initial press to set the button state.
        MotionEvent pressEvent = Mockito.mock(MotionEvent.class);
        when(pressEvent.getSource()).thenReturn(InputDevice.SOURCE_MOUSE);
        when(pressEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_BUTTON_PRESS);
        when(pressEvent.getActionButton()).thenReturn(MotionEvent.BUTTON_TERTIARY);
        when(pressEvent.getButtonState()).thenReturn(MotionEvent.BUTTON_TERTIARY);
        mButton.onGenericMotionEvent(pressEvent);

        // Release event triggers the callback.
        MotionEvent releaseEvent = Mockito.mock(MotionEvent.class);
        when(releaseEvent.getSource()).thenReturn(InputDevice.SOURCE_MOUSE);
        when(releaseEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_BUTTON_RELEASE);
        when(releaseEvent.getActionButton()).thenReturn(MotionEvent.BUTTON_TERTIARY);
        when(releaseEvent.getMetaState()).thenReturn(KeyEvent.META_CTRL_ON);
        when(releaseEvent.getButtonState()).thenReturn(0);

        assertTrue(mButton.onGenericMotionEvent(releaseEvent));
        verify(mClickCallback).onClickWithMeta(KeyEvent.META_CTRL_ON, MotionEvent.BUTTON_TERTIARY);
    }

    @Test
    public void testOnGenericMotionEvent_RightClick() {
        // Initial press to set the button state.
        MotionEvent pressEvent = Mockito.mock(MotionEvent.class);
        when(pressEvent.getSource()).thenReturn(InputDevice.SOURCE_MOUSE);
        when(pressEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_BUTTON_PRESS);
        when(pressEvent.getActionButton()).thenReturn(MotionEvent.BUTTON_SECONDARY);
        when(pressEvent.getButtonState()).thenReturn(MotionEvent.BUTTON_SECONDARY);
        mButton.onGenericMotionEvent(pressEvent);

        // Release event triggers the callback.
        MotionEvent releaseEvent = Mockito.mock(MotionEvent.class);
        when(releaseEvent.getSource()).thenReturn(InputDevice.SOURCE_MOUSE);
        when(releaseEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_BUTTON_RELEASE);
        when(releaseEvent.getActionButton()).thenReturn(MotionEvent.BUTTON_SECONDARY);
        when(releaseEvent.getMetaState()).thenReturn(KeyEvent.META_CTRL_ON);
        when(releaseEvent.getButtonState()).thenReturn(0);

        assertTrue(mButton.onGenericMotionEvent(releaseEvent));
        verify(mClickCallback).onClickWithMeta(KeyEvent.META_CTRL_ON, MotionEvent.BUTTON_SECONDARY);
    }

    @Test
    public void testOnGenericMotionEvent_NotMiddleClick() {
        MotionEvent event = Mockito.mock(MotionEvent.class);
        when(event.getSource()).thenReturn(InputDevice.SOURCE_MOUSE);
        when(event.getActionMasked()).thenReturn(MotionEvent.ACTION_BUTTON_RELEASE);
        when(event.getActionButton()).thenReturn(MotionEvent.BUTTON_PRIMARY);
        when(event.getMetaState()).thenReturn(0);
        when(event.getButtonState()).thenReturn(MotionEvent.BUTTON_PRIMARY);

        mButton.onGenericMotionEvent(event);
        verify(mClickCallback, never()).onClickWithMeta(anyInt(), anyInt());
    }

    @Test
    public void testOnTouchEvent_MiddleClickConsumedAndCleared() {
        MotionEvent downEvent = Mockito.mock(MotionEvent.class);
        when(downEvent.getButtonState()).thenReturn(MotionEvent.BUTTON_TERTIARY);
        when(downEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_DOWN);

        assertTrue("Middle click down should be consumed", mButton.onTouchEvent(downEvent));

        MotionEvent upEvent = Mockito.mock(MotionEvent.class);
        when(upEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_UP);
        assertTrue("Middle click up should be consumed", mButton.onTouchEvent(upEvent));

        // After UP, mLastEventButtonState should be 0, so performClick should work normally
        // (if it were called by the system, which it won't be because we consumed DOWN).
        mButton.performClick();
        verify(mClickCallback).onClickWithMeta(anyInt(), eq(0));
    }

    @Test
    public void testOnClick_FiresForPrimaryClick() {
        // First simulate a primary click down in onTouchEvent to set state.
        MotionEvent downEvent = Mockito.mock(MotionEvent.class);
        when(downEvent.getButtonState()).thenReturn(MotionEvent.BUTTON_PRIMARY);
        when(downEvent.getMetaState()).thenReturn(0);
        when(downEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_DOWN);
        mButton.onTouchEvent(downEvent);

        // Simulate an UP event with a different meta state to ensure it's captured
        // but that the button state persists.
        MotionEvent upEvent = Mockito.mock(MotionEvent.class);
        when(upEvent.getButtonState()).thenReturn(0); // UP usually has 0 button state
        when(upEvent.getMetaState()).thenReturn(KeyEvent.META_SHIFT_ON);
        when(upEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_UP);
        mButton.onTouchEvent(upEvent);

        // Now trigger the standard click.
        mButton.performClick();

        verify(mClickCallback).onClickWithMeta(KeyEvent.META_SHIFT_ON, MotionEvent.BUTTON_PRIMARY);
    }

    @Test
    public void testOnLongClick_FiresLongClickListener() {
        when(mLongClickListener.onLongClick(mButton)).thenReturn(true);
        mButton.setOnLongClickListener(mLongClickListener);

        assertTrue(mButton.performLongClick());
        verify(mLongClickListener).onLongClick(mButton);
        verify(mClickCallback, never()).onClickWithMeta(anyInt(), anyInt());
    }

    @Test
    public void testOnTouchEvent_RightClickConsumedAndCleared() {
        MotionEvent downEvent = Mockito.mock(MotionEvent.class);
        when(downEvent.getButtonState()).thenReturn(MotionEvent.BUTTON_SECONDARY);
        when(downEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_DOWN);

        assertTrue("Right click down should be consumed", mButton.onTouchEvent(downEvent));

        MotionEvent upEvent = Mockito.mock(MotionEvent.class);
        when(upEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_UP);
        assertTrue("Right click up should be consumed", mButton.onTouchEvent(upEvent));

        // After UP, mLastEventButtonState should be 0, so performClick should work normally.
        mButton.performClick();
        verify(mClickCallback).onClickWithMeta(anyInt(), eq(0));
    }

    @Test
    public void testGetLastClickPoint() {
        MotionEvent event = Mockito.mock(MotionEvent.class);
        when(event.getX()).thenReturn(123f);
        when(event.getY()).thenReturn(456f);
        when(event.getActionMasked()).thenReturn(MotionEvent.ACTION_DOWN);

        mButton.onTouchEvent(event);

        Point point = mButton.getLastClickPoint();
        assertEquals(123, point.x);
        assertEquals(456, point.y);
    }

    @Test
    public void testDoubleTrigger_OnlyFiresOnce() {
        // Down event (touch)
        MotionEvent downEvent = Mockito.mock(MotionEvent.class);
        when(downEvent.getButtonState()).thenReturn(MotionEvent.BUTTON_TERTIARY);
        when(downEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_DOWN);
        assertTrue(mButton.onTouchEvent(downEvent));

        // Press event (generic)
        MotionEvent pressEvent = Mockito.mock(MotionEvent.class);
        when(pressEvent.getSource()).thenReturn(InputDevice.SOURCE_MOUSE);
        when(pressEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_BUTTON_PRESS);
        when(pressEvent.getActionButton()).thenReturn(MotionEvent.BUTTON_TERTIARY);
        when(pressEvent.getButtonState()).thenReturn(MotionEvent.BUTTON_TERTIARY);
        mButton.onGenericMotionEvent(pressEvent);

        // Release event (generic) -> should trigger click
        MotionEvent releaseEvent = Mockito.mock(MotionEvent.class);
        when(releaseEvent.getSource()).thenReturn(InputDevice.SOURCE_MOUSE);
        when(releaseEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_BUTTON_RELEASE);
        when(releaseEvent.getActionButton()).thenReturn(MotionEvent.BUTTON_TERTIARY);
        when(releaseEvent.getMetaState()).thenReturn(0);
        when(releaseEvent.getButtonState()).thenReturn(0);
        assertTrue(mButton.onGenericMotionEvent(releaseEvent));
        verify(mClickCallback).onClickWithMeta(0, MotionEvent.BUTTON_TERTIARY);

        // Reset mock to verify it's not called again
        Mockito.reset(mClickCallback);

        // Up event (touch) -> should NOT trigger click again
        MotionEvent upEvent = Mockito.mock(MotionEvent.class);
        when(upEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_UP);
        assertTrue(mButton.onTouchEvent(upEvent));
        verify(mClickCallback, never()).onClickWithMeta(anyInt(), anyInt());
    }

    @Test
    public void testLongClickListenerProperty() {
        when(mLongClickListener.onLongClick(mButton)).thenReturn(true);

        PropertyModel model =
                new PropertyModel.Builder(BookmarkBarButtonProperties.ALL_KEYS)
                        .with(BookmarkBarButtonProperties.LONG_CLICK_LISTENER, mLongClickListener)
                        .build();
        PropertyModelChangeProcessor.create(model, mButton, BookmarkBarButtonViewBinder::bind);

        assertTrue(mButton.performLongClick());
        verify(mLongClickListener).onLongClick(mButton);
    }

    @Test
    public void testDragStartCallbackProperty_PressAndMovePastTouchSlop() {
        PropertyModel model =
                new PropertyModel.Builder(BookmarkBarButtonProperties.ALL_KEYS)
                        .with(BookmarkBarButtonProperties.DRAG_START_CALLBACK, mDragStartCallback)
                        .build();
        PropertyModelChangeProcessor.create(model, mButton, BookmarkBarButtonViewBinder::bind);
        int touchSlop = ViewConfiguration.get(mActivity).getScaledTouchSlop();

        MotionEvent downEvent = Mockito.mock(MotionEvent.class);
        when(downEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_DOWN);
        when(downEvent.getX()).thenReturn(10f);
        mButton.onTouchEvent(downEvent);

        // Moving within touch slop doesn't start a drag.
        MotionEvent smallMoveEvent = Mockito.mock(MotionEvent.class);
        when(smallMoveEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_MOVE);
        when(smallMoveEvent.getX()).thenReturn(10f + touchSlop);
        mButton.onTouchEvent(smallMoveEvent);
        verify(mDragStartCallback, never()).onResult(any());

        // Moving past touch slop starts a drag.
        MotionEvent moveEvent = Mockito.mock(MotionEvent.class);
        when(moveEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_MOVE);
        when(moveEvent.getX()).thenReturn(10f + touchSlop + 1);
        mButton.onTouchEvent(moveEvent);
        verify(mDragStartCallback).onResult(mButton);
    }

    @Test
    public void testContentDescriptionProperty_RebindClearsStaleDescription() {
        PropertyModel folderModel =
                new PropertyModel.Builder(BookmarkBarButtonProperties.ALL_KEYS)
                        .with(BookmarkBarButtonProperties.CONTENT_DESCRIPTION, "Foo folder")
                        .build();
        PropertyModelChangeProcessor processor =
                PropertyModelChangeProcessor.create(
                        folderModel, mButton, BookmarkBarButtonViewBinder::bind);
        assertEquals("Foo folder", mButton.getContentDescription());
        processor.destroy();

        // A recycled button bound to a named bookmark must not keep the folder's description.
        PropertyModel bookmarkModel =
                new PropertyModel.Builder(BookmarkBarButtonProperties.ALL_KEYS)
                        .with(BookmarkBarButtonProperties.CONTENT_DESCRIPTION, null)
                        .build();
        PropertyModelChangeProcessor.create(
                bookmarkModel, mButton, BookmarkBarButtonViewBinder::bind);
        assertNull(mButton.getContentDescription());
    }

    @Test
    public void testOnKey_ConfirmKeys_ShortPressClicksWithoutStrayLongPress() {
        mButton.setOnLongClickListener(mLongClickListener);
        long delayMs = ViewConfiguration.getLongPressTimeout() + 100L;
        for (int keyCode :
                new int[] {
                    KeyEvent.KEYCODE_ENTER,
                    KeyEvent.KEYCODE_NUMPAD_ENTER,
                    KeyEvent.KEYCODE_SPACE,
                    KeyEvent.KEYCODE_DPAD_CENTER,
                }) {
            Mockito.reset(mClickCallback);
            assertTrue(dispatchKey(KeyEvent.ACTION_DOWN, keyCode, /* metaState= */ 0));
            assertTrue(mButton.isPressed());
            verify(mClickCallback, never()).onClickWithMeta(anyInt(), anyInt());

            assertTrue(dispatchKey(KeyEvent.ACTION_UP, keyCode, /* metaState= */ 0));
            assertFalse(mButton.isPressed());
            ShadowLooper.idleMainLooper(/* duration= */ delayMs, TimeUnit.MILLISECONDS);
            verify(mClickCallback).onClickWithMeta(/* metaState= */ 0, /* buttonState= */ 0);
        }

        // Alt+Enter must not activate, leave pressed state stuck, or schedule long-press.
        Mockito.reset(mClickCallback);
        assertFalse(
                dispatchKey(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ENTER, KeyEvent.META_ALT_ON));
        assertFalse(mButton.isPressed());
        assertFalse(dispatchKey(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_ENTER, KeyEvent.META_ALT_ON));
        ShadowLooper.idleMainLooper(/* duration= */ delayMs, TimeUnit.MILLISECONDS);
        verify(mClickCallback, never()).onClickWithMeta(anyInt(), anyInt());
        verify(mLongClickListener, never()).onLongClick(any());
    }

    @Test
    public void testOnKey_ConfirmKey_DeliberateLongPressTriggersLongClick() {
        when(mLongClickListener.onLongClick(mButton)).thenReturn(true);
        mButton.setOnLongClickListener(mLongClickListener);
        long delayMs = ViewConfiguration.getLongPressTimeout() + 100L;

        assertTrue(dispatchKey(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ENTER, /* metaState= */ 0));
        ShadowLooper.idleMainLooper(/* duration= */ delayMs, TimeUnit.MILLISECONDS);
        verify(mLongClickListener).onLongClick(mButton);

        assertFalse(dispatchKey(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_ENTER, /* metaState= */ 0));
        assertFalse(mButton.isPressed());
        verify(mClickCallback, never()).onClickWithMeta(anyInt(), anyInt());
    }

    @Test
    public void testOnKey_EnterModifiers_PropagateMetaStateAndClearButtonState() {
        mButton.setOnLongClickListener(mLongClickListener);
        MotionEvent release = Mockito.mock(MotionEvent.class);
        when(release.getSource()).thenReturn(InputDevice.SOURCE_MOUSE);
        when(release.getActionMasked()).thenReturn(MotionEvent.ACTION_BUTTON_RELEASE);
        when(release.getActionButton()).thenReturn(MotionEvent.BUTTON_SECONDARY);

        for (int metaState :
                new int[] {
                    0,
                    KeyEvent.META_CTRL_ON,
                    KeyEvent.META_SHIFT_ON,
                    KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON,
                }) {
            assertTrue(mButton.onGenericMotionEvent(release));
            Mockito.reset(mClickCallback);
            assertTrue(dispatchKey(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ENTER, metaState));
            assertTrue(dispatchKey(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_ENTER, metaState));
            verify(mClickCallback).onClickWithMeta(metaState, /* buttonState= */ 0);
        }

        // Unmodified down followed by modified up cancels the pending long-press callback.
        Mockito.reset(mClickCallback);
        assertTrue(dispatchKey(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ENTER, /* metaState= */ 0));
        assertTrue(dispatchKey(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_ENTER, KeyEvent.META_CTRL_ON));
        ShadowLooper.idleMainLooper(
                /* duration= */ ViewConfiguration.getLongPressTimeout() + 100L,
                TimeUnit.MILLISECONDS);
        verify(mClickCallback).onClickWithMeta(KeyEvent.META_CTRL_ON, /* buttonState= */ 0);
        verify(mLongClickListener, never()).onLongClick(any());
    }

    @Test
    public void testSetTitle_EmptyTitleRemovesIconMarginEnd() {
        int titledIconMarginEnd =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.bookmark_bar_button_icon_margin_end);
        assertTrue(titledIconMarginEnd > 0);

        mButton.setTitle("");
        assertEquals(0, getIconMarginEnd());

        mButton.setTitle("Title");
        assertEquals(titledIconMarginEnd, getIconMarginEnd());

        mButton.setTitle(null);
        assertEquals(0, getIconMarginEnd());
    }

    private int getIconMarginEnd() {
        View icon = mButton.findViewById(R.id.bookmark_bar_button_icon);
        return ((MarginLayoutParams) icon.getLayoutParams()).getMarginEnd();
    }

    private boolean dispatchKey(int action, int keyCode, int metaState) {
        long now = SystemClock.uptimeMillis();
        return mButton.dispatchKeyEvent(
                new KeyEvent(now, now, action, keyCode, /* repeat= */ 0, metaState));
    }
}
