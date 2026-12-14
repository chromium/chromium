// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content.browser.input;

import static android.view.WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE;

import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNotNull;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.reset;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.res.Configuration;
import android.graphics.Rect;
import android.os.Build;
import android.os.SystemClock;
import android.text.SpannableString;
import android.text.Spanned;
import android.text.style.SuggestionSpan;
import android.view.KeyEvent;
import android.view.View;
import android.view.inputmethod.CorrectionInfo;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;
import android.widget.FrameLayout;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.stubbing.Answer;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.blink.mojom.EventType;
import org.chromium.blink.mojom.InputCursorAnchorInfo;
import org.chromium.blink_public.web.WebInputEventModifier;
import org.chromium.build.annotations.Nullable;
import org.chromium.content.browser.RenderCoordinatesImpl;
import org.chromium.content.browser.webcontents.WebContentsImpl;
import org.chromium.content.common.ContentInternalFeatures;
import org.chromium.content_public.browser.ContentFeatureList;
import org.chromium.content_public.browser.GlobalRenderFrameHostId;
import org.chromium.content_public.browser.ImeEventObserver;
import org.chromium.content_public.browser.InputMethodManagerWrapper;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.common.ContentFeatures;
import org.chromium.ui.accessibility.AccessibilityFeatures;
import org.chromium.ui.base.DeviceInput;
import org.chromium.ui.base.EventForwarder;
import org.chromium.ui.base.ime.TextInputType;
import org.chromium.ui.mojom.ImeTextSpanType;
import org.chromium.ui.mojom.VirtualKeyboardPolicy;
import org.chromium.ui.mojom.VirtualKeyboardVisibilityRequest;
import org.chromium.ui.test.util.TestViewAndroidDelegate;

import java.util.ArrayList;
import java.util.List;

