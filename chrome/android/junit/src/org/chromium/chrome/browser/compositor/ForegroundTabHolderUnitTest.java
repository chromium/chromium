// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyFloat;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.view.DragEvent;
import android.view.View;
import android.view.ViewGroup;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.shadows.DragEventBuilder;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.components.embedder_support.view.ContentView;
import org.chromium.ui.base.EventOffsetHandler;

/** Unit tests for {@link ForegroundTabHolder}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ForegroundTabHolderUnitTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private Tab mTab;
    @Mock private Tab mOtherTab;
    @Mock private TabObserver mTabObserver;
    @Mock private ViewGroup.OnHierarchyChangeListener mHierarchyChangeListener;
    @Mock private EventOffsetHandler mEventOffsetHandler;

    private Activity mActivity;
    private ContentView mContentView;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mContentView = ContentView.createContentView(mActivity, /* webContents= */ null);
        when(mTab.getContentView()).thenReturn(mContentView);
        when(mTab.getView()).thenReturn(mContentView);
    }

    @Test
    public void testNoTab_hasNoTabAndNoTrackedView() {
        // Act: create a holder, then make the calls that act on the tab and its ContentView.
        ForegroundTabHolder holder =
                new ForegroundTabHolder(
                        mTabObserver, mHierarchyChangeListener, mEventOffsetHandler);
        holder.updateTrackedTabView();
        holder.setDeferKeepScreenOnChanges(true);

        // Assert: the holder has no tab and tracks no view, and the calls did not fail.
        assertNull(holder.getTab());
        assertNull(holder.getTrackedTabView());
    }

    @Test
    public void testSetTab_addsListenersToContentView() {
        // Act: set a tab that has a ContentView.
        ForegroundTabHolder holder = createHolderWithTab();

        // Assert: the holder tracks the tab's view. The ContentView reports hierarchy changes to
        // the listener and the offsets of drag events to the handler.
        assertEquals(mTab, holder.getTab());
        assertEquals(mContentView, holder.getTrackedTabView());
        View child = new View(mActivity);
        mContentView.addView(child);
        verify(mHierarchyChangeListener).onChildViewAdded(mContentView, child);
        mContentView.onDragEventWithOffset(createDragStartedEvent(), 10, 20);
        verify(mEventOffsetHandler).onPreDispatchDragEvent(DragEvent.ACTION_DRAG_STARTED, 10f, 20f);
    }

    @Test
    public void testSetTab_tabWithoutContentView_tracksTabView() {
        // Arrange: a tab that shows a native page and has no ContentView.
        View nativePageView = new View(mActivity);
        when(mTab.getContentView()).thenReturn(null);
        when(mTab.getView()).thenReturn(nativePageView);

        // Act: set the tab, then make the calls that act on the tracked ContentView.
        ForegroundTabHolder holder = createHolderWithTab();
        holder.setDeferKeepScreenOnChanges(true);
        assertEquals(nativePageView, holder.getTrackedTabView());
        holder.setTab(null);

        // Assert: the calls did not fail, and the holder tracks no view.
        assertNull(holder.getTrackedTabView());
    }

    @Test
    public void testUpdateTrackedTabView_tracksViewThatTabSwappedTo() {
        // Arrange: the tab swaps its ContentView for a native page view. The holder keeps
        // tracking the ContentView.
        ForegroundTabHolder holder = createHolderWithTab();
        View nativePageView = new View(mActivity);
        when(mTab.getView()).thenReturn(nativePageView);
        assertEquals(mContentView, holder.getTrackedTabView());

        // Act: update the tracked view.
        holder.updateTrackedTabView();

        // Assert: the holder tracks the native page view.
        assertEquals(nativePageView, holder.getTrackedTabView());
    }

    @Test
    public void testSetDeferKeepScreenOnChanges_defersUntilTurnedOff() {
        // Arrange: defer keep-screen-on changes, then make one.
        ForegroundTabHolder holder = createHolderWithTab();
        holder.setDeferKeepScreenOnChanges(true);
        mContentView.setKeepScreenOn(true);
        assertFalse(mContentView.getKeepScreenOn());

        // Act: stop deferring.
        holder.setDeferKeepScreenOnChanges(false);

        // Assert: the ContentView applies the deferred change.
        assertTrue(mContentView.getKeepScreenOn());
    }

    @Test
    public void testSetTab_null_removesListenersFromContentView() {
        // Arrange: a holder whose ContentView defers a keep-screen-on change.
        ForegroundTabHolder holder = createHolderWithTab();
        holder.setDeferKeepScreenOnChanges(true);
        mContentView.setKeepScreenOn(true);

        // Act: set no tab.
        holder.setTab(null);

        // Assert: the holder has no tab and tracks no view. The ContentView applies the deferred
        // change. It no longer reports to the listener or the handler, and the holder no longer
        // makes it defer changes.
        assertNull(holder.getTab());
        assertNull(holder.getTrackedTabView());
        assertTrue(mContentView.getKeepScreenOn());
        mContentView.addView(new View(mActivity));
        verify(mHierarchyChangeListener, never()).onChildViewAdded(any(), any());
        mContentView.onDragEventWithOffset(createDragStartedEvent(), 10, 20);
        verify(mEventOffsetHandler, never())
                .onPreDispatchDragEvent(anyInt(), anyFloat(), anyFloat());
        holder.setDeferKeepScreenOnChanges(true);
        mContentView.setKeepScreenOn(false);
        assertFalse(mContentView.getKeepScreenOn());
    }

    @Test
    public void testSetTab_null_afterTabReplacedContentView_usesTrackedContentView() {
        // Arrange: the tab replaces its ContentView while the holder tracks the first one.
        ForegroundTabHolder holder = createHolderWithTab();
        when(mTab.getContentView())
                .thenReturn(ContentView.createContentView(mActivity, /* webContents= */ null));

        // Act: set no tab.
        holder.setTab(null);

        // Assert: the first ContentView no longer reports hierarchy changes to the listener.
        mContentView.addView(new View(mActivity));
        verify(mHierarchyChangeListener, never()).onChildViewAdded(any(), any());
    }

    @Test
    public void testSetTab_otherTab_movesListenersToItsContentView() {
        // Arrange: a holder whose ContentView defers a keep-screen-on change, and a second tab
        // with its own ContentView.
        ForegroundTabHolder holder = createHolderWithTab();
        holder.setDeferKeepScreenOnChanges(true);
        mContentView.setKeepScreenOn(true);
        ContentView otherContentView =
                ContentView.createContentView(mActivity, /* webContents= */ null);
        when(mOtherTab.getContentView()).thenReturn(otherContentView);
        when(mOtherTab.getView()).thenReturn(otherContentView);

        // Act: set the second tab.
        holder.setTab(mOtherTab);

        // Assert: the holder holds the second tab and tracks its view. The first ContentView
        // applies the deferred change and no longer reports to the listener or the handler. The
        // second ContentView reports to both.
        assertEquals(mOtherTab, holder.getTab());
        assertEquals(otherContentView, holder.getTrackedTabView());
        assertTrue(mContentView.getKeepScreenOn());
        mContentView.addView(new View(mActivity));
        verify(mHierarchyChangeListener, never()).onChildViewAdded(any(), any());
        mContentView.onDragEventWithOffset(createDragStartedEvent(), 10, 20);
        verify(mEventOffsetHandler, never())
                .onPreDispatchDragEvent(anyInt(), anyFloat(), anyFloat());
        View child = new View(mActivity);
        otherContentView.addView(child);
        verify(mHierarchyChangeListener).onChildViewAdded(otherContentView, child);
        otherContentView.onDragEventWithOffset(createDragStartedEvent(), 30, 40);
        verify(mEventOffsetHandler).onPreDispatchDragEvent(DragEvent.ACTION_DRAG_STARTED, 30f, 40f);
    }

    @Test
    public void testSetTab_otherTab_movesTabObserverToIt() {
        // Arrange: a holder with a tab. The tab has the tab observer.
        ForegroundTabHolder holder = createHolderWithTab();
        verify(mTab).addObserver(mTabObserver);

        // Act: set a second tab.
        holder.setTab(mOtherTab);

        // Assert: the tab observer is removed from the first tab and added to the second tab.
        verify(mTab).removeObserver(mTabObserver);
        verify(mOtherTab).addObserver(mTabObserver);
    }

    @Test
    public void testSetTab_null_removesTabObserverFromTab() {
        // Arrange: a holder with a tab.
        ForegroundTabHolder holder = createHolderWithTab();

        // Act: set no tab.
        holder.setTab(null);

        // Assert: the tab observer is removed from the tab.
        verify(mTab).removeObserver(mTabObserver);
    }

    private ForegroundTabHolder createHolderWithTab() {
        ForegroundTabHolder holder =
                new ForegroundTabHolder(
                        mTabObserver, mHierarchyChangeListener, mEventOffsetHandler);
        holder.setTab(mTab);
        return holder;
    }

    private static DragEvent createDragStartedEvent() {
        return DragEventBuilder.newBuilder().setAction(DragEvent.ACTION_DRAG_STARTED).build();
    }
}
