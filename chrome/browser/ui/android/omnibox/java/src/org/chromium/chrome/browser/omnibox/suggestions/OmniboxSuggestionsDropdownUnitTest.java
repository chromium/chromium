// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;

import static org.chromium.ui.test.util.MockitoHelper.clearInvocations;

import android.app.Activity;
import android.content.Context;
import android.os.Parcelable;
import android.view.ContextThemeWrapper;
import android.view.KeyEvent;
import android.view.View;
import android.widget.FrameLayout;

import androidx.recyclerview.widget.RecyclerView;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.MathUtils;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.chrome.browser.omnibox.suggestions.OmniboxSuggestionsDropdown.SuggestionLayoutScrollListener;
import org.chromium.chrome.browser.omnibox.suggestions.SelectionController.TraversalMode;
import org.chromium.chrome.browser.omnibox.suggestions.omt_prefetch.SuggestionsOmtOverlayView;
import org.chromium.components.omnibox.OmniboxFeatureList;
import org.chromium.components.omnibox.suggestions.OmniboxSuggestionUiType;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;

/** Unit tests for {@link OmniboxSuggestionsDropdown}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(sdk = BaseRobolectricTestRunner.MIN_SDK)
public class OmniboxSuggestionsDropdownUnitTest {
    private static final int DROPDOWN_WIDTH_PX = 500;
    private static final int DROPDOWN_HEIGHT_PX = 100;
    private static final int RESIZED_DROPDOWN_HEIGHT_PX = 80;

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Runnable mDropdownScrollListener;
    @Mock private Runnable mDropdownScrollToTopListener;
    @Mock private OmniboxSuggestionsDropdownAdapter mAdapter;
    @Mock private OmniboxSuggestionsDropdown.NavigationListener mNavigationListener;

    private Activity mActivity;
    private Context mContext;
    private View mView;
    private OmniboxSuggestionsDropdown mDropdown;
    private SuggestionLayoutScrollListener mListener;
    private FrameLayout.LayoutParams mLayoutParams;
    private final SettableNonNullObservableSupplier<Boolean> mChipVisibilitySupplier =
            ObservableSuppliers.createNonNull(false);

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mContext = new ContextThemeWrapper(mActivity, R.style.Theme_BrowserUI_DayNight);
        mView = new View(mContext);
        mView.setFocusable(true);
        mListener = spy(new SuggestionLayoutScrollListener(mContext));
        lenient().doReturn(3).when(mListener).getItemCount();
        lenient().doReturn(mView).when(mListener).findViewByPosition(anyInt());
        mDropdown = new OmniboxSuggestionsDropdown(mContext, null, mListener);
        mDropdown.setId(R.id.omnibox_suggestions_dropdown);
        mDropdown.setAdapter(mAdapter);

        mLayoutParams = new FrameLayout.LayoutParams(0, 0);
        mDropdown.setLayoutParams(mLayoutParams);
    }

    @After
    public void tearDown() {
        mListener.resetScrollState();
    }

    @Test
    public void testScrollListener_keyboardShouldDismissOnScrollAttemptFromTop() {
        mListener.setSuggestionDropdownScrollListener(mDropdownScrollListener);

        // Scroll attempt should suppress the scroll and emit keyboard dismiss.
        assertEquals(0, mListener.updateKeyboardVisibilityAndScroll(10, 10));
        verify(mDropdownScrollListener).run();
        verifyNoMoreInteractions(mDropdownScrollListener);

        // Subsequent scroll events should pass through.
        // Keyboard should not be dismissed again.
        assertEquals(5, mListener.updateKeyboardVisibilityAndScroll(5, 10));
        verifyNoMoreInteractions(mDropdownScrollListener);
    }

    @Test
    public void testScrollListener_keyboardShouldDismissOnScrollAttemptFromScrolledList() {
        mListener.setSuggestionDropdownScrollListener(mDropdownScrollListener);

        // Scroll attempt should suppress the scroll and emit keyboard dismiss.
        assertEquals(0, mListener.updateKeyboardVisibilityAndScroll(10, 10));
        verify(mDropdownScrollListener).run();
        verifyNoMoreInteractions(mDropdownScrollListener);

        // Subsequent scroll events should pass through.
        // Keyboard should not be dismissed again.
        assertEquals(5, mListener.updateKeyboardVisibilityAndScroll(5, 10));
        verifyNoMoreInteractions(mDropdownScrollListener);
    }

    @Test
    public void testScrollListener_keyboardShouldShowOnScrollToTop() {
        mListener.setSuggestionDropdownScrollListener(mDropdownScrollListener);
        mListener.setSuggestionDropdownOverscrolledToTopListener(mDropdownScrollToTopListener);

        // Scroll attempt should suppress the scroll and emit keyboard dismiss.
        assertEquals(0, mListener.updateKeyboardVisibilityAndScroll(10, 10));
        verify(mDropdownScrollListener).run();
        verifyNoMoreInteractions(mDropdownScrollListener);

        // Pretend we scroll up, while keyboard is hidden.
        assertEquals(-5, mListener.updateKeyboardVisibilityAndScroll(-5, -5));
        verifyNoMoreInteractions(mDropdownScrollListener);

        // Overscroll to top. This is part of the same gesture.
        // Expect to see keyboard state unchanged.
        assertEquals(-5, mListener.updateKeyboardVisibilityAndScroll(-5, -10));
        verifyNoMoreInteractions(mDropdownScrollToTopListener);

        // Overscroll to top again, but this time as a new gesture.
        mListener.onNewGesture();
        assertEquals(-5, mListener.updateKeyboardVisibilityAndScroll(-5, -10));
        verify(mDropdownScrollToTopListener).run();
        verifyNoMoreInteractions(mDropdownScrollToTopListener);

        // Overscroll again. Make sure we don't call the keyboard up again.
        assertEquals(0, mListener.updateKeyboardVisibilityAndScroll(0, -5));
        verifyNoMoreInteractions(mDropdownScrollListener);
    }

    @Test
    public void testScrollListener_dismissingKeyboardWhenScrollDoesNotHappen() {
        // In some cases the list may be long enough to stretch below the keyboard, but not long
        // enough to be scrollable. We want to dismiss the keyboard in these cases, too.
        mListener.setSuggestionDropdownScrollListener(mDropdownScrollListener);
        mListener.setSuggestionDropdownOverscrolledToTopListener(mDropdownScrollToTopListener);

        // Pretend we're scrolling down (delta=10) but there is no content to move to (scroll=0).
        assertEquals(0, mListener.updateKeyboardVisibilityAndScroll(0, 10));
        // Confirm that we're hiding the keyboard.
        verify(mDropdownScrollListener).run();

        // Simulate scroll up as part of the same gesture. Observe that no events are emitted.
        assertEquals(0, mListener.updateKeyboardVisibilityAndScroll(0, -10));
        verifyNoMoreInteractions(mDropdownScrollToTopListener);

        // Begin a new gesture.
        // Pretend we're scrolling up now (delta=-10) but we're already on top and can't move.
        mListener.onNewGesture();
        assertEquals(0, mListener.updateKeyboardVisibilityAndScroll(0, -10));
        // Confirm that we're not trying to show the keyboard.
        verify(mDropdownScrollToTopListener).run();

        verifyNoMoreInteractions(mDropdownScrollListener, mDropdownScrollToTopListener);
    }

    @Test
    public void testScrollListener_dismissingKeyboardWhenTheListIsOnlyBarelyUnderTheKeyboard() {
        mListener.setSuggestionDropdownScrollListener(mDropdownScrollListener);
        mListener.setSuggestionDropdownOverscrolledToTopListener(mDropdownScrollToTopListener);

        // We want to scroll by 10px, but there's only 1px of slack. This means the suggestions list
        // spans entirely under the keyboard. Hide the keyboard.
        assertEquals(0, mListener.updateKeyboardVisibilityAndScroll(1, 10));
        verify(mDropdownScrollListener).run();

        // Expect no more events emitted during the same gesture.
        assertEquals(-9, mListener.updateKeyboardVisibilityAndScroll(-9, -10));
        verifyNoMoreInteractions(mDropdownScrollToTopListener);

        // Reset keyboard state as part of the new gesture.
        mListener.onNewGesture();
        assertEquals(-9, mListener.updateKeyboardVisibilityAndScroll(-9, -10));
        verify(mDropdownScrollToTopListener).run();

        verifyNoMoreInteractions(mDropdownScrollListener, mDropdownScrollToTopListener);
    }

    @Test
    public void testScrollListener_reemitsKeyboardDismissOnReset() {
        mListener.setSuggestionDropdownScrollListener(mDropdownScrollListener);

        // Scroll attempt should suppress the scroll and emit keyboard dismiss.
        // This time the scroll happens, even if just by one pixel.
        assertEquals(0, mListener.updateKeyboardVisibilityAndScroll(10, 10));
        verify(mDropdownScrollListener).run();
        verifyNoMoreInteractions(mDropdownScrollListener);

        // Simulate lists being shown again.
        mListener.resetScrollState();

        // Scroll attempt should suppress the scroll and emit keyboard dismiss.
        // Condition: the list is long enough that the scroll distance equals to delta.
        assertEquals(0, mListener.updateKeyboardVisibilityAndScroll(10, 10));
        verify(mDropdownScrollListener, times(2)).run();
        verifyNoMoreInteractions(mDropdownScrollListener);
    }

    @Test
    public void testScrollListener_inactiveWhenObserverNotEquipped() {
        // Note: do not equip the listeners (no calls to setSuggestionDropdownScrollListener() and
        // setSuggestionDropdownOverscrolledToTopListener).
        // None of the calls below should invoke listeners (and crash).
        // Scroll down from top.
        assertEquals(0, mListener.updateKeyboardVisibilityAndScroll(10, 10));
        // Scroll down from the middle. Confirm new scroll position is accepted.
        assertEquals(10, mListener.updateKeyboardVisibilityAndScroll(10, 10));
        // Overscroll to top.
        assertEquals(-10, mListener.updateKeyboardVisibilityAndScroll(-10, -10));
        verifyNoMoreInteractions(mDropdownScrollListener);
        verifyNoMoreInteractions(mDropdownScrollToTopListener);
    }

    @Test
    public void translateChildrenVertical() {
        mDropdown.translateChildrenVertical(45.6f);
        mDropdown.onChildAttachedToWindow(mView);
        assertEquals(45.6f, mView.getTranslationY(), MathUtils.EPSILON);

        mDropdown.onChildDetachedFromWindow(mView);
        assertEquals(0.0f, mView.getTranslationY(), MathUtils.EPSILON);
    }

    @Test
    public void setChildAlpha() {
        mDropdown.setChildAlpha(0.6f);
        mDropdown.onChildAttachedToWindow(mView);
        assertEquals(0.6f, mView.getAlpha(), MathUtils.EPSILON);

        mDropdown.onChildDetachedFromWindow(mView);
        assertEquals(1.0f, mView.getAlpha(), MathUtils.EPSILON);
    }

    @Test
    public void onSizeChanged_callsUpdateVisualScrollState() {
        mDropdown.onSizeChanged(1, 2, 3, 4);
        verify(mListener).updateVisualScrollState();
    }

    @Test
    public void updateVisualScrollState_atTop_scrolls() {
        mListener.updateVisualScrollState();
        verify(mListener).postOnAnimation(any());
    }

    @Test
    public void updateVisualScrollState_notAtTop_doesNotScroll() {
        // Scroll down to move away from the top.
        mListener.updateKeyboardVisibilityAndScroll(10, 10);
        clearInvocations(mListener);

        mListener.updateVisualScrollState();
        verify(mListener, never()).postOnAnimation(any());
    }

    @Test
    public void onKeyDown_beforeShownDoesNotHandleTabNavigation() {
        assertFalse(
                mDropdown.onKeyDown(
                        KeyEvent.KEYCODE_TAB,
                        new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_TAB)));
        assertFalse(
                mDropdown.onKeyDown(
                        KeyEvent.KEYCODE_TAB,
                        new KeyEvent(
                                0,
                                0,
                                KeyEvent.ACTION_DOWN,
                                KeyEvent.KEYCODE_TAB,
                                0,
                                KeyEvent.META_SHIFT_ON)));
    }

    @Test
    public void onKeyDown_handlesTabNavigationEvents() {
        mActivity.setContentView(mDropdown);

        // Tab should be handled the first time to put focus on the first item.
        assertTrue(
                mDropdown.onKeyDown(
                        KeyEvent.KEYCODE_TAB,
                        new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_TAB)));

        // Tab should be handled to move to the next item.
        assertTrue(
                mDropdown.onKeyDown(
                        KeyEvent.KEYCODE_TAB,
                        new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_TAB)));

        // Shift+Tab should be handled to bring focus back to the first item.
        assertTrue(
                mDropdown.onKeyDown(
                        KeyEvent.KEYCODE_TAB,
                        new KeyEvent(
                                0,
                                0,
                                KeyEvent.ACTION_DOWN,
                                KeyEvent.KEYCODE_TAB,
                                0,
                                KeyEvent.META_SHIFT_ON)));

        // Other modifiers should be ignored.
        // We expect super.onKeyDown to be called, which we can't directly verify.
        // But we can verify that our adapter methods are not called.
        // And we can check the return value. Let's assume super.onKeyDown returns false.
        assertFalse(
                mDropdown.onKeyDown(
                        KeyEvent.KEYCODE_TAB,
                        new KeyEvent(
                                0,
                                0,
                                KeyEvent.ACTION_DOWN,
                                KeyEvent.KEYCODE_TAB,
                                0,
                                KeyEvent.META_CTRL_ON)));
        assertFalse(
                mDropdown.onKeyDown(
                        KeyEvent.KEYCODE_TAB,
                        new KeyEvent(
                                0,
                                0,
                                KeyEvent.ACTION_DOWN,
                                KeyEvent.KEYCODE_TAB,
                                0,
                                KeyEvent.META_ALT_ON)));
    }

    @Test
    public void onKeyDown_tabDoesNotWrapInSentinelThenWrappingMode() {
        mActivity.setContentView(mDropdown);
        mDropdown.setSelectionMode(TraversalMode.SENTINEL_THEN_WRAPPING);

        KeyEvent tabEvent = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_TAB);
        KeyEvent shiftTabEvent =
                new KeyEvent(
                        0,
                        0,
                        KeyEvent.ACTION_DOWN,
                        KeyEvent.KEYCODE_TAB,
                        0,
                        KeyEvent.META_SHIFT_ON);
        KeyEvent downEvent = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_DPAD_DOWN);
        KeyEvent upEvent = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_DPAD_UP);

        // Tab traverses 0 -> 1 -> 2, then returns false at the end instead of wrapping.
        assertTrue(mDropdown.onKeyDown(KeyEvent.KEYCODE_TAB, tabEvent));
        assertEquals(Integer.valueOf(0), mDropdown.getSelectedIndex());
        assertTrue(mDropdown.onKeyDown(KeyEvent.KEYCODE_TAB, tabEvent));
        assertEquals(Integer.valueOf(1), mDropdown.getSelectedIndex());
        assertTrue(mDropdown.onKeyDown(KeyEvent.KEYCODE_TAB, tabEvent));
        assertEquals(Integer.valueOf(2), mDropdown.getSelectedIndex());
        assertFalse(mDropdown.onKeyDown(KeyEvent.KEYCODE_TAB, tabEvent));
        assertEquals(Integer.valueOf(2), mDropdown.getSelectedIndex());

        // DPAD_DOWN still wraps from the last item back to 0.
        assertTrue(mDropdown.onKeyDown(KeyEvent.KEYCODE_DPAD_DOWN, downEvent));
        assertEquals(Integer.valueOf(0), mDropdown.getSelectedIndex());

        // Shift+Tab at index 0 returns false instead of wrapping.
        assertFalse(mDropdown.onKeyDown(KeyEvent.KEYCODE_TAB, shiftTabEvent));
        assertEquals(Integer.valueOf(0), mDropdown.getSelectedIndex());

        // DPAD_UP still wraps from index 0 to the last item.
        assertTrue(mDropdown.onKeyDown(KeyEvent.KEYCODE_DPAD_UP, upEvent));
        assertEquals(Integer.valueOf(2), mDropdown.getSelectedIndex());
    }

    @Test
    public void onKeyDown_tabDoesNotWrapInWrappingMode() {
        mActivity.setContentView(mDropdown);
        mDropdown.setSelectionMode(TraversalMode.WRAPPING);

        KeyEvent tabEvent = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_TAB);
        KeyEvent shiftTabEvent =
                new KeyEvent(
                        0,
                        0,
                        KeyEvent.ACTION_DOWN,
                        KeyEvent.KEYCODE_TAB,
                        0,
                        KeyEvent.META_SHIFT_ON);
        KeyEvent downEvent = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_DPAD_DOWN);

        assertEquals(Integer.valueOf(0), mDropdown.getSelectedIndex());
        assertFalse(mDropdown.onKeyDown(KeyEvent.KEYCODE_TAB, shiftTabEvent));

        assertTrue(mDropdown.onKeyDown(KeyEvent.KEYCODE_TAB, tabEvent));
        assertEquals(Integer.valueOf(1), mDropdown.getSelectedIndex());
        assertTrue(mDropdown.onKeyDown(KeyEvent.KEYCODE_TAB, tabEvent));
        assertEquals(Integer.valueOf(2), mDropdown.getSelectedIndex());
        assertFalse(mDropdown.onKeyDown(KeyEvent.KEYCODE_TAB, tabEvent));
        assertEquals(Integer.valueOf(2), mDropdown.getSelectedIndex());

        // DPAD_DOWN still wraps from the last item back to 0.
        assertTrue(mDropdown.onKeyDown(KeyEvent.KEYCODE_DPAD_DOWN, downEvent));
        assertEquals(Integer.valueOf(0), mDropdown.getSelectedIndex());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.RESET_SUGGESTIONS_SCROLL)
    public void testOnLayoutChildren_flagEnabled_scrolledToTop() {
        mListener.onLayoutChildren(null, new RecyclerView.State());
        verify(mListener).scrollToPositionWithOffset(0, 0);
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.RESET_SUGGESTIONS_SCROLL)
    public void testOnLayoutChildren_flagDisabled_noScroll() {
        mListener.onLayoutChildren(null, new RecyclerView.State());
        verify(mListener, never()).scrollToPositionWithOffset(anyInt(), anyInt());
    }

    @Test
    public void testSetSelectionMode() {
        SelectionController controller = mDropdown.getSelectionControllerForTesting();

        mDropdown.setSelectionMode(TraversalMode.WRAPPING_WITH_SENTINEL);
        assertTrue(controller.isParkedAtSentinel());

        mDropdown.setSelectionMode(TraversalMode.SENTINEL_THEN_WRAPPING);
        assertTrue(controller.isParkedAtSentinel());

        mDropdown.setSelectionMode(TraversalMode.WRAPPING);
        assertFalse(controller.isParkedAtSentinel());
    }

    @Test
    public void testNavigationListener_notifiedOnKeyDown() {
        mDropdown.setNavigationListener(mNavigationListener);
        mActivity.setContentView(mDropdown);

        mDropdown.onKeyDown(
                KeyEvent.KEYCODE_TAB,
                new KeyEvent(0, 0, KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_TAB, 0));

        verify(mNavigationListener).onNavigationStateChange(anyBoolean());
    }

    @Test
    public void testRecycledViewPool_NotClearedAndReused() {
        ModelList listItems = new ModelList();
        var listener = new SuggestionLayoutScrollListener(mContext);
        OmniboxSuggestionsDropdown dropdown =
                new OmniboxSuggestionsDropdown(mContext, null, listener);
        // Setting model list initializes the real adapter and view pool.
        dropdown.setModelList(listItems);

        PreWarmingRecycledViewPool pool =
                (PreWarmingRecycledViewPool) dropdown.getRecycledViewPool();

        // Verify pool is initially pre-warmed.
        assertEquals(
                PreWarmingRecycledViewPool.PRE_WARMED_DEFAULT_VIEW_COUNT,
                pool.getRecycledViewCount(OmniboxSuggestionUiType.DEFAULT));

        listItems.add(
                new ListItem(
                        OmniboxSuggestionUiType.DEFAULT,
                        new PropertyModel(SuggestionCommonProperties.ALL_KEYS)));

        // Force layout to trigger recycler interactions (binding the item).
        dropdown.measure(0, 0);
        dropdown.layout(0, 0, 100, 100);

        // Verify that the pool was not cleared and one view was reused.
        assertEquals(
                PreWarmingRecycledViewPool.PRE_WARMED_DEFAULT_VIEW_COUNT - 1,
                pool.getRecycledViewCount(OmniboxSuggestionUiType.DEFAULT));
    }

    @Test
    public void testDestroy_cleansUpOmtOverlayView() throws Exception {
        var dropdown =
                new OmniboxSuggestionsDropdown(
                        mContext, null, new SuggestionLayoutScrollListener(mContext));
        assertNull(dropdown.getOmtOverlayViewForTesting());

        var overlay = new SuggestionsOmtOverlayView(mContext, dropdown);
        dropdown.setOmtOverlayView(overlay);
        assertEquals(overlay, dropdown.getOmtOverlayViewForTesting());
        assertTrue(overlay.getInputThreadForTesting().isAlive());

        dropdown.destroy();

        assertNull(dropdown.getOmtOverlayViewForTesting());
        overlay.getInputThreadForTesting().join();
        assertFalse(overlay.getInputThreadForTesting().isAlive());
    }

    @Test
    public void resetSelectionAndUpdateVisualScrollState_alreadyAtTop_skipsRelayout() {
        ModelList listItems = createDefaultSuggestionItems(5);
        var dropdown = createLaidOutDropdown(listItems, DROPDOWN_HEIGHT_PX);
        var listener = dropdown.getLayoutScrollListener();
        int[] globalLayouts = {0};
        dropdown.getViewTreeObserver().addOnGlobalLayoutListener(() -> globalLayouts[0]++);
        assertFalse(dropdown.isLayoutRequested());

        dropdown.resetSelection();
        assertFalse(dropdown.isLayoutRequested());

        listener.updateVisualScrollState();
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        assertFalse(dropdown.isLayoutRequested());
        assertEquals(0, globalLayouts[0]);

        dropdown.layout(0, 0, DROPDOWN_WIDTH_PX, RESIZED_DROPDOWN_HEIGHT_PX);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        assertFalse(dropdown.isLayoutRequested());
        assertEquals(0, globalLayouts[0]);
    }

    @Test
    public void resetSelection_whenScrolledOrPendingScroll_scrollsBackToTop() {
        ModelList listItems = createDefaultSuggestionItems(5);
        var dropdown = createLaidOutDropdown(listItems, DROPDOWN_HEIGHT_PX);
        var listener = dropdown.getLayoutScrollListener();

        scrollDropdownToPosition(dropdown, 3);
        dropdown.resetSelection();
        assertTrue(dropdown.isLayoutRequested());
        layoutDropdown(dropdown, DROPDOWN_HEIGHT_PX);
        assertEquals(0, listener.findFirstVisibleItemPosition());

        scrollDropdownToPosition(dropdown, 3);
        listener.updateVisualScrollState();
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        layoutDropdown(dropdown, DROPDOWN_HEIGHT_PX);
        assertEquals(0, listener.findFirstVisibleItemPosition());

        listener.scrollToPosition(3);
        dropdown.resetSelection();
        layoutDropdown(dropdown, DROPDOWN_HEIGHT_PX);
        assertEquals(0, listener.findFirstVisibleItemPosition());
    }

    @Test
    public void resetSelection_withPendingInsertAtTop_keepsNewFirstItemVisible() {
        ModelList listItems = createDefaultSuggestionItems(5);
        var dropdown = createLaidOutDropdown(listItems, DROPDOWN_HEIGHT_PX);
        var listener = dropdown.getLayoutScrollListener();
        assertTrue(listener.findLastVisibleItemPosition() < listItems.size() - 1);

        listItems.add(0, createDefaultSuggestionItem());
        assertTrue(dropdown.hasPendingAdapterUpdates());

        dropdown.resetSelection();
        layoutDropdown(dropdown, DROPDOWN_HEIGHT_PX);
        assertEquals(0, listener.findFirstVisibleItemPosition());
    }

    @Test
    public void resetSelection_afterRestoreInstanceState_scrollsBackToTop() {
        ModelList listItems = createDefaultSuggestionItems(5);
        var dropdown = createLaidOutDropdown(listItems, DROPDOWN_HEIGHT_PX);
        var listener = dropdown.getLayoutScrollListener();

        scrollDropdownToPosition(dropdown, 3);
        Parcelable savedState = listener.onSaveInstanceState();

        listener.scrollToPositionWithOffset(0, 0);
        layoutDropdown(dropdown, DROPDOWN_HEIGHT_PX);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        assertEquals(0, listener.findFirstVisibleItemPosition());
        assertFalse(dropdown.isLayoutRequested());

        listener.onRestoreInstanceState(savedState);
        dropdown.resetSelection();
        layoutDropdown(dropdown, DROPDOWN_HEIGHT_PX);
        assertEquals(0, listener.findFirstVisibleItemPosition());
    }

    @Test
    public void destroy_cancelsQueuedScrollToTopCallbackAndIgnoresPostDestroyUpdates() {
        ModelList listItems = createDefaultSuggestionItems(5);
        var dropdown = createLaidOutDropdown(listItems, DROPDOWN_HEIGHT_PX);
        var listener = dropdown.getLayoutScrollListener();

        scrollDropdownToPosition(dropdown, 3);
        int[] globalLayouts = {0};
        dropdown.getViewTreeObserver().addOnGlobalLayoutListener(() -> globalLayouts[0]++);

        listener.updateVisualScrollState();
        dropdown.destroy();
        listener.updateVisualScrollState();
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        assertEquals(0, globalLayouts[0]);
        assertFalse(dropdown.isLayoutRequested());
        assertTrue(listener.findFirstVisibleItemPosition() > 0);
    }

    private OmniboxSuggestionsDropdown createLaidOutDropdown(ModelList listItems, int heightPx) {
        var listener = new SuggestionLayoutScrollListener(mContext);
        var dropdown = new OmniboxSuggestionsDropdown(mContext, null, listener);
        dropdown.setModelList(listItems);
        mActivity.setContentView(
                dropdown, new FrameLayout.LayoutParams(DROPDOWN_WIDTH_PX, heightPx));
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        layoutDropdown(dropdown, heightPx);
        return dropdown;
    }

    private static void scrollDropdownToPosition(
            OmniboxSuggestionsDropdown dropdown, int position) {
        var listener = dropdown.getLayoutScrollListener();
        listener.scrollToPosition(position);
        layoutDropdown(dropdown, DROPDOWN_HEIGHT_PX);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        assertTrue(listener.findFirstVisibleItemPosition() > 0);
        assertFalse(dropdown.isLayoutRequested());
    }

    private static ModelList createDefaultSuggestionItems(int count) {
        ModelList listItems = new ModelList();
        for (int i = 0; i < count; i++) {
            listItems.add(createDefaultSuggestionItem());
        }
        return listItems;
    }

    private static ListItem createDefaultSuggestionItem() {
        return new ListItem(
                OmniboxSuggestionUiType.DEFAULT,
                new PropertyModel(SuggestionCommonProperties.ALL_KEYS));
    }

    private static void layoutDropdown(OmniboxSuggestionsDropdown dropdown, int heightPx) {
        dropdown.measure(
                View.MeasureSpec.makeMeasureSpec(DROPDOWN_WIDTH_PX, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(heightPx, View.MeasureSpec.EXACTLY));
        dropdown.layout(0, 0, DROPDOWN_WIDTH_PX, heightPx);
    }
}
