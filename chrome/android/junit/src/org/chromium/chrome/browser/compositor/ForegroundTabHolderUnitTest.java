// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyFloat;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.graphics.RectF;
import android.view.DragEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.shadows.DragEventBuilder;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabHidingType;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.components.embedder_support.view.ContentView;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.util.NavigationHandleTestBuilder;
import org.chromium.ui.base.EventForwarder;
import org.chromium.ui.mojom.VirtualKeyboardMode;
import org.chromium.url.GURL;

/** Unit tests for {@link ForegroundTabHolder}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ForegroundTabHolderUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Tab mTab;
    @Mock private Tab mOtherTab;
    @Mock private WebContents mWebContents;
    @Mock private EventForwarder mEventForwarder;
    @Mock private ForegroundTabHolder.Listener mListener;
    @Mock private ViewGroup.OnHierarchyChangeListener mHierarchyChangeListener;
    @Mock private ForegroundTabHolder.ViewportProvider mViewportProvider;

    private Activity mActivity;
    private ContentView mContentView;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mContentView = ContentView.createContentView(mActivity, /* webContents= */ null);
    }

    @Test
    public void testNoTab_hasNoTabAndNoTrackedView() {
        // Act: create a holder, then make the calls that act on the tab and its ContentView.
        ForegroundTabHolder holder =
                new ForegroundTabHolder(mListener, mHierarchyChangeListener, mViewportProvider);
        holder.updateTrackedTabView();
        holder.setDeferKeepScreenOnChanges(true);

        // Assert: the holder has no tab and tracks no view, and the calls did not fail.
        assertNull(holder.getTab());
        assertNull(holder.getTrackedTabView());
    }

    @Test
    public void testGetContentViewAndWebContents_returnThoseOfTab() {
        // Act: set a tab that has a ContentView and a WebContents.
        ForegroundTabHolder holder = createHolderWithTab();

        // Assert: the holder returns the ContentView and the WebContents of the tab.
        assertEquals(mContentView, holder.getContentView());
        assertEquals(mWebContents, holder.getWebContents());
    }

    @Test
    public void testGetContentViewAndWebContents_noTab_returnNull() {
        // Arrange: a holder that had a tab and has none now.
        ForegroundTabHolder holder = createHolderWithTab();
        holder.setTab(null);

        // Assert: the holder returns no ContentView and no WebContents.
        assertNull(holder.getContentView());
        assertNull(holder.getWebContents());
    }

    @Test
    public void testSetTab_addsListenersToContentView() {
        // Arrange: a tab with a WebContents and EventForwarder.
        when(mTab.getWebContents()).thenReturn(mWebContents);
        when(mWebContents.getEventForwarder()).thenReturn(mEventForwarder);

        // Act: set a tab that has a ContentView.
        ForegroundTabHolder holder = createHolderWithTab();

        // Assert: the holder tracks the tab's view. The ContentView reports hierarchy changes to
        // the listener. It applies the offsets of drag events to the EventForwarder of the tab.
        assertEquals(mTab, holder.getTab());
        assertEquals(mContentView, holder.getTrackedTabView());
        View child = new View(mActivity);
        mContentView.addView(child);
        verify(mHierarchyChangeListener).onChildViewAdded(mContentView, child);
        mContentView.onDragEventWithOffset(createDragStartedEvent(), 10, 20);
        verify(mEventForwarder).setDragDispatchingOffset(10f, 20f);
    }

    @Test
    public void testSetTab_tabWithoutContentView_tracksTabView() {
        // Arrange: a tab that shows a native page and has no ContentView.
        View nativePageView = new View(mActivity);
        when(mTab.getContentView()).thenReturn(null);
        when(mTab.getView()).thenReturn(nativePageView);

        // Act: set the tab, then make the calls that act on the tracked ContentView.
        ForegroundTabHolder holder =
                new ForegroundTabHolder(mListener, mHierarchyChangeListener, mViewportProvider);
        holder.setTab(mTab);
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
        // change. It no longer reports to the listener or applies drag event offsets, and the
        // holder no longer makes it defer changes.
        assertNull(holder.getTab());
        assertNull(holder.getTrackedTabView());
        assertTrue(mContentView.getKeepScreenOn());
        mContentView.addView(new View(mActivity));
        verify(mHierarchyChangeListener, never()).onChildViewAdded(any(), any());
        mContentView.onDragEventWithOffset(createDragStartedEvent(), 10, 20);
        // The handler asks the viewport provider on every drag event, so this shows that the
        // ContentView no longer has the handler. The EventForwarder alone does not show it,
        // because the handler does not reach it while the holder has no tab.
        verify(mViewportProvider, never()).getViewportPixel(any());
        verify(mEventForwarder, never()).setDragDispatchingOffset(anyFloat(), anyFloat());
        holder.setDeferKeepScreenOnChanges(true);
        mContentView.setKeepScreenOn(false);
        assertFalse(mContentView.getKeepScreenOn());
    }

    @Test
    public void testSetTab_null_afterTabReplacedContentView_usesTrackedContentView() {
        // Arrange: the tab replaces its ContentView while the holder tracks the first one.
        ContentView replacementContentView =
                ContentView.createContentView(mActivity, /* webContents= */ null);
        when(mTab.getContentView()).thenReturn(mContentView, replacementContentView);
        when(mTab.getView()).thenReturn(mContentView);
        ForegroundTabHolder holder =
                new ForegroundTabHolder(mListener, mHierarchyChangeListener, mViewportProvider);
        holder.setTab(mTab);

        // Act: set no tab.
        holder.setTab(null);

        // Assert: the first ContentView no longer reports hierarchy changes to the listener.
        mContentView.addView(new View(mActivity));
        verify(mHierarchyChangeListener, never()).onChildViewAdded(any(), any());
    }

    @Test
    public void testSetTab_otherTab_movesListenersToItsContentView() {
        // Arrange: a holder whose ContentView defers a keep-screen-on change, and a second tab
        // with its own ContentView and EventForwarder.
        ForegroundTabHolder holder = createHolderWithTab();
        holder.setDeferKeepScreenOnChanges(true);
        mContentView.setKeepScreenOn(true);
        ContentView otherContentView =
                ContentView.createContentView(mActivity, /* webContents= */ null);
        WebContents otherWebContents = mock(WebContents.class);
        EventForwarder otherEventForwarder = mock(EventForwarder.class);
        when(otherWebContents.getEventForwarder()).thenReturn(otherEventForwarder);
        when(mOtherTab.getWebContents()).thenReturn(otherWebContents);
        when(mOtherTab.getContentView()).thenReturn(otherContentView);
        when(mOtherTab.getView()).thenReturn(otherContentView);

        // Act: set the second tab.
        holder.setTab(mOtherTab);

        // Assert: the holder holds the second tab and tracks its view. The first ContentView
        // applies the deferred change. It no longer reports to the listener or applies drag event
        // offsets. The second ContentView reports to the listener and applies the offsets to the
        // EventForwarder of the second tab.
        assertEquals(mOtherTab, holder.getTab());
        assertEquals(otherContentView, holder.getTrackedTabView());
        assertTrue(mContentView.getKeepScreenOn());
        mContentView.addView(new View(mActivity));
        verify(mHierarchyChangeListener, never()).onChildViewAdded(any(), any());
        mContentView.onDragEventWithOffset(createDragStartedEvent(), 10, 20);
        verify(mEventForwarder, never()).setDragDispatchingOffset(anyFloat(), anyFloat());
        verify(otherEventForwarder, never()).setDragDispatchingOffset(anyFloat(), anyFloat());
        View child = new View(mActivity);
        otherContentView.addView(child);
        verify(mHierarchyChangeListener).onChildViewAdded(otherContentView, child);
        otherContentView.onDragEventWithOffset(createDragStartedEvent(), 30, 40);
        verify(otherEventForwarder).setDragDispatchingOffset(30f, 40f);
        verify(mEventForwarder, never()).setDragDispatchingOffset(anyFloat(), anyFloat());
    }

    @Test
    public void testSetTab_otherTab_movesTabObserverToIt() {
        // Arrange: a holder with a tab. The tab has the observer that the holder created.
        ForegroundTabHolder holder = createHolderWithTab();
        TabObserver tabObserver = captureTabObserver(mTab);

        // Act: set a second tab.
        holder.setTab(mOtherTab);

        // Assert: the tab observer is removed from the first tab and added to the second tab.
        verify(mTab).removeObserver(tabObserver);
        verify(mOtherTab).addObserver(tabObserver);
    }

    @Test
    public void testSetTab_null_removesTabObserverFromTab() {
        // Arrange: a holder with a tab. The tab has the observer that the holder created.
        ForegroundTabHolder holder = createHolderWithTab();
        TabObserver tabObserver = captureTabObserver(mTab);

        // Act: set no tab.
        holder.setTab(null);

        // Assert: the tab observer is removed from the tab.
        verify(mTab).removeObserver(tabObserver);
    }

    @Test
    public void testSetTab_otherTab_resetsMotionState() {
        // Arrange: a holder whose tab's content is scrolling and being touched.
        ForegroundTabHolder holder = createHolderWithTab();
        TabObserver tabObserver = captureTabObserver(mTab);
        tabObserver.onContentViewScrollingStateChanged(true);
        tabObserver.onTouchDown();

        // Act: set a second tab.
        holder.setTab(mOtherTab);

        // Assert: the holder reports no scrolling and no motion for the second tab.
        assertFalse(holder.isContentViewScrolling());
        assertFalse(holder.isInMotion());
    }

    @Test
    public void testEventOffsetHandler_touchDown_offsetsTouchByViewportOrigin() {
        // Arrange: a holder with a tab. The viewport starts at (5, 30).
        when(mTab.getWebContents()).thenReturn(mWebContents);
        when(mWebContents.getEventForwarder()).thenReturn(mEventForwarder);
        ForegroundTabHolder holder = createHolderWithTab();
        setViewportOrigin(5f, 30f);

        // Act: pass the start of a touch to the handler.
        holder.getEventOffsetHandler().onInterceptTouchDownEvent(createTouchDownEvent());

        // Assert: touch events for the tab are offset by the viewport origin.
        verify(mEventForwarder).setCurrentTouchOffsetX(-5f);
        verify(mEventForwarder).setCurrentTouchOffsetY(-30f);
    }

    @Test
    public void testEventOffsetHandler_otherTab_offsetsTouchForThatTab() {
        // Arrange: a holder that got a second tab with its own EventForwarder. The viewport
        // starts at (5, 30).
        ForegroundTabHolder holder = createHolderWithTab();
        WebContents otherWebContents = mock(WebContents.class);
        EventForwarder otherEventForwarder = mock(EventForwarder.class);
        when(otherWebContents.getEventForwarder()).thenReturn(otherEventForwarder);
        when(mOtherTab.getWebContents()).thenReturn(otherWebContents);
        holder.setTab(mOtherTab);
        setViewportOrigin(5f, 30f);

        // Act: pass the start of a touch to the handler.
        holder.getEventOffsetHandler().onInterceptTouchDownEvent(createTouchDownEvent());

        // Assert: only the second tab gets the touch offsets.
        verify(otherEventForwarder).setCurrentTouchOffsetX(-5f);
        verify(otherEventForwarder).setCurrentTouchOffsetY(-30f);
        verify(mEventForwarder, never()).setCurrentTouchOffsetX(anyFloat());
        verify(mEventForwarder, never()).setCurrentTouchOffsetY(anyFloat());
    }

    @Test
    public void testGetEventOffsetHandler_noTab_returnsNull() {
        // Arrange: a holder that had a tab and has none now.
        ForegroundTabHolder holder = createHolderWithTab();
        holder.setTab(null);

        // Assert: the holder has no handler to pass events to.
        assertNull(holder.getEventOffsetHandler());
    }

    @Test
    public void testEventOffsetHandler_tabWithoutWebContents_doesNotSetOffsets() {
        // Arrange: a holder whose tab has no WebContents.
        when(mTab.getWebContents()).thenReturn(null);
        ForegroundTabHolder holder = createHolderWithTab();

        // Act: pass the start of a touch to the handler.
        holder.getEventOffsetHandler().onInterceptTouchDownEvent(createTouchDownEvent());

        // Assert: the call did not fail, and no touch offsets are set.
        verify(mEventForwarder, never()).setCurrentTouchOffsetX(anyFloat());
        verify(mEventForwarder, never()).setCurrentTouchOffsetY(anyFloat());
    }

    @Test
    public void testContentChanged_notifiesListener() {
        // Arrange: a holder with a tab.
        createHolderWithTab();
        TabObserver tabObserver = captureTabObserver(mTab);

        // Act: the tab changes its content.
        tabObserver.onContentChanged(mTab);

        // Assert: the holder told the listener.
        verify(mListener).onContentChanged();
    }

    @Test
    public void testWillShowBrowserControls_notifiesListener() {
        // Arrange: a holder with a tab.
        createHolderWithTab();
        TabObserver tabObserver = captureTabObserver(mTab);

        // Act: the tab is about to show the browser controls. Its page opted in to view
        // transitions.
        tabObserver.onWillShowBrowserControls(mTab, /* viewTransitionOptIn= */ true);

        // Assert: the holder told the listener, and passed the opt-in.
        verify(mListener).onWillShowBrowserControls(/* viewTransitionOptIn= */ true);
    }

    @Test
    public void testVirtualKeyboardModeChanged_notifiesListener() {
        // Arrange: a holder with a tab.
        createHolderWithTab();
        TabObserver tabObserver = captureTabObserver(mTab);

        // Act: the page of the tab changes its virtual keyboard mode.
        tabObserver.onVirtualKeyboardModeChanged(mTab, VirtualKeyboardMode.OVERLAYS_CONTENT);

        // Assert: the holder told the listener the new mode.
        verify(mListener).onVirtualKeyboardModeChanged(VirtualKeyboardMode.OVERLAYS_CONTENT);
    }

    @Test
    public void testNavigationCommitted_notifiesListenerOfVirtualKeyboardMode() {
        // Arrange: a holder with a tab. The WebContents of the tab has a virtual keyboard mode.
        createHolderWithTab();
        TabObserver tabObserver = captureTabObserver(mTab);
        when(mTab.getWebContents()).thenReturn(mWebContents);
        when(mWebContents.getVirtualKeyboardMode())
                .thenReturn(VirtualKeyboardMode.OVERLAYS_CONTENT);

        // Act: a navigation to a new document commits in the tab.
        tabObserver.onDidFinishNavigationInPrimaryMainFrame(
                mTab, createNavigation(/* isSameDocument= */ false, /* hasCommitted= */ true));

        // Assert: the holder told the listener the mode of the WebContents.
        verify(mListener).onVirtualKeyboardModeChanged(VirtualKeyboardMode.OVERLAYS_CONTENT);
    }

    @Test
    public void testNavigationSameDocument_doesNotNotifyListener() {
        // Arrange: a holder with a tab.
        createHolderWithTab();
        TabObserver tabObserver = captureTabObserver(mTab);

        // Act: a navigation within the same document commits in the tab.
        tabObserver.onDidFinishNavigationInPrimaryMainFrame(
                mTab, createNavigation(/* isSameDocument= */ true, /* hasCommitted= */ true));

        // Assert: the holder did not tell the listener a virtual keyboard mode.
        verify(mListener, never()).onVirtualKeyboardModeChanged(anyInt());
    }

    @Test
    public void testNavigationNotCommitted_doesNotNotifyListener() {
        // Arrange: a holder with a tab.
        createHolderWithTab();
        TabObserver tabObserver = captureTabObserver(mTab);

        // Act: a navigation to a new document finishes in the tab without committing.
        tabObserver.onDidFinishNavigationInPrimaryMainFrame(
                mTab, createNavigation(/* isSameDocument= */ false, /* hasCommitted= */ false));

        // Assert: the holder did not tell the listener a virtual keyboard mode.
        verify(mListener, never()).onVirtualKeyboardModeChanged(anyInt());
    }

    @Test
    public void testScrollingStarted_isInMotionAndNotifiesListener() {
        // Arrange: a holder with a tab.
        ForegroundTabHolder holder = createHolderWithTab();
        TabObserver tabObserver = captureTabObserver(mTab);

        // Act: the content of the tab starts scrolling.
        tabObserver.onContentViewScrollingStateChanged(true);

        // Assert: the holder reports scrolling and motion. It told the listener that the state
        // changed, but not that scrolling stopped.
        assertTrue(holder.isContentViewScrolling());
        assertTrue(holder.isInMotion());
        verify(mListener).onMotionStateChanged();
        verify(mListener, never()).onContentViewScrollingStopped();
    }

    @Test
    public void testScrollingStopped_isNotInMotionAndNotifiesListener() {
        // Arrange: a holder whose tab's content is scrolling.
        ForegroundTabHolder holder = createHolderWithTab();
        TabObserver tabObserver = captureTabObserver(mTab);
        tabObserver.onContentViewScrollingStateChanged(true);
        clearInvocations(mListener);

        // Act: the content stops scrolling.
        tabObserver.onContentViewScrollingStateChanged(false);

        // Assert: the holder reports no scrolling and no motion. It told the listener that the
        // state changed, and then that scrolling stopped.
        assertFalse(holder.isContentViewScrolling());
        assertFalse(holder.isInMotion());
        InOrder inOrder = inOrder(mListener);
        inOrder.verify(mListener).onMotionStateChanged();
        inOrder.verify(mListener).onContentViewScrollingStopped();
    }

    @Test
    public void testTouchDown_isInMotionAndNotifiesListener() {
        // Arrange: a holder with a tab.
        ForegroundTabHolder holder = createHolderWithTab();
        TabObserver tabObserver = captureTabObserver(mTab);

        // Act: a touch on the content of the tab starts.
        tabObserver.onTouchDown();

        // Assert: the holder reports motion, but no scrolling. It told the listener.
        assertTrue(holder.isInMotion());
        assertFalse(holder.isContentViewScrolling());
        verify(mListener).onMotionStateChanged();
    }

    @Test
    public void testTouchUp_isNotInMotionAndNotifiesListener() {
        // Arrange: a holder whose tab's content is being touched.
        ForegroundTabHolder holder = createHolderWithTab();
        TabObserver tabObserver = captureTabObserver(mTab);
        tabObserver.onTouchDown();
        clearInvocations(mListener);

        // Act: the touch ends.
        tabObserver.onTouchUp();

        // Assert: the holder reports no motion. It told the listener.
        assertFalse(holder.isInMotion());
        verify(mListener).onMotionStateChanged();
    }

    @Test
    public void testHidden_clearsMotionStateBeforeNotifyingListener() {
        // Arrange: a holder whose tab's content is scrolling and being touched. The listener
        // checks the state of the holder when it is told that the tab is hidden.
        ForegroundTabHolder holder = createHolderWithTab();
        TabObserver tabObserver = captureTabObserver(mTab);
        tabObserver.onContentViewScrollingStateChanged(true);
        tabObserver.onTouchDown();
        clearInvocations(mListener);
        doAnswer(
                        invocation -> {
                            assertFalse(holder.isContentViewScrolling());
                            assertFalse(holder.isInMotion());
                            return null;
                        })
                .when(mListener)
                .onHidden();

        // Act: the tab is hidden.
        tabObserver.onHidden(mTab, TabHidingType.ACTIVITY_HIDDEN);

        // Assert: the holder told the listener that the tab is hidden, and nothing else.
        verify(mListener).onHidden();
        verifyNoMoreInteractions(mListener);
    }

    @Test
    public void testResetMotionState_clearsStateWithoutNotifyingListener() {
        // Arrange: a holder whose tab's content is scrolling and being touched.
        ForegroundTabHolder holder = createHolderWithTab();
        TabObserver tabObserver = captureTabObserver(mTab);
        tabObserver.onContentViewScrollingStateChanged(true);
        tabObserver.onTouchDown();
        clearInvocations(mListener);

        // Act: reset the state.
        holder.resetMotionState();

        // Assert: the holder reports no scrolling and no motion. It did not tell the listener.
        assertFalse(holder.isContentViewScrolling());
        assertFalse(holder.isInMotion());
        verifyNoMoreInteractions(mListener);
    }

    @Test
    public void testSetTab_otherTab_resetsIsLastOverlayRectEmptyOfVirtualKeyboardState() {
        // Arrange: a holder whose tab got a non-empty overlay rect last.
        ForegroundTabHolder holder = createHolderWithTab();
        VirtualKeyboardState keyboardState = holder.getVirtualKeyboardState();
        keyboardState.setIsLastOverlayRectEmpty(false);

        // Act: set another tab.
        holder.setTab(mOtherTab);

        // Assert: the holder told its virtual keyboard state that the tab changed, so the flag
        // is reset for the new tab.
        assertTrue(keyboardState.isLastOverlayRectEmpty());
    }

    @Test
    public void testSetTab_otherTab_keepsVirtualKeyboardState() {
        // Arrange: a holder whose virtual keyboard state has a mode that is not the default.
        ForegroundTabHolder holder = createHolderWithTab();
        VirtualKeyboardState keyboardState = holder.getVirtualKeyboardState();
        keyboardState.setMode(VirtualKeyboardMode.OVERLAYS_CONTENT);

        // Act: set another tab.
        holder.setTab(mOtherTab);

        // Assert: the holder keeps the same state object, and the mode stays.
        assertSame(keyboardState, holder.getVirtualKeyboardState());
        assertEquals(VirtualKeyboardMode.OVERLAYS_CONTENT, keyboardState.getMode());
    }

    /** Returns the observer that the holder added to {@code tab}. */
    private static TabObserver captureTabObserver(Tab tab) {
        ArgumentCaptor<TabObserver> captor = ArgumentCaptor.forClass(TabObserver.class);
        verify(tab).addObserver(captor.capture());
        return captor.getValue();
    }

    private static NavigationHandle createNavigation(boolean isSameDocument, boolean hasCommitted) {
        NavigationHandle navigation =
                new NavigationHandleTestBuilder(GURL.emptyGURL())
                        .setIsSameDocument(isSameDocument)
                        .build();
        navigation.callDidFinishForTesting(GURL.emptyGURL(), hasCommitted);
        return navigation;
    }

    /** Makes the viewport provider report a viewport that starts at ({@code left}, {@code top}). */
    private void setViewportOrigin(float left, float top) {
        doAnswer(
                        invocation -> {
                            RectF viewport = invocation.getArgument(0);
                            viewport.set(left, top, left + 100, top + 100);
                            return null;
                        })
                .when(mViewportProvider)
                .getViewportPixel(any());
    }

    private ForegroundTabHolder createHolderWithTab() {
        when(mTab.getContentView()).thenReturn(mContentView);
        when(mTab.getView()).thenReturn(mContentView);
        ForegroundTabHolder holder =
                new ForegroundTabHolder(mListener, mHierarchyChangeListener, mViewportProvider);
        holder.setTab(mTab);
        return holder;
    }

    private static MotionEvent createTouchDownEvent() {
        return MotionEvent.obtain(
                /* downTime= */ 0,
                /* eventTime= */ 0,
                MotionEvent.ACTION_DOWN,
                /* x= */ 1,
                /* y= */ 1,
                /* metaState= */ 0);
    }

    private static DragEvent createDragStartedEvent() {
        return DragEventBuilder.newBuilder().setAction(DragEvent.ACTION_DRAG_STARTED).build();
    }
}