/** Unit tests for {@link ImeAdapterImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures({
    ContentFeatures.ANDROID_PK_AUTOCORRECT_UNDERLINE,
    ContentFeatures.ANDROID_PK_AUTOCORRECT_UNDERLINE_V2,
    ContentFeatureList.ANDROID_MEDIA_INSERTION,
    ContentFeatures.ANDROID_REPLAY_DEL_KEY_EVENT,
    ContentFeatures.RESTRICT_INTERACTIONS_IN_SWIPE_REGION_ON_FULLSCREEN
})
public class ImeAdapterImplTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    private static class TestContainerView extends FrameLayout {
        int mRequestRectangleOnScreen1ArgCount;
        int mRequestRectangleOnScreen3ArgCount;
        boolean mLastRequestRectangleOnScreenImmediate;
        int mLastRequestRectangleOnScreenSource;
        @Nullable Rect mWindowVisibleDisplayFrame;
        boolean mHasWindowFocus = true;
        final List<Runnable> mPostedRunnables = new ArrayList<>();

        TestContainerView() {
            super(ApplicationProvider.getApplicationContext());
        }

        @Override
        public boolean hasWindowFocus() {
            return mHasWindowFocus;
        }

        @Override
        public boolean post(Runnable action) {
            mPostedRunnables.add(action);
            return true;
        }

        void runPostedRunnables() {
            List<Runnable> runnables = new ArrayList<>(mPostedRunnables);
            mPostedRunnables.clear();
            for (Runnable runnable : runnables) {
                runnable.run();
            }
        }

        @Override
        public void getWindowVisibleDisplayFrame(Rect outRect) {
            if (mWindowVisibleDisplayFrame != null) {
                outRect.set(mWindowVisibleDisplayFrame);
            } else {
                super.getWindowVisibleDisplayFrame(outRect);
            }
        }

        @Override
        public boolean requestRectangleOnScreen(Rect rectangle) {
            mRequestRectangleOnScreen1ArgCount++;
            return false;
        }

        @Override
        public boolean requestRectangleOnScreen(Rect rectangle, boolean immediate, int source) {
            mRequestRectangleOnScreen3ArgCount++;
            mLastRequestRectangleOnScreenImmediate = immediate;
            mLastRequestRectangleOnScreenSource = source;
            return false;
        }
    }

    @Mock private WebContentsImpl mWebContentsImpl;
    @Mock private ImeEventObserver mImeEventObserver;
    @Mock private ImeAdapterImpl.Natives mImeAdapterImplJni;
    @Mock private CorrectionInfo mCorrectionInfo;
    @Mock private AutocorrectManager mAutocorrectManager;
    @Mock private InputMethodManagerWrapper mInputMethodManagerWrapper;
    @Mock private EventForwarder mEventForwarder;
    @Mock private RenderFrameHost mRenderFrameHost;
    @Mock private RenderCoordinatesImpl mRenderCoordinatesImpl;
    @Mock private ChromiumBaseInputConnection mInputConnection;
    @Mock private ChromiumBaseInputConnection.Factory mInputConnectionFactory;

    private final TestContainerView mContainerView = new TestContainerView();
    private TestViewAndroidDelegate mViewAndroidDelegate;

    @Before
    public void setUp() {
        ImeAdapterImplJni.setInstanceForTesting(mImeAdapterImplJni);
        when(mImeAdapterImplJni.create(any())).thenReturn(1L);
        Mockito.doAnswer(
                        (Answer<Object>)
                                invocation -> {
                                    WebContents.UserDataFactory factory = invocation.getArgument(1);
                                    return factory.create(mWebContentsImpl);
                                })
                .when(mWebContentsImpl)
                .getOrSetUserData(any(), any());

        mViewAndroidDelegate = new TestViewAndroidDelegate(mContainerView);
        when(mWebContentsImpl.getViewAndroidDelegate()).thenReturn(mViewAndroidDelegate);
        when(mWebContentsImpl.getEventForwarder()).thenReturn(mEventForwarder);
    }

    @Test
    public void testOnNodeAttributeUpdated() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.addEventObserver(mImeEventObserver);

        updateTextInputType(adapter, TextInputType.TEXT);
        verify(mImeEventObserver).onNodeAttributeUpdated(eq(true), eq(false));
        reset(mImeEventObserver);

        updateTextInputType(adapter, TextInputType.TEXT);
        verify(mImeEventObserver, never()).onNodeAttributeUpdated(anyBoolean(), anyBoolean());

        updateTextInputType(adapter, TextInputType.NONE);
        verify(mImeEventObserver).onNodeAttributeUpdated(eq(false), eq(false));
        reset(mImeEventObserver);

        adapter.resetAndHideKeyboard();
        verify(mImeEventObserver, never()).onNodeAttributeUpdated(anyBoolean(), anyBoolean());

        updateTextInputType(adapter, TextInputType.TEXT);
        verify(mImeEventObserver).onNodeAttributeUpdated(eq(true), eq(false));
        reset(mImeEventObserver);

        adapter.resetAndHideKeyboard();
        verify(mImeEventObserver).onNodeAttributeUpdated(eq(false), eq(false));
        reset(mImeEventObserver);
    }

    @Test
    public void testOnUpdateContainerViewReleasesInputConnection() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setInputMethodManagerWrapper(mInputMethodManagerWrapper);
        adapter.setInputConnectionFactory(mInputConnectionFactory);
        adapter.onConnectedToRenderProcess();
        when(mInputConnectionFactory.initializeAndGet(
                        any(), any(), anyInt(), anyInt(), anyInt(), anyInt(), anyInt(), anyInt(),
                        any(), any()))
                .thenReturn(mInputConnection);
        updateTextInputType(adapter, TextInputType.TEXT);
        adapter.onCreateInputConnection(new EditorInfo(), /* allowKeyboardLearning= */ true);
        assertNotNull(adapter.getInputConnectionForTest());

        // Swapping the container view drops the input connection and notifies the factory.
        mViewAndroidDelegate.setContainerView(new TestContainerView());
        assertNull(adapter.getInputConnectionForTest());
        verify(mInputConnection).unblockOnUiThread();
        verify(mInputConnectionFactory).onUpdateContainerView();
    }

    @Test
    public void testOnUpdateContainerViewWithRealFactoryCreatesNewInputConnection() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setInputMethodManagerWrapper(mInputMethodManagerWrapper);
        adapter.onConnectedToRenderProcess();
        updateTextInputType(adapter, TextInputType.TEXT);
        InputConnection firstConnection =
                adapter.onCreateInputConnection(
                        new EditorInfo(), /* allowKeyboardLearning= */ true);
        assertNotNull(firstConnection);

        // Even without a preceding onDetachedFromWindow(), swapping the container view must drop
        // both ImeAdapterImpl's reference and ThreadedInputConnectionFactory's cached connection.
        mViewAndroidDelegate.setContainerView(new TestContainerView());
        assertNull(adapter.getInputConnectionForTest());

        InputConnection secondConnection =
                adapter.onCreateInputConnection(
                        new EditorInfo(), /* allowKeyboardLearning= */ true);
        assertNotNull(secondConnection);
        assertNotSame(firstConnection, secondConnection);
    }

    @Test
    public void testOnUpdateContainerViewAfterDetachWhenImmNotActive() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setInputMethodManagerWrapper(mInputMethodManagerWrapper);
        adapter.onConnectedToRenderProcess();
        when(mInputMethodManagerWrapper.isActive(mContainerView)).thenReturn(false);
        updateTextInputType(adapter, TextInputType.TEXT);
        InputConnection firstConnection =
                adapter.onCreateInputConnection(
                        new EditorInfo(), /* allowKeyboardLearning= */ true);
        assertNotNull(firstConnection);

        // Detaching while IMM is not serving this view leaves mInputConnection set.
        adapter.onDetachedFromWindow();
        assertSame(firstConnection, adapter.getInputConnectionForTest());

        // Moving to a new container view drops the stale connection.
        mViewAndroidDelegate.setContainerView(new TestContainerView());
        assertNull(adapter.getInputConnectionForTest());
    }

    @Test
    public void testOnUpdateContainerViewWithSameViewKeepsInputConnection() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setInputMethodManagerWrapper(mInputMethodManagerWrapper);
        adapter.setInputConnectionFactory(mInputConnectionFactory);
        adapter.onConnectedToRenderProcess();
        when(mInputConnectionFactory.initializeAndGet(
                        any(), any(), anyInt(), anyInt(), anyInt(), anyInt(), anyInt(), anyInt(),
                        any(), any()))
                .thenReturn(mInputConnection);
        updateTextInputType(adapter, TextInputType.TEXT);
        adapter.onCreateInputConnection(new EditorInfo(), /* allowKeyboardLearning= */ true);
        assertSame(mInputConnection, adapter.getInputConnectionForTest());

        // Re-setting the already-current container view must not disrupt the active connection.
        mViewAndroidDelegate.setContainerView(mContainerView);
        assertSame(mInputConnection, adapter.getInputConnectionForTest());
        verify(mInputConnection, never()).unblockOnUiThread();
        verify(mInputConnectionFactory, never()).onUpdateContainerView();
    }

    @Test
    public void testOnUpdateContainerViewWithNullDropsInputConnection() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setInputMethodManagerWrapper(mInputMethodManagerWrapper);
        adapter.setInputConnectionFactory(mInputConnectionFactory);
        adapter.onConnectedToRenderProcess();
        when(mInputConnectionFactory.initializeAndGet(
                        any(), any(), anyInt(), anyInt(), anyInt(), anyInt(), anyInt(), anyInt(),
                        any(), any()))
                .thenReturn(mInputConnection);
        updateTextInputType(adapter, TextInputType.TEXT);
        adapter.onCreateInputConnection(new EditorInfo(), /* allowKeyboardLearning= */ true);

        mViewAndroidDelegate.setContainerView(null);
        assertNull(adapter.getInputConnectionForTest());
        verify(mInputConnection).unblockOnUiThread();
        verify(mInputConnectionFactory).onUpdateContainerView();
    }

    @Test
    public void testRebindsViewAndroidDelegateOnWindowChangeAndRemovesObserverOnDestroy() {
        TestViewAndroidDelegate firstDelegate = mViewAndroidDelegate;
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setInputMethodManagerWrapper(mInputMethodManagerWrapper);
        adapter.setInputConnectionFactory(mInputConnectionFactory);
        adapter.onConnectedToRenderProcess();
        when(mInputConnectionFactory.initializeAndGet(
                        any(), any(), anyInt(), anyInt(), anyInt(), anyInt(), anyInt(), anyInt(),
                        any(), any()))
                .thenReturn(mInputConnection);
        updateTextInputType(adapter, TextInputType.TEXT);
        adapter.onCreateInputConnection(new EditorInfo(), /* allowKeyboardLearning= */ true);

        // Simulate WebContents#setDelegates() replacing the ViewAndroidDelegate.
        TestViewAndroidDelegate secondDelegate =
                new TestViewAndroidDelegate(new TestContainerView());
        when(mWebContentsImpl.getViewAndroidDelegate()).thenReturn(secondDelegate);
        adapter.onWindowAndroidChanged(null);
        assertNull(adapter.getInputConnectionForTest());
        verify(mInputConnection).unblockOnUiThread();
        verify(mInputConnectionFactory).onUpdateContainerView();
        reset(mInputConnection, mInputConnectionFactory);

        // Old delegate is no longer observed.
        firstDelegate.setContainerView(new TestContainerView());
        verify(mInputConnectionFactory, never()).onUpdateContainerView();

        // New delegate is observed.
        secondDelegate.setContainerView(new TestContainerView());
        verify(mInputConnectionFactory).onUpdateContainerView();
        reset(mInputConnectionFactory);

        // destroyFromNative() removes the observer so subsequent changes are ignored.
        adapter.destroyFromNative();
        secondDelegate.setContainerView(new TestContainerView());
        verify(mInputConnectionFactory, never()).onUpdateContainerView();
    }

    private void updateTextInputType(ImeAdapterImpl adapter, @TextInputType int textInputType) {
        adapter.updateState(
                /* textInputType= */ textInputType,
                /* textInputFlags= */ 0,
                /* textInputMode= */ 0,
                /* textInputAction= */ 0,
                /* showIfNeeded= */ false,
                /* alwaysHide= */ false,
                /* text= */ "",
                /* selectionStart= */ 0,
                /* selectionEnd= */ 0,
                /* compositionStart= */ 0,
                /* compositionEnd= */ 0,
                /* replyToRequest= */ false,
                /* lastVkVisibilityRequest= */ 0,
                /* vkPolicy= */ 0,
                /* nodeId= */ 0,
                /* imeTextSpans= */ null);
    }

    private void updateTextInputTypeWithShow(
            ImeAdapterImpl adapter, @TextInputType int textInputType) {
        adapter.updateState(
                /* textInputType= */ textInputType,
                /* textInputFlags= */ 0,
                /* textInputMode= */ 0,
                /* textInputAction= */ 0,
                /* showIfNeeded= */ true,
                /* alwaysHide= */ false,
                /* text= */ "",
                /* selectionStart= */ 0,
                /* selectionEnd= */ 0,
                /* compositionStart= */ 0,
                /* compositionEnd= */ 0,
                /* replyToRequest= */ false,
                /* lastVkVisibilityRequest= */ 0,
                /* vkPolicy= */ 0,
                /* nodeId= */ 0,
                /* imeTextSpans= */ null);
    }

    @Test
    @EnableFeatures({
        ContentInternalFeatures.SCROLL_AFTER_OSK_VIEWPORT_SHRINK_FIX,
        ContentInternalFeatures.SCROLL_FOCUSED_NODE_ON_OSK_VIEWPORT_RESHRINK
    })
    public void testResizeScrollableViewport_keyboardHeightExpandsAfterInitialShow() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.onConnectedToRenderProcess();

        // 1. Focus on an editable node (e.g. Chat input field) and show keyboard.
        updateTextInputType(adapter, TextInputType.TEXT);
        mContainerView.mWindowVisibleDisplayFrame = new Rect(0, 0, 1080, 2400);
        adapter.onShowKeyboardReceiveResult(InputMethodManager.RESULT_SHOWN);

        // 2. Keyboard appears initially, reducing viewport height to 1800.
        mContainerView.mWindowVisibleDisplayFrame.set(0, 0, 1080, 1800);
        adapter.onResizeScrollableViewport(true);

        // Verify the initial scroll into view occurred.
        verify(mWebContentsImpl, times(1)).scrollFocusedEditableNodeIntoView();

        // 3. User enables translate tool in Gboard (or docks from floating mode), expanding
        // keyboard height and reducing visible viewport height further to 1400.
        mContainerView.mWindowVisibleDisplayFrame.set(0, 0, 1080, 1400);
        adapter.onResizeScrollableViewport(true);

        // The focused node should be scrolled into view again so it isn't hidden by the expanded
        // keyboard.
        verify(mWebContentsImpl, times(2)).scrollFocusedEditableNodeIntoView();
    }

    @Test
    @EnableFeatures({
        ContentInternalFeatures.SCROLL_AFTER_OSK_VIEWPORT_SHRINK_FIX,
        ContentInternalFeatures.SCROLL_FOCUSED_NODE_ON_OSK_VIEWPORT_RESHRINK
    })
    public void testResizeScrollableViewport_dockFromFloatingAfterInitialShow() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.onConnectedToRenderProcess();

        // 1. Focus on an editable node (e.g. Chat input field) and show keyboard.
        updateTextInputType(adapter, TextInputType.TEXT);
        mContainerView.mWindowVisibleDisplayFrame = new Rect(0, 0, 1080, 2400);
        adapter.onShowKeyboardReceiveResult(InputMethodManager.RESULT_SHOWN);

        // 2. Keyboard appears initially, reducing viewport height to 1800.
        mContainerView.mWindowVisibleDisplayFrame.set(0, 0, 1080, 1800);
        adapter.onResizeScrollableViewport(true);
        verify(mWebContentsImpl, times(1)).scrollFocusedEditableNodeIntoView();

        // 3. User switches to floating window mode (viewport expands back).
        mContainerView.mWindowVisibleDisplayFrame.set(0, 0, 1080, 2400);
        adapter.onResizeScrollableViewport(false);

        // 4. User switches back to docked mode (viewport height reduces again).
        mContainerView.mWindowVisibleDisplayFrame.set(0, 0, 1080, 1800);
        adapter.onResizeScrollableViewport(true);

        // The focused node should be scrolled into view again upon re-docking.
        verify(mWebContentsImpl, times(2)).scrollFocusedEditableNodeIntoView();
    }

    @Test
    @EnableFeatures(ContentInternalFeatures.SCROLL_AFTER_OSK_VIEWPORT_SHRINK_FIX)
    public void testResizeScrollableViewport_widthChangeCancelsPendingScroll() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.onConnectedToRenderProcess();

        // 1. Focus on an editable node and request keyboard.
        updateTextInputType(adapter, TextInputType.TEXT);
        mContainerView.mWindowVisibleDisplayFrame = new Rect(0, 0, 1080, 2400);
        adapter.onShowKeyboardReceiveResult(InputMethodManager.RESULT_SHOWN);
        Assert.assertFalse(adapter.getFocusPreOSKViewportRectForTesting().isEmpty());

        // 2. Device rotates (width changes from 1080 to 2400).
        mContainerView.mWindowVisibleDisplayFrame = new Rect(0, 0, 2400, 1080);

        // 3. Viewport resize arrives with contentsHeightReduced=true.
        adapter.onResizeScrollableViewport(true);

        // Width mismatch should cancel the pending scroll request without scrolling.
        verify(mWebContentsImpl, never()).scrollFocusedEditableNodeIntoView();
        Assert.assertTrue(adapter.getFocusPreOSKViewportRectForTesting().isEmpty());

        // 4. Also verify width mismatch cancels when contentsHeightReduced=false.
        mContainerView.mWindowVisibleDisplayFrame = new Rect(0, 0, 1080, 2400);
        adapter.onShowKeyboardReceiveResult(InputMethodManager.RESULT_SHOWN);
        Assert.assertFalse(adapter.getFocusPreOSKViewportRectForTesting().isEmpty());

        mContainerView.mWindowVisibleDisplayFrame = new Rect(0, 0, 2400, 1080);
        adapter.onResizeScrollableViewport(false);

        verify(mWebContentsImpl, never()).scrollFocusedEditableNodeIntoView();
        Assert.assertTrue(adapter.getFocusPreOSKViewportRectForTesting().isEmpty());
    }

    @Test
    public void testResizeScrollableViewport_cancelledRequestDoesNotScroll() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.onConnectedToRenderProcess();

        // 1. Focus on an editable node and request keyboard.
        updateTextInputType(adapter, TextInputType.TEXT);
        mContainerView.mWindowVisibleDisplayFrame = new Rect(0, 0, 1080, 2400);
        adapter.onShowKeyboardReceiveResult(InputMethodManager.RESULT_SHOWN);

        // 2. Simulate touch down or cancelled scroll request which clears mFocusPreOSKViewportRect.
        adapter.cancelRequestToScrollFocusedEditableNodeIntoView();

        // 3. Viewport height reduces (e.g. keyboard expands or docks).
        mContainerView.mWindowVisibleDisplayFrame = new Rect(0, 0, 1080, 1800);
        adapter.onResizeScrollableViewport(true);

        // Should NOT scroll into view because the request was cancelled (mFocusPreOSKViewportRect
        // is empty).
        verify(mWebContentsImpl, never()).scrollFocusedEditableNodeIntoView();
    }

    @Test
    public void testResizeScrollableViewport_resetAndHideKeyboardCancelsScroll() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.onConnectedToRenderProcess();

        // 1. Focus on an editable node and request keyboard.
        updateTextInputType(adapter, TextInputType.TEXT);
        mContainerView.mWindowVisibleDisplayFrame = new Rect(0, 0, 1080, 2400);
        adapter.onShowKeyboardReceiveResult(InputMethodManager.RESULT_SHOWN);

        // 2. Reset and hide keyboard, which clears mFocusPreOSKViewportRect.
        adapter.resetAndHideKeyboard();

        // 3. Viewport height reduces.
        mContainerView.mWindowVisibleDisplayFrame = new Rect(0, 0, 1080, 1800);
        adapter.onResizeScrollableViewport(true);

        // Should NOT scroll into view because resetAndHideKeyboard cancelled the request.
        verify(mWebContentsImpl, never()).scrollFocusedEditableNodeIntoView();
    }

    @Test
    public void testResizeScrollableViewport_invalidAdapterReturnsEarly() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        // Do not call onConnectedToRenderProcess(), so isValid() is false.
        Assert.assertFalse(adapter.isValid());

        adapter.onResizeScrollableViewport(true);
        verify(mWebContentsImpl, never()).scrollFocusedEditableNodeIntoView();
    }

    @Test
    public void testResizeScrollableViewport_nullContainerViewReturnsEarly() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.onConnectedToRenderProcess();

        updateTextInputType(adapter, TextInputType.TEXT);
        when(mWebContentsImpl.getViewAndroidDelegate()).thenReturn(null);

        adapter.onResizeScrollableViewport(true);
        verify(mWebContentsImpl, never()).scrollFocusedEditableNodeIntoView();
    }

    @Test
    public void testResizeScrollableViewport_emptyPreOSKViewportRectWhenNodeNotEditable() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.onConnectedToRenderProcess();

        // 1. Not focused on an editable node.
        updateTextInputType(adapter, TextInputType.NONE);
        Assert.assertFalse(adapter.focusedNodeEditable());

        // 2. Viewport height reduces.
        mContainerView.mWindowVisibleDisplayFrame = new Rect(0, 0, 1080, 1800);
        adapter.onResizeScrollableViewport(true);

        // Should not scroll into view when node is not editable.
        verify(mWebContentsImpl, never()).scrollFocusedEditableNodeIntoView();
    }

    @Test
    public void testResizeScrollableViewport_nodeNotEditableCancelsPendingScroll() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.onConnectedToRenderProcess();

        // 1. Focus on an editable node and request keyboard.
        updateTextInputType(adapter, TextInputType.TEXT);
        mContainerView.mWindowVisibleDisplayFrame = new Rect(0, 0, 1080, 2400);
        adapter.onShowKeyboardReceiveResult(InputMethodManager.RESULT_SHOWN);
        Assert.assertFalse(adapter.getFocusPreOSKViewportRectForTesting().isEmpty());

        // 2. Node becomes non-editable before viewport resize completes. Use the MANUAL
        // virtualkeyboardpolicy path so that updateState() does not call hideKeyboard() (which
        // would itself cancel the pending scroll request) and the rect stays armed.
        adapter.updateState(
                /* textInputType= */ TextInputType.NONE,
                /* textInputFlags= */ 0,
                /* textInputMode= */ 0,
                /* textInputAction= */ 0,
                /* showIfNeeded= */ false,
                /* alwaysHide= */ false,
                /* text= */ "",
                /* selectionStart= */ 0,
                /* selectionEnd= */ 0,
                /* compositionStart= */ 0,
                /* compositionEnd= */ 0,
                /* replyToRequest= */ false,
                /* lastVkVisibilityRequest= */ VirtualKeyboardVisibilityRequest.NONE,
                /* vkPolicy= */ VirtualKeyboardPolicy.MANUAL,
                /* nodeId= */ 0,
                /* imeTextSpans= */ null);
        Assert.assertFalse(adapter.focusedNodeEditable());
        Assert.assertFalse(adapter.getFocusPreOSKViewportRectForTesting().isEmpty());

        // 3. Viewport height reduces. This should cancel the pending scroll request.
        mContainerView.mWindowVisibleDisplayFrame = new Rect(0, 0, 1080, 1800);
        adapter.onResizeScrollableViewport(true);
        verify(mWebContentsImpl, never()).scrollFocusedEditableNodeIntoView();
        Assert.assertTrue(adapter.getFocusPreOSKViewportRectForTesting().isEmpty());

        // 4. Even if the node becomes editable again later without a new keyboard show result,
        // a subsequent resize should not scroll because the pending request was cancelled.
        updateTextInputType(adapter, TextInputType.TEXT);
        mContainerView.mWindowVisibleDisplayFrame = new Rect(0, 0, 1080, 1400);
        adapter.onResizeScrollableViewport(true);
        verify(mWebContentsImpl, never()).scrollFocusedEditableNodeIntoView();
    }

    @Test
    @DisableFeatures(ContentInternalFeatures.SCROLL_AFTER_OSK_VIEWPORT_SHRINK_FIX)
    public void testResizeScrollableViewport_legacyGrowthCancelsPendingScroll() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.onConnectedToRenderProcess();

        // 1. Focus on an editable node and request keyboard.
        updateTextInputType(adapter, TextInputType.TEXT);
        mContainerView.mWindowVisibleDisplayFrame = new Rect(0, 0, 1080, 2400);
        adapter.onShowKeyboardReceiveResult(InputMethodManager.RESULT_SHOWN);
        Assert.assertFalse(adapter.getFocusPreOSKViewportRectForTesting().isEmpty());

        // 2. Viewport grows. With the legacy behaviour this cancels the pending request.
        adapter.onResizeScrollableViewport(false);
        Assert.assertTrue(adapter.getFocusPreOSKViewportRectForTesting().isEmpty());

        // 3. Viewport subsequently shrinks; nothing is pending so no scroll happens.
        mContainerView.mWindowVisibleDisplayFrame = new Rect(0, 0, 1080, 1800);
        adapter.onResizeScrollableViewport(true);
        verify(mWebContentsImpl, never()).scrollFocusedEditableNodeIntoView();
    }

    @Test
    @EnableFeatures(ContentInternalFeatures.SCROLL_AFTER_OSK_VIEWPORT_SHRINK_FIX)
    @DisableFeatures(ContentInternalFeatures.SCROLL_FOCUSED_NODE_ON_OSK_VIEWPORT_RESHRINK)
    public void testResizeScrollableViewport_reshrinkDisabledScrollsOnlyOncePerShow() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.onConnectedToRenderProcess();

        // 1. Focus on an editable node and show keyboard.
        updateTextInputType(adapter, TextInputType.TEXT);
        mContainerView.mWindowVisibleDisplayFrame = new Rect(0, 0, 1080, 2400);
        adapter.onShowKeyboardReceiveResult(InputMethodManager.RESULT_SHOWN);

        // 2. Keyboard appears initially, reducing viewport height to 1800.
        mContainerView.mWindowVisibleDisplayFrame.set(0, 0, 1080, 1800);
        adapter.onResizeScrollableViewport(true);
        verify(mWebContentsImpl, times(1)).scrollFocusedEditableNodeIntoView();
        // Legacy behaviour: the request is consumed after the first scroll.
        Assert.assertTrue(adapter.getFocusPreOSKViewportRectForTesting().isEmpty());

        // 3. Keyboard grows further (e.g. Gboard Translate); no further scroll happens.
        mContainerView.mWindowVisibleDisplayFrame.set(0, 0, 1080, 1400);
        adapter.onResizeScrollableViewport(true);
        verify(mWebContentsImpl, times(1)).scrollFocusedEditableNodeIntoView();

        // 4. Re-arm, then grow the display frame. With the kill switch off the baseline is not
        // raised, so a subsequent shrink that is still taller than the baseline does not scroll.
        mContainerView.mWindowVisibleDisplayFrame.set(0, 0, 1080, 2400);
        adapter.onShowKeyboardReceiveResult(InputMethodManager.RESULT_SHOWN);
        mContainerView.mWindowVisibleDisplayFrame.set(0, 0, 1080, 2600);
        adapter.onResizeScrollableViewport(false);
        Assert.assertEquals(
                new Rect(0, 0, 1080, 2400), adapter.getFocusPreOSKViewportRectForTesting());
        mContainerView.mWindowVisibleDisplayFrame.set(0, 0, 1080, 2500);
        adapter.onResizeScrollableViewport(true);
        verify(mWebContentsImpl, times(1)).scrollFocusedEditableNodeIntoView();
        Assert.assertTrue(adapter.getFocusPreOSKViewportRectForTesting().isEmpty());
    }

    @Test
    @DisableFeatures(ContentInternalFeatures.SCROLL_FOCUSED_NODE_ON_OSK_VIEWPORT_RESHRINK)
    public void testShowKeyboardReceiveResult_reshrinkDisabledUnchangedShownDoesNotArm() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.onConnectedToRenderProcess();

        // 1. Focus on an editable node when keyboard is already shown.
        updateTextInputType(adapter, TextInputType.TEXT);
        mContainerView.mWindowVisibleDisplayFrame = new Rect(0, 0, 1080, 1800);
        adapter.onShowKeyboardReceiveResult(InputMethodManager.RESULT_UNCHANGED_SHOWN);

        // Immediate scroll into view still happens, but no baseline is recorded.
        verify(mWebContentsImpl, times(1)).scrollFocusedEditableNodeIntoView();
        Assert.assertTrue(adapter.getFocusPreOSKViewportRectForTesting().isEmpty());

        // 2. Keyboard height expands further; no additional scroll.
        mContainerView.mWindowVisibleDisplayFrame.set(0, 0, 1080, 1400);
        adapter.onResizeScrollableViewport(true);
        verify(mWebContentsImpl, times(1)).scrollFocusedEditableNodeIntoView();
    }

    @Test
    @EnableFeatures({
        ContentInternalFeatures.SCROLL_AFTER_OSK_VIEWPORT_SHRINK_FIX,
        ContentInternalFeatures.SCROLL_FOCUSED_NODE_ON_OSK_VIEWPORT_RESHRINK
    })
    public void
            testShowKeyboardReceiveResult_unchangedShownRecordsFrameAndSubsequentResizeScrolls() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.onConnectedToRenderProcess();

        // 1. Focus on an editable node when keyboard is already shown.
        updateTextInputType(adapter, TextInputType.TEXT);
        mContainerView.mWindowVisibleDisplayFrame = new Rect(0, 0, 1080, 1800);
        adapter.onShowKeyboardReceiveResult(InputMethodManager.RESULT_UNCHANGED_SHOWN);

        // Immediate scroll into view happens on RESULT_UNCHANGED_SHOWN.
        verify(mWebContentsImpl, times(1)).scrollFocusedEditableNodeIntoView();

        // 2. Keyboard height expands further (e.g. translate tool), reducing viewport to 1400.
        mContainerView.mWindowVisibleDisplayFrame.set(0, 0, 1080, 1400);
        adapter.onResizeScrollableViewport(true);

        // Should scroll into view again because RESULT_UNCHANGED_SHOWN recorded the display frame
        // baseline.
        verify(mWebContentsImpl, times(2)).scrollFocusedEditableNodeIntoView();
    }

    @Test
    @EnableFeatures({
        ContentInternalFeatures.SCROLL_AFTER_OSK_VIEWPORT_SHRINK_FIX,
        ContentInternalFeatures.SCROLL_FOCUSED_NODE_ON_OSK_VIEWPORT_RESHRINK
    })
    public void
            testShowKeyboardReceiveResult_unchangedShownDoesNotOverwritePendingPreOSKViewportRect() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.onConnectedToRenderProcess();

        // 1. Initial keyboard show sets pending pre-OSK viewport rect.
        updateTextInputType(adapter, TextInputType.TEXT);
        mContainerView.mWindowVisibleDisplayFrame = new Rect(0, 0, 1080, 2400);
        adapter.onShowKeyboardReceiveResult(InputMethodManager.RESULT_SHOWN);
        Assert.assertEquals(
                new Rect(0, 0, 1080, 2400), adapter.getFocusPreOSKViewportRectForTesting());

        // 2. Window display frame updates before resize event arrives.
        mContainerView.mWindowVisibleDisplayFrame = new Rect(0, 0, 1080, 1800);

        // 3. Secondary show request returns RESULT_UNCHANGED_SHOWN while resize is still pending.
        adapter.onShowKeyboardReceiveResult(InputMethodManager.RESULT_UNCHANGED_SHOWN);

        // Pre-OSK viewport rect should NOT be overwritten by RESULT_UNCHANGED_SHOWN.
        Assert.assertEquals(
                new Rect(0, 0, 1080, 2400), adapter.getFocusPreOSKViewportRectForTesting());
        // Immediate scroll occurs on RESULT_UNCHANGED_SHOWN.
        verify(mWebContentsImpl, times(1)).scrollFocusedEditableNodeIntoView();

        // 4. Subsequent viewport resize arrives with reduced height relative to the initial rect.
        adapter.onResizeScrollableViewport(true);

        // The resize still triggers scroll because the original baseline (2400) was preserved.
        verify(mWebContentsImpl, times(2)).scrollFocusedEditableNodeIntoView();
    }

    @Test
    @EnableFeatures(ContentFeatureList.ANDROID_FORCE_TEXT_INPUT_STATE_UPDATE_UPON_FOCUS)
    public void testOnViewFocusChangedGainedCallsRequestTextInputStateUpdate() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.onConnectedToRenderProcess();

        adapter.onViewFocusChanged(/* gainFocus= */ true, /* hideKeyboardOnBlur= */ true);
        verify(mImeAdapterImplJni).requestTextInputStateUpdate(anyLong());
    }

    private void updateTextInputState(
            ImeAdapterImpl adapter, @TextInputType int textInputType, int nodeId) {
        adapter.updateState(
                /* textInputType= */ textInputType,
                /* textInputFlags= */ 0,
                /* textInputMode= */ 0,
                /* textInputAction= */ 0,
                /* showIfNeeded= */ textInputType != TextInputType.NONE,
                /* alwaysHide= */ false,
                /* text= */ "",
                /* selectionStart= */ 0,
                /* selectionEnd= */ 0,
                /* compositionStart= */ -1,
                /* compositionEnd= */ -1,
                /* replyToRequest= */ false,
                /* lastVkVisibilityRequest= */ 0,
                /* vkPolicy= */ 0,
                /* nodeId= */ nodeId,
                /* imeTextSpans= */ null);
    }

    @Test
    @EnableFeatures({
        ContentFeatureList.ANDROID_FORCE_TEXT_INPUT_STATE_UPDATE_UPON_FOCUS,
        ContentFeatures.ANDROID_FORCE_TEXT_INPUT_STATE_UPDATE_UPON_WINDOW_FOCUS
    })
    public void testOnWindowFocusChangedLostPreservesEditableStateWithoutHidingKeyboard() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setInputMethodManagerWrapper(mInputMethodManagerWrapper);
        adapter.addEventObserver(mImeEventObserver);
        adapter.onConnectedToRenderProcess();

        // Focus an editable text field.
        adapter.focusedNodeChanged(/* isEditable= */ true, 0, 0, 100, 100);
        updateTextInputState(adapter, TextInputType.TEXT, /* nodeId= */ 42);
        reset(mInputMethodManagerWrapper);
        reset(mImeEventObserver);

        // Window focus is lost (e.g. IME picker dialog, notification shade, overlays).
        adapter.onWindowFocusChanged(/* gainFocus= */ false);

        // Verify that editable state is preserved, the keyboard is NOT hidden, and observers are
        // not notified of a spurious editable->non-editable transition.
        Assert.assertTrue(adapter.focusedNodeEditable());
        Assert.assertTrue(adapter.onCheckIsTextEditor());
        verify(mInputMethodManagerWrapper, never()).hideSoftInputFromWindow(any(), anyInt(), any());
        verify(mInputMethodManagerWrapper, never()).restartInput(any());
        verify(mImeEventObserver, never()).onNodeAttributeUpdated(anyBoolean(), anyBoolean());
    }

    @Test
    @EnableFeatures({
        ContentFeatureList.ANDROID_FORCE_TEXT_INPUT_STATE_UPDATE_UPON_FOCUS,
        ContentFeatures.ANDROID_FORCE_TEXT_INPUT_STATE_UPDATE_UPON_WINDOW_FOCUS
    })
    public void testOnWindowFocusChangedGainedDoesNotShowKeyboardWithoutHardwareKeyboard() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setInputMethodManagerWrapper(mInputMethodManagerWrapper);
        adapter.onConnectedToRenderProcess();

        // Focus an editable text field on a touch-only device (KEYBOARD_NOKEYS).
        adapter.focusedNodeChanged(/* isEditable= */ true, 0, 0, 100, 100);
        updateTextInputState(adapter, TextInputType.TEXT, /* nodeId= */ 42);
        reset(mInputMethodManagerWrapper);

        adapter.onWindowFocusChanged(/* gainFocus= */ false);
        adapter.onWindowFocusChanged(/* gainFocus= */ true);
        Assert.assertTrue(mContainerView.mPostedRunnables.isEmpty());
        mContainerView.runPostedRunnables();

        verify(mImeAdapterImplJni, never()).requestTextInputStateUpdate(anyLong());
        verify(mInputMethodManagerWrapper, never()).showSoftInput(any(), anyInt(), any());
        verify(mInputMethodManagerWrapper, never()).restartInput(any());
    }

    @Test
    @EnableFeatures({
        ContentFeatureList.ANDROID_FORCE_TEXT_INPUT_STATE_UPDATE_UPON_FOCUS,
        ContentFeatures.ANDROID_FORCE_TEXT_INPUT_STATE_UPDATE_UPON_WINDOW_FOCUS
    })
    public void testOnWindowFocusChangedGainedPostsShowSoftKeyboardWhenHardwareKeyboardAttached() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setInputMethodManagerWrapper(mInputMethodManagerWrapper);
        adapter.onConnectedToRenderProcess();

        Configuration config = new Configuration();
        config.keyboard = Configuration.KEYBOARD_QWERTY;
        adapter.onConfigurationChanged(config);

        // Initial focus on node 42.
        adapter.focusedNodeChanged(/* isEditable= */ true, 0, 0, 100, 100);
        updateTextInputState(adapter, TextInputType.TEXT, /* nodeId= */ 42);
        reset(mInputMethodManagerWrapper);

        mContainerView.mHasWindowFocus = false;
        adapter.onWindowFocusChanged(/* gainFocus= */ false);
        verify(mInputMethodManagerWrapper, never()).showSoftInput(any(), anyInt(), any());

        mContainerView.mHasWindowFocus = true;
        adapter.onWindowFocusChanged(/* gainFocus= */ true);
        // Deferred until after InputMethodManager.onPostWindowFocus() completes.
        verify(mInputMethodManagerWrapper, never()).showSoftInput(any(), anyInt(), any());
        Assert.assertEquals(1, mContainerView.mPostedRunnables.size());

        mContainerView.runPostedRunnables();
        verify(mInputMethodManagerWrapper, times(1))
                .showSoftInput(eq(mContainerView), eq(0), any());
        verify(mInputMethodManagerWrapper, never()).restartInput(any());
        verify(mImeAdapterImplJni, never()).requestTextInputStateUpdate(anyLong());
    }

    @Test
    @EnableFeatures({
        ContentFeatureList.ANDROID_FORCE_TEXT_INPUT_STATE_UPDATE_UPON_FOCUS,
        ContentFeatures.ANDROID_FORCE_TEXT_INPUT_STATE_UPDATE_UPON_WINDOW_FOCUS
    })
    public void testOnWindowFocusChangedGainedSkipsPostedShowIfWindowFocusLostAgain() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setInputMethodManagerWrapper(mInputMethodManagerWrapper);
        adapter.onConnectedToRenderProcess();

        Configuration config = new Configuration();
        config.keyboard = Configuration.KEYBOARD_QWERTY;
        adapter.onConfigurationChanged(config);

        adapter.focusedNodeChanged(/* isEditable= */ true, 0, 0, 100, 100);
        updateTextInputState(adapter, TextInputType.TEXT, /* nodeId= */ 42);
        reset(mInputMethodManagerWrapper);

        mContainerView.mHasWindowFocus = true;
        adapter.onWindowFocusChanged(/* gainFocus= */ true);
        Assert.assertEquals(1, mContainerView.mPostedRunnables.size());

        // Window loses focus again before the posted runnable executes.
        mContainerView.mHasWindowFocus = false;
        adapter.onWindowFocusChanged(/* gainFocus= */ false);
        mContainerView.runPostedRunnables();

        verify(mInputMethodManagerWrapper, never()).showSoftInput(any(), anyInt(), any());
    }

    @Test
    @EnableFeatures({
        ContentFeatureList.ANDROID_FORCE_TEXT_INPUT_STATE_UPDATE_UPON_FOCUS,
        ContentFeatures.ANDROID_FORCE_TEXT_INPUT_STATE_UPDATE_UPON_WINDOW_FOCUS
    })
    public void testOnWindowFocusChangedGainedDoesNotPostShowWhenNoActiveTextInput() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setInputMethodManagerWrapper(mInputMethodManagerWrapper);
        adapter.onConnectedToRenderProcess();

        Configuration config = new Configuration();
        config.keyboard = Configuration.KEYBOARD_QWERTY;
        adapter.onConfigurationChanged(config);

        adapter.onWindowFocusChanged(/* gainFocus= */ true);
        Assert.assertTrue(mContainerView.mPostedRunnables.isEmpty());

        verify(mImeAdapterImplJni, never()).requestTextInputStateUpdate(anyLong());
        verify(mInputMethodManagerWrapper, never()).showSoftInput(any(), anyInt(), any());
    }

    private void updateTextInputStateWithVisibility(
            ImeAdapterImpl adapter,
            @TextInputType int textInputType,
            int nodeId,
            boolean showIfNeeded,
            boolean alwaysHide) {
        adapter.updateState(
                /* textInputType= */ textInputType,
                /* textInputFlags= */ 0,
                /* textInputMode= */ 0,
                /* textInputAction= */ 0,
                /* showIfNeeded= */ showIfNeeded,
                /* alwaysHide= */ alwaysHide,
                /* text= */ "",
                /* selectionStart= */ 0,
                /* selectionEnd= */ 0,
                /* compositionStart= */ -1,
                /* compositionEnd= */ -1,
                /* replyToRequest= */ false,
                /* lastVkVisibilityRequest= */ 0,
                /* vkPolicy= */ 0,
                /* nodeId= */ nodeId,
                /* imeTextSpans= */ null);
    }

    @Test
    @EnableFeatures(ContentInternalFeatures.ANDROID_RESTART_INPUT_AFTER_HIDDEN_STATE_UPDATE)
    public void testRestartInputDeferredWhileKeyboardIsAlwaysHidden() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setInputMethodManagerWrapper(mInputMethodManagerWrapper);
        adapter.onConnectedToRenderProcess();

        // Focus a text field and show the keyboard.
        updateTextInputStateWithVisibility(
                adapter, TextInputType.TEXT, /* nodeId= */ 1, true, /* alwaysHide= */ false);
        verify(mInputMethodManagerWrapper).restartInput(mContainerView);
        reset(mInputMethodManagerWrapper);

        // Focus a password field while the keyboard is suppressed, e.g. while autofill intends to
        // show a bottom sheet. Input must not be restarted while the keyboard is hidden.
        updateTextInputStateWithVisibility(
                adapter, TextInputType.PASSWORD, /* nodeId= */ 2, true, /* alwaysHide= */ true);
        verify(mInputMethodManagerWrapper, never()).restartInput(any());
        verify(mInputMethodManagerWrapper, never()).showSoftInput(any(), anyInt(), any());

        // Once suppression ends, the IME must get the password field's EditorInfo before the
        // keyboard is shown.
        updateTextInputStateWithVisibility(
                adapter, TextInputType.PASSWORD, /* nodeId= */ 2, true, /* alwaysHide= */ false);
        InOrder inOrder = Mockito.inOrder(mInputMethodManagerWrapper);
        inOrder.verify(mInputMethodManagerWrapper).restartInput(mContainerView);
        inOrder.verify(mInputMethodManagerWrapper).showSoftInput(eq(mContainerView), eq(0), any());
        reset(mInputMethodManagerWrapper);

        // The deferred restart happens only once.
        updateTextInputStateWithVisibility(
                adapter, TextInputType.PASSWORD, /* nodeId= */ 2, true, /* alwaysHide= */ false);
        verify(mInputMethodManagerWrapper, never()).restartInput(any());
    }

    @Test
    @DisableFeatures(ContentInternalFeatures.ANDROID_RESTART_INPUT_AFTER_HIDDEN_STATE_UPDATE)
    public void testRestartInputNotDeferredWhenFeatureDisabled() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setInputMethodManagerWrapper(mInputMethodManagerWrapper);
        adapter.onConnectedToRenderProcess();

        updateTextInputStateWithVisibility(
                adapter, TextInputType.TEXT, /* nodeId= */ 1, true, /* alwaysHide= */ false);
        reset(mInputMethodManagerWrapper);

        updateTextInputStateWithVisibility(
                adapter, TextInputType.PASSWORD, /* nodeId= */ 2, true, /* alwaysHide= */ true);
        updateTextInputStateWithVisibility(
                adapter, TextInputType.PASSWORD, /* nodeId= */ 2, true, /* alwaysHide= */ false);
        verify(mInputMethodManagerWrapper, never()).restartInput(any());
    }

    @Test
    @EnableFeatures(ContentFeatureList.ANDROID_CAPTURE_KEY_EVENTS)
    public void testSendCompositionToNative() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.onConnectedToRenderProcess();

        // sendCompositionToNative() sends the committed text to native.
        adapter.sendCompositionToNative("abc", 3, true, 0);
        verify(mImeAdapterImplJni)
                .sendKeyEvent(
                        anyLong(),
                        isNull(),
                        eq(EventType.RAW_KEY_DOWN),
                        eq(0),
                        anyLong(),
                        eq(ImeAdapterImpl.COMPOSITION_KEY_CODE),
                        eq(0),
                        eq(false),
                        eq(0));
        verify(mImeAdapterImplJni).commitText(anyLong(), any(), eq("abc"), eq("abc"), eq(3));
        verify(mImeAdapterImplJni)
                .sendKeyEvent(
                        anyLong(),
                        isNull(),
                        eq(EventType.KEY_UP),
                        eq(0),
                        anyLong(),
                        eq(ImeAdapterImpl.COMPOSITION_KEY_CODE),
                        eq(0),
                        eq(false),
                        eq(0));
        reset(mImeAdapterImplJni);

        // If there was a corresponding key down event, call sendKeyEvent() instead.
        long time1 = SystemClock.uptimeMillis();
        KeyEvent event1 =
                new KeyEvent(
                        time1,
                        time1,
                        KeyEvent.ACTION_DOWN,
                        KeyEvent.KEYCODE_A,
                        0,
                        KeyEvent.META_SHIFT_ON);
        adapter.onKeyPreIme(event1.getKeyCode(), event1);
        adapter.sendCompositionToNative("A", 1, true, 0);
        verify(mImeAdapterImplJni)
                .sendKeyEvent(
                        anyLong(),
                        isNotNull(),
                        eq(EventType.KEY_DOWN),
                        eq(WebInputEventModifier.SHIFT_KEY),
                        eq(time1),
                        eq(event1.getKeyCode()),
                        eq(event1.getScanCode()),
                        eq(false),
                        eq(event1.getUnicodeChar()));
        verify(mImeAdapterImplJni, never()).commitText(anyLong(), any(), any(), any(), anyInt());
        reset(mImeAdapterImplJni);

        // Test ALT_RIGHT_ON (AltGr).
        long timeAltGr = SystemClock.uptimeMillis();
        KeyEvent eventAltGr =
                new KeyEvent(
                        timeAltGr,
                        timeAltGr,
                        KeyEvent.ACTION_DOWN,
                        KeyEvent.KEYCODE_A,
                        0,
                        KeyEvent.META_ALT_RIGHT_ON);
        adapter.onKeyPreIme(eventAltGr.getKeyCode(), eventAltGr);
        adapter.sendCompositionToNative("a", 1, true, 0);
        verify(mImeAdapterImplJni)
                .sendKeyEvent(
                        anyLong(),
                        isNotNull(),
                        eq(EventType.KEY_DOWN),
                        eq(WebInputEventModifier.ALT_GR_KEY),
                        eq(timeAltGr),
                        eq(eventAltGr.getKeyCode()),
                        eq(eventAltGr.getScanCode()),
                        eq(false),
                        eq(eventAltGr.getUnicodeChar()));
        verify(mImeAdapterImplJni, never()).commitText(anyLong(), any(), any(), any(), anyInt());
        reset(mImeAdapterImplJni);

        // Ignore events that are too old or don't match with the committed text.
        long time2 = SystemClock.uptimeMillis() - 60 * 1000;
        KeyEvent event2 =
                new KeyEvent(
                        time2,
                        time2,
                        KeyEvent.ACTION_DOWN,
                        KeyEvent.KEYCODE_B,
                        0,
                        KeyEvent.META_SHIFT_ON);
        long time3 = SystemClock.uptimeMillis();
        KeyEvent event3 =
                new KeyEvent(
                        time3,
                        time3,
                        KeyEvent.ACTION_DOWN,
                        KeyEvent.KEYCODE_C,
                        0,
                        KeyEvent.META_SHIFT_ON);
        long time4 = SystemClock.uptimeMillis();
        KeyEvent event4 =
                new KeyEvent(
                        time4,
                        time4,
                        KeyEvent.ACTION_DOWN,
                        KeyEvent.KEYCODE_B,
                        0,
                        KeyEvent.META_SHIFT_ON);
        adapter.onKeyPreIme(event2.getKeyCode(), event2);
        adapter.onKeyPreIme(event3.getKeyCode(), event3);
        adapter.onKeyPreIme(event4.getKeyCode(), event4);
        adapter.sendCompositionToNative("B", 1, true, 0);
        verify(mImeAdapterImplJni)
                .sendKeyEvent(
                        anyLong(),
                        isNotNull(),
                        eq(EventType.KEY_DOWN),
                        eq(WebInputEventModifier.SHIFT_KEY),
                        eq(time4),
                        eq(event4.getKeyCode()),
                        eq(event4.getScanCode()),
                        eq(false),
                        eq(event4.getUnicodeChar()));
        verify(mImeAdapterImplJni, never()).commitText(anyLong(), any(), any(), any(), anyInt());
    }

    @Test
    @EnableFeatures({
        ContentFeatureList.ANDROID_CAPTURE_KEY_EVENTS,
        ContentFeatures.ANDROID_REPLAY_DEL_KEY_EVENT
    })
    public void testDeleteSurroundingText_replayKeyDownBackspaceEvent() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.onConnectedToRenderProcess();

        // When no KEYCODE_DEL is captured, deleteSurroundingText sends placeholder key
        // events and calls deleteSurroundingText.
        adapter.deleteSurroundingText(1, 0);
        verify(mImeAdapterImplJni)
                .sendKeyEvent(
                        anyLong(),
                        isNull(),
                        eq(EventType.RAW_KEY_DOWN),
                        eq(0),
                        anyLong(),
                        eq(ImeAdapterImpl.COMPOSITION_KEY_CODE),
                        eq(0),
                        eq(false),
                        eq(0));
        verify(mImeAdapterImplJni).deleteSurroundingText(anyLong(), eq(1), eq(0));
        reset(mImeAdapterImplJni);

        // When KEYCODE_DEL is captured, deleteSurroundingText replays the
        // KEY_DOWN event instead.
        long time = SystemClock.uptimeMillis();
        KeyEvent delEvent =
                new KeyEvent(time, time, KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_DEL, 0, 0);
        adapter.onKeyPreIme(delEvent.getKeyCode(), delEvent);
        adapter.deleteSurroundingText(1, 0);
        verify(mImeAdapterImplJni)
                .sendKeyEvent(
                        anyLong(),
                        isNotNull(),
                        eq(EventType.KEY_DOWN),
                        eq(0),
                        eq(time),
                        eq(delEvent.getKeyCode()),
                        eq(delEvent.getScanCode()),
                        eq(false),
                        eq(0));
        verify(mImeAdapterImplJni, never()).deleteSurroundingText(anyLong(), anyInt(), anyInt());
        reset(mImeAdapterImplJni);

        // When beforeLength != 1 or afterLength != 0, it should not replay the DEL event.
        adapter.onKeyPreIme(delEvent.getKeyCode(), delEvent);
        adapter.deleteSurroundingText(2, 0);
        verify(mImeAdapterImplJni).deleteSurroundingText(anyLong(), eq(2), eq(0));
        verify(mImeAdapterImplJni, never())
                .sendKeyEvent(
                        anyLong(),
                        isNotNull(),
                        eq(EventType.KEY_DOWN),
                        anyInt(),
                        anyLong(),
                        eq(delEvent.getKeyCode()),
                        anyInt(),
                        anyBoolean(),
                        anyInt());
        reset(mImeAdapterImplJni);

        adapter.onKeyPreIme(delEvent.getKeyCode(), delEvent);
        adapter.deleteSurroundingText(0, 1);
        verify(mImeAdapterImplJni).deleteSurroundingText(anyLong(), eq(0), eq(1));
        verify(mImeAdapterImplJni, never())
                .sendKeyEvent(
                        anyLong(),
                        isNotNull(),
                        eq(EventType.KEY_DOWN),
                        anyInt(),
                        anyLong(),
                        eq(delEvent.getKeyCode()),
                        anyInt(),
                        anyBoolean(),
                        anyInt());
    }

    @Test
    @EnableFeatures({
        ContentFeatureList.ANDROID_CAPTURE_KEY_EVENTS,
        ContentFeatures.ANDROID_REPLAY_DEL_KEY_EVENT
    })
    public void testDeleteSurroundingTextInCodePoints_replayKeyDownBackspaceEvent() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.onConnectedToRenderProcess();

        // When no KEYCODE_DEL is captured, deleteSurroundingTextInCodePoints sends placeholder key
        // events and calls deleteSurroundingTextInCodePoints.
        adapter.deleteSurroundingTextInCodePoints(1, 0);
        verify(mImeAdapterImplJni)
                .sendKeyEvent(
                        anyLong(),
                        isNull(),
                        eq(EventType.RAW_KEY_DOWN),
                        eq(0),
                        anyLong(),
                        eq(ImeAdapterImpl.COMPOSITION_KEY_CODE),
                        eq(0),
                        eq(false),
                        eq(0));
        verify(mImeAdapterImplJni).deleteSurroundingTextInCodePoints(anyLong(), eq(1), eq(0));
        reset(mImeAdapterImplJni);

        // When KEYCODE_DEL is captured, deleteSurroundingTextInCodePoints replays the
        // KEY_DOWN event instead.
        long time = SystemClock.uptimeMillis();
        KeyEvent delEvent =
                new KeyEvent(time, time, KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_DEL, 0, 0);
        adapter.onKeyPreIme(delEvent.getKeyCode(), delEvent);
        adapter.deleteSurroundingTextInCodePoints(1, 0);
        verify(mImeAdapterImplJni)
                .sendKeyEvent(
                        anyLong(),
                        isNotNull(),
                        eq(EventType.KEY_DOWN),
                        eq(0),
                        eq(time),
                        eq(delEvent.getKeyCode()),
                        eq(delEvent.getScanCode()),
                        eq(false),
                        eq(0));
        verify(mImeAdapterImplJni, never())
                .deleteSurroundingTextInCodePoints(anyLong(), anyInt(), anyInt());
        reset(mImeAdapterImplJni);

        // When beforeLength != 1 or afterLength != 0, it should not replay the DEL event.
        adapter.onKeyPreIme(delEvent.getKeyCode(), delEvent);
        adapter.deleteSurroundingTextInCodePoints(2, 0);
        verify(mImeAdapterImplJni).deleteSurroundingTextInCodePoints(anyLong(), eq(2), eq(0));
        verify(mImeAdapterImplJni, never())
                .sendKeyEvent(
                        anyLong(),
                        isNotNull(),
                        eq(EventType.KEY_DOWN),
                        anyInt(),
                        anyLong(),
                        eq(delEvent.getKeyCode()),
                        anyInt(),
                        anyBoolean(),
                        anyInt());
        reset(mImeAdapterImplJni);

        adapter.onKeyPreIme(delEvent.getKeyCode(), delEvent);
        adapter.deleteSurroundingTextInCodePoints(0, 1);
        verify(mImeAdapterImplJni).deleteSurroundingTextInCodePoints(anyLong(), eq(0), eq(1));
        verify(mImeAdapterImplJni, never())
                .sendKeyEvent(
                        anyLong(),
                        isNotNull(),
                        eq(EventType.KEY_DOWN),
                        anyInt(),
                        anyLong(),
                        eq(delEvent.getKeyCode()),
                        anyInt(),
                        anyBoolean(),
                        anyInt());
    }

    @Test
    public void testGetFocusedFrameId() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        Assert.assertNull(adapter.getFocusedFrameId());

        GlobalRenderFrameHostId frameId = new GlobalRenderFrameHostId(1, 2);
        when(mRenderFrameHost.getGlobalRenderFrameHostId()).thenReturn(frameId);
        when(mWebContentsImpl.getFocusedFrame()).thenReturn(mRenderFrameHost);

        Assert.assertEquals(frameId, adapter.getFocusedFrameId());
    }

    @Test
    public void testCommitContent() {
        GlobalRenderFrameHostId frameId = new GlobalRenderFrameHostId(1, 2);
        when(mImeAdapterImplJni.insertMediaFromBytes(anyLong(), eq(1), eq(2), any(), any()))
                .thenReturn(true);
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Input.CommitContent.Success", ImeMetricsUtils.ExtensionFormat.PNG)
                        .build();

        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.onConnectedToRenderProcess();

        Assert.assertTrue(
                adapter.commitContent(
                        frameId, /* bytes= */ new byte[] {1, 2, 3}, /* extension= */ "png"));

        verify(mImeAdapterImplJni)
                .insertMediaFromBytes(anyLong(), eq(1), eq(2), eq(new byte[] {1, 2, 3}), eq("png"));
        watcher.assertExpected();
    }

    @Test
    public void testCommitContent_NullTargetFrame() {
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Input.CommitContent.Failure", ImeMetricsUtils.ExtensionFormat.PNG)
                        .build();

        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.onConnectedToRenderProcess();

        Assert.assertFalse(
                adapter.commitContent(
                        null, /* bytes= */ new byte[] {1, 2, 3}, /* extension= */ "png"));

        verify(mImeAdapterImplJni, never())
                .insertMediaFromBytes(anyLong(), anyInt(), anyInt(), any(), any());
        watcher.assertExpected();
    }

    @Test
    public void testCommitContent_Failure() {
        GlobalRenderFrameHostId frameId = new GlobalRenderFrameHostId(1, 2);
        when(mImeAdapterImplJni.insertMediaFromBytes(anyLong(), eq(1), eq(2), any(), any()))
                .thenReturn(false);
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Input.CommitContent.Failure",
                                ImeMetricsUtils.ExtensionFormat.OTHER)
                        .build();

        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.onConnectedToRenderProcess();

        Assert.assertFalse(adapter.commitContent(frameId, new byte[] {1, 2, 3}, "unknown_ext"));
        watcher.assertExpected();
    }

    @Test
    public void testPerformSpellCheck() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.onConnectedToRenderProcess();

        adapter.performSpellCheck();

        verify(mImeAdapterImplJni).performSpellCheck(anyLong());
    }

    @Test
    public void testCommitCorrection() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setAutocorrectManagerForTesting(mAutocorrectManager);
        adapter.onConnectedToRenderProcess();

        adapter.commitCorrection(mCorrectionInfo);

        verify(mAutocorrectManager).handlePendingCorrection(mCorrectionInfo);
    }

    @Test
    public void testSendKeyEventKeyDownCallsonCommitTextOrSendKeyEvent() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setAutocorrectManagerForTesting(mAutocorrectManager);
        adapter.onConnectedToRenderProcess();

        KeyEvent event = new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_A);
        adapter.sendKeyEvent(event);

        verify(mAutocorrectManager).onCommitTextOrSendKeyEvent();
    }

    @Test
    public void testSendKeyEventKeyUpDoesNotCallonCommitTextOrSendKeyEvent() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setAutocorrectManagerForTesting(mAutocorrectManager);
        adapter.onConnectedToRenderProcess();

        KeyEvent event = new KeyEvent(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_A);
        adapter.sendKeyEvent(event);

        verify(mAutocorrectManager, never()).onCommitTextOrSendKeyEvent();
    }

    @Test
    @EnableFeatures(ContentFeatures.ANDROID_PK_AUTOCORRECT_UNDERLINE)
    public void testAutocorrectManagerInitialisationWhenFlagEnabled() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);

        assertNotNull(adapter.getAutocorrectManagerForTesting());
    }

    @Test
    @EnableFeatures(ContentFeatures.ANDROID_PK_AUTOCORRECT_UNDERLINE_V2)
    public void testAutocorrectManagerInitialisationWhenV2FlagEnabled() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);

        assertNotNull(adapter.getAutocorrectManagerForTesting());
    }

    @Test
    public void testAutocorrectManagerInitialisationWhenFlagDisabled() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);

        assertNull(adapter.getAutocorrectManagerForTesting());
    }

    @Test
    @EnableFeatures(ContentFeatures.ANDROID_PK_AUTOCORRECT_UNDERLINE)
    public void testAppendAutocorrectUnderlineSpan() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.onConnectedToRenderProcess();

        adapter.appendAutocorrectUnderlineSpan(0, 8);

        verify(mImeAdapterImplJni).appendAutocorrectUnderlineSpan(anyLong(), eq(0), eq(8));
    }

    @Test
    @EnableFeatures(ContentFeatures.ANDROID_PK_AUTOCORRECT_UNDERLINE)
    public void testClearAutocorrectUnderlineSpan() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.onConnectedToRenderProcess();

        adapter.clearAllAutocorrectUnderlineSpans();

        verify(mImeAdapterImplJni).clearAllAutocorrectUnderlineSpans(anyLong());
    }

    @Test
    public void testPopulateImeTextSpansFromJava_MisspellingSpanNotBlocked() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        SpannableString text = new SpannableString("hello");
        String[] suggestions = new String[] {"suggestion"};
        SuggestionSpan span =
                new SuggestionSpan(
                        ApplicationProvider.getApplicationContext(),
                        suggestions,
                        SuggestionSpan.FLAG_MISSPELLED);
        text.setSpan(span, 0, 5, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);

        adapter.populateImeTextSpansFromJava(text, 123L);

        verify(mImeAdapterImplJni)
                .appendSuggestionSpan(
                        /* spanPtr= */ eq(123L),
                        /* start= */ eq(0),
                        /* end= */ eq(5),
                        /* type= */ eq(ImeTextSpanType.MISSPELLING_SUGGESTION),
                        /* removeOnFinishComposing= */ eq(false),
                        /* underlineColor= */ anyInt(),
                        /* suggestionHighlightColor= */ anyInt(),
                        /* suggestions= */ eq(suggestions),
                        /* shouldHideSuggestionMenu= */ eq(true));
    }

    @Test
    public void testPopulateImeTextSpansFromJava_GrammarSpanNotBlocked() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        SpannableString text = new SpannableString("hello");
        String[] suggestions = new String[] {"suggestion"};
        SuggestionSpan span =
                new SuggestionSpan(
                        ApplicationProvider.getApplicationContext(),
                        suggestions,
                        SuggestionSpan.FLAG_GRAMMAR_ERROR);
        text.setSpan(span, 0, 5, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);

        adapter.populateImeTextSpansFromJava(text, 123L);

        verify(mImeAdapterImplJni)
                .appendSuggestionSpan(
                        /* spanPtr= */ eq(123L),
                        /* start= */ eq(0),
                        /* end= */ eq(5),
                        /* type= */ eq(ImeTextSpanType.GRAMMAR_SUGGESTION),
                        /* removeOnFinishComposing= */ eq(false),
                        /* underlineColor= */ anyInt(),
                        /* suggestionHighlightColor= */ anyInt(),
                        /* suggestions= */ eq(suggestions),
                        /* shouldHideSuggestionMenu= */ eq(true));
    }

    @Test
    public void testPopulateImeTextSpansFromJava_AutoCorrectionSpan() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        SpannableString text = new SpannableString("hello");
        SuggestionSpan span =
                new SuggestionSpan(
                        ApplicationProvider.getApplicationContext(),
                        new String[] {"suggestion"},
                        SuggestionSpan.FLAG_AUTO_CORRECTION);
        text.setSpan(span, 0, 5, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);

        adapter.populateImeTextSpansFromJava(text, 123L);

        verify(mImeAdapterImplJni)
                .appendSuggestionSpan(
                        /* spanPtr= */ eq(123L),
                        /* start= */ eq(0),
                        /* end= */ eq(5),
                        /* type= */ eq(ImeTextSpanType.AUTOCORRECT),
                        /* removeOnFinishComposing= */ eq(false),
                        /* underlineColor= */ anyInt(),
                        /* suggestionHighlightColor= */ anyInt(),
                        /* suggestions= */ eq(new String[0]),
                        /* shouldHideSuggestionMenu= */ eq(true));
    }

    @Test
    public void testOnCreateInputConnection_Default() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        updateTextInputType(adapter, TextInputType.TEXT);
        EditorInfo outAttrs = new EditorInfo();
        adapter.onCreateInputConnection(outAttrs);

        Assert.assertTrue((outAttrs.imeOptions & EditorInfo.IME_FLAG_NO_FULLSCREEN) != 0);
        Assert.assertTrue((outAttrs.imeOptions & EditorInfo.IME_FLAG_NO_EXTRACT_UI) != 0);
    }

    @Test
    public void testOnCreateInputConnection_AllowFullscreenIme() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        updateTextInputType(adapter, TextInputType.TEXT);
        adapter.setAllowFullscreenIme(true);
        EditorInfo outAttrs = new EditorInfo();
        adapter.onCreateInputConnection(outAttrs);

        Assert.assertTrue((outAttrs.imeOptions & EditorInfo.IME_FLAG_NO_FULLSCREEN) == 0);
        Assert.assertTrue((outAttrs.imeOptions & EditorInfo.IME_FLAG_NO_EXTRACT_UI) == 0);
    }

    @Test
    public void testSetKeyboardSuppressed_BlocksShowKeyboard() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setInputMethodManagerWrapper(mInputMethodManagerWrapper);
        adapter.onConnectedToRenderProcess();

        adapter.setKeyboardSuppressed(true);

        adapter.updateState(
                /* textInputType= */ TextInputType.TEXT,
                /* textInputFlags= */ 0,
                /* textInputMode= */ 0,
                /* textInputAction= */ 0,
                /* showIfNeeded= */ true,
                /* alwaysHide= */ false,
                /* text= */ "",
                /* selectionStart= */ 0,
                /* selectionEnd= */ 0,
                /* compositionStart= */ 0,
                /* compositionEnd= */ 0,
                /* replyToRequest= */ false,
                /* lastVkVisibilityRequest= */ 0,
                /* vkPolicy= */ 0,
                /* nodeId= */ 0,
                /* imeTextSpans= */ null);

        verify(mInputMethodManagerWrapper, never()).showSoftInput(any(), anyInt(), any());
    }

    @Test
    public void testSetKeyboardSuppressed_HidesActiveKeyboard() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setInputMethodManagerWrapper(mInputMethodManagerWrapper);
        adapter.onConnectedToRenderProcess();
        when(mInputMethodManagerWrapper.isActive(any())).thenReturn(true);

        adapter.setKeyboardSuppressed(true);

        verify(mInputMethodManagerWrapper).hideSoftInputFromWindow(any(), eq(0), isNull());
    }

    @Test
    public void testPerformEditorAction_ActionDoneWithAllowFullscreenImeHidesKeyboard() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setInputMethodManagerWrapper(mInputMethodManagerWrapper);
        adapter.onConnectedToRenderProcess();
        reset(mInputMethodManagerWrapper);
        when(mInputMethodManagerWrapper.isActive(any())).thenReturn(true);

        adapter.setAllowFullscreenIme(true);
        adapter.performEditorAction(EditorInfo.IME_ACTION_DONE);

        verify(mInputMethodManagerWrapper).isActive(any());
        verify(mInputMethodManagerWrapper).hideSoftInputFromWindow(any(), eq(0), isNull());
    }

    @Test
    public void testPerformEditorAction_ActionDoneWithoutAllowFullscreenImeDoesNotHideKeyboard() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setInputMethodManagerWrapper(mInputMethodManagerWrapper);
        adapter.onConnectedToRenderProcess();
        reset(mInputMethodManagerWrapper);

        // mAllowFullscreenIme is false by default.
        adapter.performEditorAction(EditorInfo.IME_ACTION_DONE);

        verify(mInputMethodManagerWrapper, never()).isActive(any());
        verify(mInputMethodManagerWrapper, never()).hideSoftInputFromWindow(any(), anyInt(), any());
    }

    @Test
    public void testPerformEditorAction_ActionNextDoesNotHideKeyboard() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setInputMethodManagerWrapper(mInputMethodManagerWrapper);
        adapter.onConnectedToRenderProcess();
        reset(mInputMethodManagerWrapper);

        adapter.performEditorAction(EditorInfo.IME_ACTION_NEXT);

        verify(mInputMethodManagerWrapper, never()).isActive(any());
        verify(mInputMethodManagerWrapper, never()).hideSoftInputFromWindow(any(), anyInt(), any());
    }

    private void doUpdateCursorAnchorInfoTest(boolean shouldExpectRequestRectangleOnScreen) {
        when(mWebContentsImpl.getRenderCoordinates()).thenReturn(mRenderCoordinatesImpl);
        when(mRenderCoordinatesImpl.getDeviceScaleFactor()).thenReturn(1.0f);
        when(mRenderCoordinatesImpl.getContentOffsetTopPixInt()).thenReturn(0);

        mContainerView.layout(0, 0, Integer.MAX_VALUE, Integer.MAX_VALUE);

        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.onConnectedToRenderProcess();

        InputCursorAnchorInfo anchorInfo = new InputCursorAnchorInfo();
        anchorInfo.insertionMarker = new org.chromium.gfx.mojom.Rect();
        // Width and height are arbitrary non-zero value.
        anchorInfo.insertionMarker.width = 10;
        anchorInfo.insertionMarker.height = 10;
        adapter.updateCursorAnchorInfo(anchorInfo);

        int expectedCalls = shouldExpectRequestRectangleOnScreen ? 1 : 0;
        // Matches the API selection in ImeAdapterImpl#updateCursorAnchorInfo().
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.BAKLAVA
                && Build.VERSION.SDK_INT_FULL >= Build.VERSION_CODES_FULL.BAKLAVA_1) {
            Assert.assertEquals(0, mContainerView.mRequestRectangleOnScreen1ArgCount);
            Assert.assertEquals(expectedCalls, mContainerView.mRequestRectangleOnScreen3ArgCount);
            if (shouldExpectRequestRectangleOnScreen) {
                Assert.assertFalse(mContainerView.mLastRequestRectangleOnScreenImmediate);
                Assert.assertEquals(
                        View.RECTANGLE_ON_SCREEN_REQUEST_SOURCE_TEXT_CURSOR,
                        mContainerView.mLastRequestRectangleOnScreenSource);
            }
        } else {
            Assert.assertEquals(expectedCalls, mContainerView.mRequestRectangleOnScreen1ArgCount);
            Assert.assertEquals(0, mContainerView.mRequestRectangleOnScreen3ArgCount);
        }
    }

    @Test
    @EnableFeatures(
            AccessibilityFeatures.ACCESSIBILITY_MAGNIFICATION_FOLLOWS_FOCUS_KEYBOARD_ATTACHED)
    public void testUpdateCursorAnchorInfo_MagnificationFollowsFocusEnabled_KeyboardAttached() {
        DeviceInput.setSupportsKeyboardForTesting(true);
        doUpdateCursorAnchorInfoTest(/* shouldExpectRequestRectangleOnScreen= */ true);
    }

    @Test
    @DisableFeatures(
            AccessibilityFeatures.ACCESSIBILITY_MAGNIFICATION_FOLLOWS_FOCUS_KEYBOARD_ATTACHED)
    public void testUpdateCursorAnchorInfo_MagnificationFollowsFocusDisabled_KeyboardAttached() {
        DeviceInput.setSupportsKeyboardForTesting(true);
        doUpdateCursorAnchorInfoTest(/* shouldExpectRequestRectangleOnScreen= */ false);
    }

    @Test
    @EnableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAGNIFICATION_FOLLOWS_FOCUS_NO_KEYBOARD)
    public void testUpdateCursorAnchorInfo_MagnificationFollowsFocusEnabled_NoKeyboard() {
        DeviceInput.setSupportsKeyboardForTesting(false);
        doUpdateCursorAnchorInfoTest(/* shouldExpectRequestRectangleOnScreen= */ true);
    }

    @Test
    @DisableFeatures(AccessibilityFeatures.ACCESSIBILITY_MAGNIFICATION_FOLLOWS_FOCUS_NO_KEYBOARD)
    public void testUpdateCursorAnchorInfo_MagnificationFollowsFocusDisabled_NoKeyboard() {
        DeviceInput.setSupportsKeyboardForTesting(false);
        doUpdateCursorAnchorInfoTest(/* shouldExpectRequestRectangleOnScreen= */ false);
    }

    @Test
    @EnableFeatures(ContentFeatures.RESTRICT_INTERACTIONS_IN_SWIPE_REGION_ON_FULLSCREEN)
    public void testRestrictInteractionsInSwipeRegion_fullscreen_touchInInsets_deferredUntilTap() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setInputMethodManagerWrapper(mInputMethodManagerWrapper);
        adapter.onConnectedToRenderProcess();

        when(mWebContentsImpl.isFullscreenForCurrentTab()).thenReturn(true);

        // Simulate touch down inside gesture insets (rawX = 20 < 50)
        when(mEventForwarder.hasTouchOriginatingInGestureInsets(mContainerView)).thenReturn(true);

        updateTextInputTypeWithShow(adapter, TextInputType.TEXT);

        // Verify IME show is suppressed while touch is down in gesture insets and observer added
        verify(mEventForwarder).addTouchSequenceObserver(adapter);
        verify(mInputMethodManagerWrapper, never()).showSoftInput(any(), anyInt(), any());

        // Simulate touch release as a tap (not exceeding touch slop)
        when(mEventForwarder.hasTouchOriginatingInGestureInsets(mContainerView)).thenReturn(false);
        adapter.onTouchSequenceEnded(/* hasExceededTouchSlop= */ false);

        // Verify deferred IME show executes upon tap release and observer is removed
        verify(mEventForwarder).removeTouchSequenceObserver(adapter);
        verify(mInputMethodManagerWrapper, times(1)).showSoftInput(any(), anyInt(), any());
    }

    @Test
    @EnableFeatures(ContentFeatures.RESTRICT_INTERACTIONS_IN_SWIPE_REGION_ON_FULLSCREEN)
    public void testRestrictInteractionsInSwipeRegion_fullscreen_touchInInsets_swipeDiscarded() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setInputMethodManagerWrapper(mInputMethodManagerWrapper);
        adapter.onConnectedToRenderProcess();

        when(mWebContentsImpl.isFullscreenForCurrentTab()).thenReturn(true);

        // Simulate touch down inside gesture insets
        when(mEventForwarder.hasTouchOriginatingInGestureInsets(mContainerView)).thenReturn(true);

        updateTextInputTypeWithShow(adapter, TextInputType.TEXT);

        // Verify IME show suppressed
        verify(mInputMethodManagerWrapper, never()).showSoftInput(any(), anyInt(), any());

        // Simulate swipe exceeding touch slop
        adapter.onTouchSequenceEnded(/* hasExceededTouchSlop= */ true);

        // Verify discarded (never shown)
        verify(mInputMethodManagerWrapper, never()).showSoftInput(any(), anyInt(), any());
    }

    @Test
    @EnableFeatures(ContentFeatures.RESTRICT_INTERACTIONS_IN_SWIPE_REGION_ON_FULLSCREEN)
    public void testRestrictInteractionsInSwipeRegion_fullscreen_touchCenter_immediate() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setInputMethodManagerWrapper(mInputMethodManagerWrapper);
        adapter.onConnectedToRenderProcess();

        when(mWebContentsImpl.isFullscreenForCurrentTab()).thenReturn(true);

        // Simulate touch down outside gesture insets
        when(mEventForwarder.hasTouchOriginatingInGestureInsets(mContainerView)).thenReturn(false);

        updateTextInputTypeWithShow(adapter, TextInputType.TEXT);

        // Verify IME shows immediately
        verify(mInputMethodManagerWrapper, times(1)).showSoftInput(any(), anyInt(), any());

        // Touch release does not trigger another show
        adapter.onTouchSequenceEnded(/* hasExceededTouchSlop= */ false);
        verify(mInputMethodManagerWrapper, times(1)).showSoftInput(any(), anyInt(), any());
    }

    @Test
    @EnableFeatures(ContentFeatures.RESTRICT_INTERACTIONS_IN_SWIPE_REGION_ON_FULLSCREEN)
    public void testRestrictInteractionsInSwipeRegion_notFullscreen_immediate() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setInputMethodManagerWrapper(mInputMethodManagerWrapper);
        adapter.onConnectedToRenderProcess();

        when(mWebContentsImpl.isFullscreenForCurrentTab()).thenReturn(false);

        // Simulate touch down in gesture insets (rawX = 20)
        when(mEventForwarder.hasTouchOriginatingInGestureInsets(mContainerView)).thenReturn(true);

        updateTextInputTypeWithShow(adapter, TextInputType.TEXT);

        // Not in fullscreen -> immediately shown
        verify(mInputMethodManagerWrapper, times(1)).showSoftInput(any(), anyInt(), any());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    @EnableFeatures(ContentFeatures.RESTRICT_INTERACTIONS_IN_SWIPE_REGION_ON_FULLSCREEN)
    public void
            testRestrictInteractionsInSwipeRegion_stickyImmersiveWithoutFullscreenTab_deferred() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setInputMethodManagerWrapper(mInputMethodManagerWrapper);
        adapter.onConnectedToRenderProcess();

        when(mWebContentsImpl.isFullscreenForCurrentTab()).thenReturn(false);
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        activity.setContentView(mContainerView);
        mContainerView
                .getWindowInsetsController()
                .setSystemBarsBehavior(BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);

        // Simulate touch down inside gesture insets
        when(mEventForwarder.hasTouchOriginatingInGestureInsets(mContainerView)).thenReturn(true);

        updateTextInputTypeWithShow(adapter, TextInputType.TEXT);

        // Verify IME show is suppressed because sticky immersive mode is active on container view
        verify(mInputMethodManagerWrapper, never()).showSoftInput(any(), anyInt(), any());

        // Simulate touch release as tap
        when(mEventForwarder.hasTouchOriginatingInGestureInsets(mContainerView)).thenReturn(false);
        adapter.onTouchSequenceEnded(/* hasExceededTouchSlop= */ false);
        verify(mInputMethodManagerWrapper, times(1)).showSoftInput(any(), anyInt(), any());
    }

    @Test
    @EnableFeatures(ContentFeatures.RESTRICT_INTERACTIONS_IN_SWIPE_REGION_ON_FULLSCREEN)
    public void testRestrictInteractionsInSwipeRegion_hideKeyboardCancelsPendingShow() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setInputMethodManagerWrapper(mInputMethodManagerWrapper);
        adapter.onConnectedToRenderProcess();

        when(mWebContentsImpl.isFullscreenForCurrentTab()).thenReturn(true);
        when(mEventForwarder.hasTouchOriginatingInGestureInsets(mContainerView)).thenReturn(true);

        updateTextInputTypeWithShow(adapter, TextInputType.TEXT);
        verify(mInputMethodManagerWrapper, never()).showSoftInput(any(), anyInt(), any());

        adapter.resetAndHideKeyboard();

        when(mEventForwarder.hasTouchOriginatingInGestureInsets(mContainerView)).thenReturn(false);
        adapter.onTouchSequenceEnded(/* hasExceededTouchSlop= */ false);
        verify(mInputMethodManagerWrapper, never()).showSoftInput(any(), anyInt(), any());
    }

    @Test
    @EnableFeatures(ContentFeatures.RESTRICT_INTERACTIONS_IN_SWIPE_REGION_ON_FULLSCREEN)
    public void testDestroy_removesTouchSequenceObserver() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setInputMethodManagerWrapper(mInputMethodManagerWrapper);
        adapter.onConnectedToRenderProcess();

        when(mWebContentsImpl.isFullscreenForCurrentTab()).thenReturn(true);
        when(mEventForwarder.hasTouchOriginatingInGestureInsets(mContainerView)).thenReturn(true);

        updateTextInputTypeWithShow(adapter, TextInputType.TEXT);
        verify(mEventForwarder).addTouchSequenceObserver(adapter);

        adapter.destroyFromNative();
        verify(mEventForwarder).removeTouchSequenceObserver(adapter);
    }

    @Test
    public void testUpdateState_SameNodeIdDoesNotRestartInputOnRefocus() {
        ImeAdapterImpl adapter = new ImeAdapterImpl(mWebContentsImpl);
        adapter.setInputMethodManagerWrapper(mInputMethodManagerWrapper);
        adapter.onConnectedToRenderProcess();

        // Initial focus on node 42.
        adapter.focusedNodeChanged(/* isEditable= */ true, 0, 0, 100, 100);
        adapter.updateState(
                /* textInputType= */ TextInputType.TEXT_AREA,
                /* textInputFlags= */ 0,
                /* textInputMode= */ 0,
                /* textInputAction= */ 0,
                /* showIfNeeded= */ true,
                /* alwaysHide= */ false,
                /* text= */ "hello",
                /* selectionStart= */ 5,
                /* selectionEnd= */ 5,
                /* compositionStart= */ -1,
                /* compositionEnd= */ -1,
                /* replyToRequest= */ false,
                /* lastVkVisibilityRequest= */ 0,
                /* vkPolicy= */ 0,
                /* nodeId= */ 42,
                /* imeTextSpans= */ null);
        verify(mInputMethodManagerWrapper, times(1)).restartInput(mContainerView);
        reset(mInputMethodManagerWrapper);

        // Simulate a active InputConnection being created.
        EditorInfo outAttrs = new EditorInfo();
        adapter.onCreateInputConnection(outAttrs);

        // Simulate synchronous blur() + focus() on the same node 42 without an intervening
        // TextInputType.NONE state update.
        adapter.focusedNodeChanged(/* isEditable= */ false, 0, 0, 0, 0);
        adapter.focusedNodeChanged(/* isEditable= */ true, 0, 0, 100, 100);
        adapter.updateState(
                /* textInputType= */ TextInputType.TEXT_AREA,
                /* textInputFlags= */ 0,
                /* textInputMode= */ 0,
                /* textInputAction= */ 0,
                /* showIfNeeded= */ true,
                /* alwaysHide= */ false,
                /* text= */ "hell",
                /* selectionStart= */ 4,
                /* selectionEnd= */ 4,
                /* compositionStart= */ -1,
                /* compositionEnd= */ -1,
                /* replyToRequest= */ false,
                /* lastVkVisibilityRequest= */ 0,
                /* vkPolicy= */ 0,
                /* nodeId= */ 42,
                /* imeTextSpans= */ null);
        verify(mInputMethodManagerWrapper, never()).restartInput(any());

        // Moving focus to a different editable node (node 43) with the same TextInputType
        // should restart input.
        adapter.focusedNodeChanged(/* isEditable= */ false, 0, 0, 0, 0);
        adapter.focusedNodeChanged(/* isEditable= */ true, 0, 0, 100, 100);
        adapter.updateState(
                /* textInputType= */ TextInputType.TEXT_AREA,
                /* textInputFlags= */ 0,
                /* textInputMode= */ 0,
                /* textInputAction= */ 0,
                /* showIfNeeded= */ true,
                /* alwaysHide= */ false,
                /* text= */ "",
                /* selectionStart= */ 0,
                /* selectionEnd= */ 0,
                /* compositionStart= */ -1,
                /* compositionEnd= */ -1,
                /* replyToRequest= */ false,
                /* lastVkVisibilityRequest= */ 0,
                /* vkPolicy= */ 0,
                /* nodeId= */ 43,
                /* imeTextSpans= */ null);
        verify(mInputMethodManagerWrapper, times(1)).restartInput(mContainerView);
    }
}
