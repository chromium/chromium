// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content.browser.selection;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isA;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.when;

import static org.chromium.content_public.browser.selection.ActionModeCallbackHelper.MENU_ITEM_PROCESS_TEXT;
import static org.chromium.content_public.browser.test.util.SelectionTestUtils.createResolveInfoWithActivityInfo;
import static org.chromium.ui.listmenu.ListItemType.MENU_ITEM;
import static org.chromium.ui.listmenu.ListMenuItemProperties.TITLE;

import android.app.PendingIntent;
import android.app.RemoteAction;
import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.content.res.TypedArray;
import android.graphics.Rect;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.Icon;
import android.os.Build;
import android.os.LocaleList;
import android.provider.Settings;
import android.view.ActionMode;
import android.view.Menu;
import android.view.View;
import android.view.textclassifier.TextClassification;
import android.view.textclassifier.TextClassifier;
import android.widget.FrameLayout;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.Spy;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.fakes.RoboMenu;
import org.robolectric.util.ReflectionHelpers;

import org.chromium.base.AconfigFlaggedApiDelegate;
import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.SelectionActionMenuClientWrapper.MenuType;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.blink_public.common.BlinkFeatures;
import org.chromium.build.annotations.Nullable;
import org.chromium.content.browser.GestureListenerManagerImpl;
import org.chromium.content.browser.PopupController;
import org.chromium.content.browser.RenderCoordinatesImpl;
import org.chromium.content.browser.RenderWidgetHostViewImpl;
import org.chromium.content.browser.webcontents.WebContentsImpl;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.selection.ActionModeCallback;
import org.chromium.content_public.browser.selection.SelectAroundCaretResult;
import org.chromium.content_public.browser.selection.SelectionClient;
import org.chromium.content_public.browser.selection.SelectionDropdownMenuDelegate;
import org.chromium.content_public.browser.selection.SelectionDropdownMenuDelegate.ItemClickListener;
import org.chromium.content_public.browser.selection.SelectionEventProcessor;
import org.chromium.content_public.browser.selection.SelectionMenuItem;
import org.chromium.content_public.browser.selection.SelectionMenuItem.ItemGroupOffset;
import org.chromium.content_public.browser.selection.SelectionPopupController;
import org.chromium.content_public.browser.test.util.TestSelectionActionMenuDelegate;
import org.chromium.content_public.browser.test.util.TestSelectionDropdownMenuDelegate;
import org.chromium.content_public.common.ContentFeatures;
import org.chromium.ui.base.ViewAndroidDelegate;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.listmenu.ListItemType;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.listmenu.ListMenuSubmenuItemProperties;
import org.chromium.ui.listmenu.MenuModelBridge;
import org.chromium.ui.modelutil.MVCListAdapter;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.mojom.MenuSourceType;
import org.chromium.ui.touch_selection.SelectionEventType;
import org.chromium.ui.touch_selection.TouchSelectionDraggableType;

import java.lang.ref.WeakReference;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;

/** Unit tests for {@link SelectionPopupController}. */
@RunWith(BaseRobolectricTestRunner.class)
@Features.DisableFeatures({ContentFeatures.NO_SELECTION_MENU_CACHING})
public class SelectionPopupControllerTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    // Overrides isAttachedToWindow() to avoid needing a real window, and startActionMode() since
    // the real one requires a non-null callback and a window to host the action mode.
    private static class TestView extends FrameLayout {
        @Nullable ActionMode mActionModeForStart;
        int mStartActionModeCount;
        ActionMode.@Nullable Callback mLastActionModeCallback;
        int mLastActionModeType;

        TestView() {
            super(ContextUtils.getApplicationContext());
        }

        @Override
        public boolean isAttachedToWindow() {
            return true;
        }

        @Override
        public ActionMode startActionMode(ActionMode.Callback callback, int type) {
            mStartActionModeCount++;
            mLastActionModeCallback = callback;
            mLastActionModeType = type;
            return mActionModeForStart;
        }
    }

    @Mock private Context mContext;
    @Mock private TypedArray mTypedArray;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private WebContentsImpl mWebContents;
    @Mock private ActionMode mActionMode;
    @Mock private PackageManager mPackageManager;
    @Mock private RenderWidgetHostViewImpl mRenderWidgetHostViewImpl;
    @Mock private RenderFrameHost mRenderFrameHost;
    @Mock private RenderCoordinatesImpl mRenderCoordinates;
    @Mock private PopupController mPopupController;
    @Mock private GestureListenerManagerImpl mGestureStateListenerManager;
    @Mock private MenuModelBridge mMenuModelBridge;
    @Mock private ActionModeCallback mActionModeCallback;
    @Mock private MagnifierAnimator mMagnifierAnimator;
    @Spy private TestSelectionActionMenuDelegate mSelectionActionMenuDelegate;
    @Mock private WindowAndroid mNewWindowAndroid;
    @Mock private SmartSelectionEventProcessor mLogger;
    @Captor private ArgumentCaptor<ItemClickListener> mClickListenerCaptor;
    private final TestView mView = new TestView();
    private final View mWindowReadbackView = new View(ContextUtils.getApplicationContext());
    private SelectionPopupControllerImpl mController;
    private WeakReference<Context> mWeakContext;
    private ViewAndroidDelegate mViewAndroidDelegate;
    private ContentResolver mContentResolver;
    private @Spy TestSelectionClient mTestSelectionClient = new TestSelectionClient();

    // Set on mView before each test so that tests can detect whether exclusion rects were set.
    private static final List<Rect> SENTINEL_EXCLUSION_RECTS = List.of(new Rect(1, 2, 3, 4));

    private static final String MOUNTAIN_FULL = "585 Franklin Street, Mountain View, CA 94041";
    private static final String MOUNTAIN = "Mountain";
    private static final String AMPHITHEATRE_FULL = "1600 Amphitheatre Parkway";
    private static final String AMPHITHEATRE = "Amphitheatre";
    private static final String EXTRA_MENU_ITEM_TITLE = "Extra Menu Item Title";

    private static class TestSelectionClient implements SelectionClient {
        private SelectionClient.Result mResult;
        private SelectionClient.ResultCallback mResultCallback;
        private SmartSelectionEventProcessor mLogger;

        @Override
        public void onSelectionChanged(String selection) {}

        @Override
        public void onSelectionEvent(int eventType, float posXPix, float poxYPix) {}

        @Override
        public void selectAroundCaretAck(SelectAroundCaretResult result) {}

        @Override
        public boolean requestSelectionPopupUpdates(boolean shouldSuggest) {
            mResultCallback.onClassified(mResult);
            return true;
        }

        @Override
        public void cancelAllRequests() {}

        @Override
        public SelectionEventProcessor getSelectionEventProcessor() {
            return mLogger;
        }

        public void setResult(SelectionClient.Result result) {
            mResult = result;
        }

        public void setResultCallback(SelectionClient.ResultCallback callback) {
            mResultCallback = callback;
        }

        public void setLogger(SmartSelectionEventProcessor logger) {
            mLogger = logger;
        }
    }

    private static class SelectionClientOnlyReturnTrue extends TestSelectionClient {
        @Override
        public boolean requestSelectionPopupUpdates(boolean shouldSuggest) {
            return true;
        }
    }

    @Before
    public void setUp() {
        mWeakContext = new WeakReference<Context>(mContext);
        mViewAndroidDelegate = ViewAndroidDelegate.createBasicDelegate(mView);
        mView.setSystemGestureExclusionRects(SENTINEL_EXCLUSION_RECTS);

        setDropdownMenuFeatureEnabled(false);

        SelectionPopupControllerImpl.setDisableMagnifierForTesting(true);

        mContentResolver = RuntimeEnvironment.getApplication().getContentResolver();
        // To let isDeviceProvisioned() call in showSelectionMenu() return true.
        Settings.Global.putInt(mContentResolver, Settings.Global.DEVICE_PROVISIONED, 1);

        when(mContext.getPackageManager()).thenReturn(mPackageManager);
        when(mContext.getContentResolver()).thenReturn(mContentResolver);
        when(mContext.obtainStyledAttributes(Mockito.any(int[].class))).thenReturn(mTypedArray);
        when(mWebContents.getRenderWidgetHostView()).thenReturn(mRenderWidgetHostViewImpl);
        when(mWebContents.getRenderCoordinates()).thenReturn(mRenderCoordinates);
        when(mRenderCoordinates.getDeviceScaleFactor()).thenReturn(1.f);
        when(mWebContents.getViewAndroidDelegate()).thenReturn(mViewAndroidDelegate);
        when(mWebContents.getContext()).thenReturn(mContext);
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(mWindowAndroid);
        when(mGestureStateListenerManager.isScrollInProgress()).thenReturn(false);
        when(mWindowAndroid.getContext()).thenReturn(mWeakContext);
        when(mMenuModelBridge.getListItems()).thenReturn(List.of());

        mController = SelectionPopupControllerImpl.createForTesting(mWebContents, mPopupController);
        mTestSelectionClient.setResultCallback(mController.getResultCallback());
        GestureListenerManagerImpl.setInstanceForTesting(mGestureStateListenerManager);
    }

    @Test
    @Feature({"TextInput", "SmartSelection"})
    public void testSmartSelectionAdjustSelectionRange() {
        InOrder order = inOrder(mWebContents);
        SelectionClient.Result result = resultForAmphitheatre();

        // Setup SelectionClient for SelectionPopupController.
        TestSelectionClient client = new TestSelectionClient();
        client.setResult(result);
        client.setResultCallback(mController.getResultCallback());
        mController.setSelectionClient(client);

        // Long press triggered showSelectionMenu() call.
        showSelectionMenu(
                mController,
                AMPHITHEATRE,
                /* selectionStartOffset= */ 5,
                MenuSourceType.LONG_PRESS);

        // adjustSelectionByCharacterOffset() should be called.
        order.verify(mWebContents)
                .adjustSelectionByCharacterOffset(result.startAdjust, result.endAdjust, true);
        assertFalse(mController.isActionModeValid());
        assertEquals(0, mView.mStartActionModeCount);

        mView.mActionModeForStart = mActionMode;

        // Call showSelectionMenu again, which is adjustSelectionByCharacterOffset triggered.
        showSelectionMenu(
                mController,
                AMPHITHEATRE_FULL,
                /* selectionStartOffset= */ 0,
                MenuSourceType.ADJUST_SELECTION);

        assertEquals(1, mView.mStartActionModeCount);
        assertNull(mView.mLastActionModeCallback);
        assertEquals(ActionMode.TYPE_FLOATING, mView.mLastActionModeType);

        SelectionClient.Result returnResult = mController.getClassificationResult();
        assertEquals(-5, returnResult.startAdjust);
        assertEquals(8, returnResult.endAdjust);
        assertEquals("Maps", returnResult.textClassification.getActions().get(0).getTitle());

        assertTrue(mController.isActionModeValid());
    }

    @Test
    @Feature({"TextInput", "SmartSelection"})
    public void testSmartSelectionAnotherLongPressAfterAdjustment() {
        InOrder order = inOrder(mWebContents);
        SelectionClient.Result result = resultForAmphitheatre();
        SelectionClient.Result newResult = resultForMountain();

        // Set SelectionClient for SelectionPopupController.
        TestSelectionClient client = new TestSelectionClient();
        client.setResult(result);
        client.setResultCallback(mController.getResultCallback());
        mController.setSelectionClient(client);

        // Long press triggered showSelectionMenu() call.
        showSelectionMenu(
                mController,
                AMPHITHEATRE,
                /* selectionStartOffset= */ 5,
                MenuSourceType.LONG_PRESS);

        // adjustSelectionByCharacterOffset() should be called.
        order.verify(mWebContents)
                .adjustSelectionByCharacterOffset(result.startAdjust, result.endAdjust, true);
        assertFalse(mController.isActionModeValid());

        // Another long press triggered showSelectionMenu() call.
        client.setResult(newResult);
        showSelectionMenu(
                mController, MOUNTAIN, /* selectionStartOffset= */ 21, MenuSourceType.LONG_PRESS);
        order.verify(mWebContents)
                .adjustSelectionByCharacterOffset(newResult.startAdjust, newResult.endAdjust, true);
        assertFalse(mController.isActionModeValid());
        assertEquals(0, mView.mStartActionModeCount);

        mView.mActionModeForStart = mActionMode;

        // First adjustSelectionByCharacterOffset() triggered.
        showSelectionMenu(
                mController,
                AMPHITHEATRE_FULL,
                /* selectionStartOffset= */ 0,
                MenuSourceType.ADJUST_SELECTION);

        SelectionClient.Result returnResult = mController.getClassificationResult();
        assertEquals(-21, returnResult.startAdjust);
        assertEquals(15, returnResult.endAdjust);
        assertEquals("Maps", returnResult.textClassification.getActions().get(0).getTitle());

        // Second adjustSelectionByCharacterOffset() triggered.
        showSelectionMenu(
                mController,
                MOUNTAIN_FULL,
                /* selectionStartOffset= */ 0,
                MenuSourceType.ADJUST_SELECTION);

        assertEquals(1, mView.mStartActionModeCount);
        assertNull(mView.mLastActionModeCallback);
        assertEquals(ActionMode.TYPE_FLOATING, mView.mLastActionModeType);
        assertTrue(mController.isActionModeValid());
    }

    @Test
    @Feature({"TextInput", "SmartSelection"})
    public void testSmartSelectionAnotherLongPressBeforeAdjustment() {
        InOrder order = inOrder(mWebContents);
        SelectionClient.Result result = resultForAmphitheatre();
        SelectionClient.Result newResult = resultForMountain();

        // This client won't call SmartSelectionCallback.
        TestSelectionClient client = new SelectionClientOnlyReturnTrue();
        mController.setSelectionClient(client);

        // Long press triggered showSelectionMenu() call.
        showSelectionMenu(
                mController,
                AMPHITHEATRE,
                /* selectionStartOffset= */ 5,
                MenuSourceType.LONG_PRESS);

        // Another long press triggered showSelectionMenu() call.
        showSelectionMenu(
                mController, MOUNTAIN, /* selectionStartOffset= */ 21, MenuSourceType.LONG_PRESS);

        // Then we are done with the first classification.
        mController.getResultCallback().onClassified(result);

        // Followed by the second classifaction.
        mController.getResultCallback().onClassified(newResult);

        // adjustSelectionByCharacterOffset() should be called.
        order.verify(mWebContents)
                .adjustSelectionByCharacterOffset(result.startAdjust, result.endAdjust, true);
        order.verify(mWebContents)
                .adjustSelectionByCharacterOffset(newResult.startAdjust, newResult.endAdjust, true);
        assertFalse(mController.isActionModeValid());
        assertEquals(0, mView.mStartActionModeCount);

        mView.mActionModeForStart = mActionMode;

        // First adjustSelectionByCharacterOffset() triggered.
        showSelectionMenu(
                mController,
                AMPHITHEATRE_FULL,
                /* selectionStartOffset= */ 0,
                MenuSourceType.ADJUST_SELECTION);

        SelectionClient.Result returnResult = mController.getClassificationResult();
        assertEquals(-21, returnResult.startAdjust);
        assertEquals(15, returnResult.endAdjust);
        assertEquals("Maps", returnResult.textClassification.getActions().get(0).getTitle());

        // Second adjustSelectionByCharacterOffset() triggered.
        showSelectionMenu(
                mController,
                MOUNTAIN_FULL,
                /* selectionStartOffset= */ 0,
                MenuSourceType.ADJUST_SELECTION);

        assertEquals(1, mView.mStartActionModeCount);
        assertNull(mView.mLastActionModeCallback);
        assertEquals(ActionMode.TYPE_FLOATING, mView.mLastActionModeType);
        assertTrue(mController.isActionModeValid());
    }

    @Test
    @Feature({"TextInput", "SmartSelection"})
    public void testSmartSelectionLoggingExpansion() {
        InOrder order = inOrder(mLogger);
        SelectionClient.Result result = resultForAmphitheatre();

        // Setup SelectionClient for SelectionPopupController.
        TestSelectionClient client = new SelectionClientOnlyReturnTrue();
        client.setLogger(mLogger);
        client.setResult(result);
        client.setResultCallback(mController.getResultCallback());
        mController.setSelectionClient(client);

        // Long press triggered showSelectionMenu() call.
        showSelectionMenu(
                mController,
                AMPHITHEATRE,
                /* selectionStartOffset= */ 5,
                MenuSourceType.LONG_PRESS);

        mView.mActionModeForStart = mActionMode;

        order.verify(mLogger).onSelectionStarted(AMPHITHEATRE, 5, true);

        mController.getResultCallback().onClassified(result);

        // Call showSelectionMenu again, which is adjustSelectionByCharacterOffset triggered.
        showSelectionMenu(
                mController,
                AMPHITHEATRE_FULL,
                /* selectionStartOffset= */ 0,
                MenuSourceType.ADJUST_SELECTION);

        order.verify(mLogger)
                .onSelectionModified(
                        eq(AMPHITHEATRE_FULL), eq(0), isA(SelectionClient.Result.class));

        // Dragging selection handle, select "1600 Amphitheatre".
        showSelectionMenu(
                mController,
                AMPHITHEATRE_FULL.substring(0, 17),
                /* selectionStartOffset= */ 0,
                MenuSourceType.TOUCH_HANDLE);

        order.verify(mLogger, never())
                .onSelectionModified(anyString(), anyInt(), any(SelectionClient.Result.class));

        mController.getResultCallback().onClassified(resultForNoChange());

        order.verify(mLogger)
                .onSelectionModified(
                        eq("1600 Amphitheatre"), eq(0), isA(SelectionClient.Result.class));
    }

    @Test
    @Feature({"TextInput", "SmartSelection"})
    public void testSmartSelectionLoggingNoExpansion() {
        InOrder order = inOrder(mLogger);
        SelectionClient.Result result = resultForNoChange();

        // Setup SelectionClient for SelectionPopupController.
        TestSelectionClient client = new SelectionClientOnlyReturnTrue();
        client.setLogger(mLogger);
        client.setResult(result);
        client.setResultCallback(mController.getResultCallback());
        mController.setSelectionClient(client);

        // Long press triggered showSelectionMenu() call.
        showSelectionMenu(
                mController,
                AMPHITHEATRE,
                /* selectionStartOffset= */ 5,
                MenuSourceType.LONG_PRESS);

        mView.mActionModeForStart = mActionMode;
        order.verify(mLogger).onSelectionStarted(AMPHITHEATRE, 5, true);

        // No expansion.
        mController.getResultCallback().onClassified(result);
        order.verify(mLogger)
                .onSelectionModified(eq(AMPHITHEATRE), eq(5), any(SelectionClient.Result.class));

        // Dragging selection handle, select "1600 Amphitheatre".
        showSelectionMenu(
                mController,
                AMPHITHEATRE_FULL.substring(0, 17),
                /* selectionStartOffset= */ 0,
                MenuSourceType.TOUCH_HANDLE);

        order.verify(mLogger, never())
                .onSelectionModified(anyString(), anyInt(), any(SelectionClient.Result.class));
        mController.getResultCallback().onClassified(resultForNoChange());
        order.verify(mLogger)
                .onSelectionModified(
                        eq("1600 Amphitheatre"), eq(0), isA(SelectionClient.Result.class));
    }

    @Test
    @Feature({"TextInput", "SmartSelection"})
    public void testBlockSelectionClientWhenUnprovisioned() {
        // Device is not provisioned.
        Settings.Global.putInt(mContentResolver, Settings.Global.DEVICE_PROVISIONED, 0);

        assertNull(
                SmartSelectionClient.fromWebContents(
                        mController.getResultCallback(), mWebContents));
    }

    @Test
    @Feature({"TextInput", "SmartSelection"})
    public void testBlockSelectionClientWhenIncognito() {
        // Incognito.
        when(mWebContents.isIncognito()).thenReturn(true);

        assertNull(
                SmartSelectionClient.fromWebContents(
                        mController.getResultCallback(), mWebContents));
    }

    @Test
    @Feature({"TextInput", "Magnifier"})
    public void testHandleObserverSelectionHandle() {
        InOrder order = inOrder(mMagnifierAnimator);
        mController.setMagnifierAnimator(mMagnifierAnimator);

        // Selection handles shown.
        mController.onSelectionEvent(SelectionEventType.SELECTION_HANDLES_SHOWN, 0, 0, 1, 1);

        // Selection handles drag started.
        mController.onDragUpdate(TouchSelectionDraggableType.TOUCH_HANDLE, 0.f, 0.f);
        order.verify(mMagnifierAnimator).handleDragStartedOrMoved(0.f, 0.f);

        // Moving.
        mController.onDragUpdate(TouchSelectionDraggableType.TOUCH_HANDLE, 5.f, 5.f);
        order.verify(mMagnifierAnimator).handleDragStartedOrMoved(5.f, 5.f);

        // Selection handle drag stopped.
        mController.onSelectionEvent(SelectionEventType.SELECTION_HANDLE_DRAG_STOPPED, 0, 0, 1, 1);
        order.verify(mMagnifierAnimator).handleDragStopped();
    }

    @Test
    @Feature({"TextInput", "Magnifier"})
    public void testHandleObserverInsertionHandle() {
        InOrder order = inOrder(mMagnifierAnimator);
        mController.setMagnifierAnimator(mMagnifierAnimator);

        // Insertion handle shown.
        mController.onSelectionEvent(SelectionEventType.INSERTION_HANDLE_SHOWN, 0, 0, 1, 1);

        // Insertion handle drag started.
        mController.onDragUpdate(TouchSelectionDraggableType.TOUCH_HANDLE, 0.f, 0.f);
        order.verify(mMagnifierAnimator).handleDragStartedOrMoved(0.f, 0.f);

        // Moving.
        mController.onDragUpdate(TouchSelectionDraggableType.TOUCH_HANDLE, 5.f, 5.f);
        order.verify(mMagnifierAnimator).handleDragStartedOrMoved(5.f, 5.f);

        // Insertion handle drag stopped.
        mController.onSelectionEvent(SelectionEventType.INSERTION_HANDLE_DRAG_STOPPED, 0, 0, 1, 1);
        order.verify(mMagnifierAnimator).handleDragStopped();
    }

    @Test
    @Feature({"TextInput", "Magnifier"})
    public void testSetUseWindowReadbackView() {
        when(mWindowAndroid.getReadbackView()).thenReturn(mWindowReadbackView);
        SelectionPopupControllerImpl.setShouldGetReadbackViewFromWindowAndroid();

        // Default: sShouldGetReadbackViewFromWindowAndroid is true, so returns windowReadbackView.
        assertEquals(mWindowReadbackView, mController.getReadbackViewCallback().getReadbackView());

        // When useWindowReadbackView is explicitly set to false, it overrides to mView.
        mController.setUseWindowReadbackView(false);
        assertEquals(mView, mController.getReadbackViewCallback().getReadbackView());

        // When useWindowReadbackView is explicitly set to true, it returns windowReadbackView.
        mController.setUseWindowReadbackView(true);
        assertEquals(mWindowReadbackView, mController.getReadbackViewCallback().getReadbackView());
    }

    @Test
    @Feature({"TextInput", "HandleHapticFeedback"})
    public void testInsertionHandleHapticFeedback() {
        SelectionPopupControllerImpl spyController = Mockito.spy(mController);
        spyController.onSelectionEvent(SelectionEventType.INSERTION_HANDLE_MOVED, 0, 0, 1, 1);
        // Any INSERTION_HANDLE_MOVED before INSERTION_HANDLE_DRAG_STARTED should not trigger haptic
        // feedback.
        Mockito.verify(spyController, never()).performHapticFeedback();

        spyController.onSelectionEvent(
                SelectionEventType.INSERTION_HANDLE_DRAG_STARTED, 0, 0, 1, 1);
        spyController.onSelectionEvent(SelectionEventType.INSERTION_HANDLE_MOVED, 0, 0, 1, 1);
        spyController.onSelectionEvent(SelectionEventType.INSERTION_HANDLE_MOVED, 0, 0, 1, 1);
        spyController.onSelectionEvent(
                SelectionEventType.INSERTION_HANDLE_DRAG_STOPPED, 0, 0, 1, 1);

        // We called twice.
        Mockito.verify(spyController, times(2)).performHapticFeedback();

        spyController.onSelectionEvent(SelectionEventType.INSERTION_HANDLE_MOVED, 0, 0, 1, 1);
        // Any INSERTION_HANDLE_MOVED after INSERTION_HANDLE_DRAG_STOPPED should not trigger more
        // haptic feedback.
        Mockito.verify(spyController, times(2)).performHapticFeedback();
    }

    @Test
    @Feature({"TextInput", "HandleHapticFeedback"})
    public void testSelectionHandleHapticFeedback() {
        SelectionPopupControllerImpl spyController = Mockito.spy(mController);
        spyController.onSelectionEvent(SelectionEventType.SELECTION_HANDLES_MOVED, 0, 0, 1, 1);
        // Any SELECTION_HANDLES_MOVED before SELECTION_HANDLE_DRAG_STARTED should not trigger
        // haptic feedback.
        Mockito.verify(spyController, never()).performHapticFeedback();

        spyController.onSelectionEvent(
                SelectionEventType.SELECTION_HANDLE_DRAG_STARTED, 0, 0, 1, 1);
        spyController.onSelectionEvent(SelectionEventType.SELECTION_HANDLES_MOVED, 0, 0, 1, 1);
        spyController.onSelectionEvent(SelectionEventType.SELECTION_HANDLES_MOVED, 0, 0, 1, 1);
        spyController.onSelectionEvent(
                SelectionEventType.SELECTION_HANDLE_DRAG_STOPPED, 0, 0, 1, 1);

        // We called twice.
        Mockito.verify(spyController, times(2)).performHapticFeedback();

        spyController.onSelectionEvent(SelectionEventType.SELECTION_HANDLES_MOVED, 0, 0, 1, 1);
        // Any SELECTION_HANDLES_MOVED after SELECTION_HANDLE_DRAG_STOPPED should not trigger more
        // haptic feedback.
        Mockito.verify(spyController, times(2)).performHapticFeedback();
    }

    @Test
    @Feature({"TextInput"})
    public void testSelectionWhenUnselectAndFocusedNodeChanged() {
        SelectionPopupControllerImpl spyController = Mockito.spy(mController);

        mView.mActionModeForStart = mActionMode;

        // Long press triggered showSelectionMenu() call.
        showSelectionMenu(
                spyController,
                AMPHITHEATRE_FULL,
                /* selectionStartOffset= */ 0,
                MenuSourceType.LONG_PRESS);

        assertEquals(1, mView.mStartActionModeCount);
        assertNull(mView.mLastActionModeCallback);
        assertEquals(ActionMode.TYPE_FLOATING, mView.mLastActionModeType);
        // showSelectionMenu() will invoke the first call to finishActionMode() in the
        // showActionModeOrClearOnFailure().
        Mockito.verify(spyController, times(1)).finishActionMode();
        assertTrue(spyController.isSelectActionBarShowing());
        assertTrue(spyController.isSelectActionBarShowingSupplier().get());

        // Clear the selected text.
        spyController.onSelectionChanged("");
        // Changed the focused node attribute to non-editable and non-password.
        spyController.updateSelectionState(false, false);

        // finishActionMode will be called twice for unselect.
        Mockito.verify(spyController, times(2)).finishActionMode();

        // SELECTION_HANDLES_CLEARED happens.
        spyController.onSelectionEvent(SelectionEventType.SELECTION_HANDLES_CLEARED, 0, 0, 1, 1);

        assertFalse(spyController.isSelectActionBarShowing());
        assertFalse(spyController.isSelectActionBarShowingSupplier().get());
        Mockito.verify(spyController, times(3)).finishActionMode();
    }

    @Test
    @Feature({"TextInput"})
    public void testSelectionWhenWindowIsNull() {
        SelectionPopupControllerImpl spyController = Mockito.spy(mController);

        mView.mActionModeForStart = mActionMode;

        // Long press triggered showSelectionMenu() call.
        showSelectionMenu(
                spyController,
                AMPHITHEATRE_FULL,
                /* selectionStartOffset= */ 0,
                MenuSourceType.LONG_PRESS);

        assertEquals(1, mView.mStartActionModeCount);
        assertNull(mView.mLastActionModeCallback);
        assertEquals(ActionMode.TYPE_FLOATING, mView.mLastActionModeType);
        // showSelectionMenu() will invoke the first call to finishActionMode() in the
        // showActionModeOrClearOnFailure().
        Mockito.verify(spyController, times(1)).finishActionMode();
        assertTrue(spyController.isSelectActionBarShowing());
        assertTrue(spyController.isSelectActionBarShowingSupplier().get());

        // Setting the window to null should clear selections and reset the state.
        spyController.onWindowAndroidChanged(null);
        // Changed the focused node attribute to non-editable and non-password.
        spyController.updateSelectionState(false, false);

        // finishActionMode will be called twice for unselect.
        Mockito.verify(spyController, times(2)).finishActionMode();

        // SELECTION_HANDLES_CLEARED happens.
        spyController.onSelectionEvent(SelectionEventType.SELECTION_HANDLES_CLEARED, 0, 0, 1, 1);

        assertFalse(spyController.isSelectActionBarShowing());
        assertFalse(spyController.isSelectActionBarShowingSupplier().get());
        Mockito.verify(spyController, times(3)).finishActionMode();
    }

    @Test
    @Feature({"TextInput"})
    public void testProcessTextMenuItemWithActivityInfo() {
        // TODO(ctzsm): Consider a better way to distinguish app context and |mContext|.
        ContextUtils.initApplicationContextForTests(mContext);

        // test activityInfo exported=false
        List<ResolveInfo> list1 = new ArrayList<>();
        ResolveInfo resolveInfo1 =
                createResolveInfoWithActivityInfo(
                        "ProcessTextActivity1", false, /* drawable= */ null);
        list1.add(resolveInfo1);
        when(mPackageManager.queryIntentActivities(any(Intent.class), anyInt())).thenReturn(list1);

        Menu menu1 = new RoboMenu();
        assertEquals(0, menu1.size());
        populateMenuWithTextProcessingItems(menu1);
        assertEquals(0, menu1.size());

        // test activityInfo exported=true
        List<ResolveInfo> list2 = new ArrayList<>();
        ResolveInfo resolveInfo2 =
                createResolveInfoWithActivityInfo(
                        "ProcessTextActivity2", true, /* drawable= */ null);
        list2.add(resolveInfo2);
        when(mPackageManager.queryIntentActivities(any(Intent.class), anyInt())).thenReturn(list2);

        Menu menu2 = new RoboMenu();
        assertEquals(0, menu2.size());
        populateMenuWithTextProcessingItems(menu2);
        assertEquals(1, menu2.size());

        // test null activityInfo
        List<ResolveInfo> list3 = new ArrayList<>();
        ResolveInfo resolveInfo3 = new ResolveInfo();
        resolveInfo3.activityInfo = null;
        list3.add(resolveInfo3);
        when(mPackageManager.queryIntentActivities(any(Intent.class), anyInt())).thenReturn(list3);

        Menu menu3 = new RoboMenu();
        assertEquals(0, menu3.size());
        populateMenuWithTextProcessingItems(menu3);
        assertEquals(0, menu3.size());
    }

    @Test
    @Feature({"TextInput"})
    public void testShowDropdownMenuWhenMenuSourceIsMouse() {
        setDropdownMenuFeatureEnabled(true);
        SelectionPopupControllerImpl spyController = Mockito.spy(mController);
        SelectionDropdownMenuDelegate dropdownMenuDelegate =
                Mockito.spy(new TestSelectionDropdownMenuDelegate());
        spyController.setDropdownMenuDelegate(dropdownMenuDelegate);
        showSelectionMenu(
                spyController,
                AMPHITHEATRE_FULL,
                /* selectionStartOffset= */ 0,
                MenuSourceType.MOUSE);
        Mockito.verify(spyController, times(1)).createAndShowDropdownMenu();
        Mockito.verify(spyController, times(1)).destroyActionModeAndKeepSelection();
        Mockito.verify(dropdownMenuDelegate, times(1)).dismiss();
        Mockito.verify(dropdownMenuDelegate, times(1))
                .show(any(), any(), any(), any(), any(), anyInt(), anyInt());
        Mockito.verify(spyController, never()).showActionModeOrClearOnFailure();
    }

    @Test
    @Feature({"TextInput"})
    public void testDropdownMenuNotShownWhenEmpty() {
        setDropdownMenuFeatureEnabled(true);
        SelectionPopupControllerImpl spyController = Mockito.spy(mController);
        SelectionDropdownMenuDelegate dropdownMenuDelegate =
                Mockito.spy(new TestSelectionDropdownMenuDelegate());
        spyController.setDropdownMenuDelegate(dropdownMenuDelegate);
        spyController.showSelectionMenu(
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                /* isEditable= */ false,
                /* isPasswordType= */ false,
                /* selectionText= */ "",
                /* selectionStartOffset= */ 0,
                /* canSelectAll= */ false,
                /* canRichlyEdit= */ false,
                /* shouldSuggest= */ false,
                MenuSourceType.MOUSE,
                mRenderFrameHost,
                mMenuModelBridge);
        Mockito.verify(spyController, times(1)).createAndShowDropdownMenu();
        Mockito.verify(dropdownMenuDelegate, times(1)).dismiss();
        Mockito.verify(dropdownMenuDelegate, never())
                .show(any(), any(), any(), any(), any(), anyInt(), anyInt());
    }

    @Test
    @Feature({"TextInput"})
    @Features.EnableFeatures(BlinkFeatures.ANDROID_KEYBOARD_CONTEXT_MENU)
    public void testShowDropdownMenuWhenMenuSourceIsKeyboard() {
        setDropdownMenuFeatureEnabled(true);
        SelectionPopupControllerImpl spyController = Mockito.spy(mController);
        SelectionDropdownMenuDelegate dropdownMenuDelegate =
                Mockito.spy(new TestSelectionDropdownMenuDelegate());
        spyController.setDropdownMenuDelegate(dropdownMenuDelegate);
        showSelectionMenu(
                spyController,
                AMPHITHEATRE_FULL,
                /* selectionStartOffset= */ 0,
                MenuSourceType.KEYBOARD);
        Mockito.verify(spyController, times(1)).createAndShowDropdownMenu();
        Mockito.verify(spyController, times(1)).destroyActionModeAndKeepSelection();
        Mockito.verify(dropdownMenuDelegate, times(1)).dismiss();
        Mockito.verify(dropdownMenuDelegate, times(1))
                .show(any(), any(), any(), any(), any(), anyInt(), anyInt());
        Mockito.verify(spyController, never()).showActionModeOrClearOnFailure();
    }

    @Test
    @Feature({"TextInput"})
    @Features.DisableFeatures(BlinkFeatures.ANDROID_KEYBOARD_CONTEXT_MENU)
    public void testShowActionModeWhenMenuSourceIsKeyboardAndFeatureDisabled() {
        setDropdownMenuFeatureEnabled(true);
        SelectionPopupControllerImpl spyController = Mockito.spy(mController);
        SelectionDropdownMenuDelegate dropdownMenuDelegate =
                Mockito.spy(new TestSelectionDropdownMenuDelegate());
        spyController.setDropdownMenuDelegate(dropdownMenuDelegate);
        showSelectionMenu(
                spyController,
                AMPHITHEATRE_FULL,
                /* selectionStartOffset= */ 0,
                MenuSourceType.KEYBOARD);
        Mockito.verify(spyController, times(1)).showActionModeOrClearOnFailure();
        Mockito.verify(dropdownMenuDelegate, times(1)).dismiss();
        Mockito.verify(spyController, never()).createAndShowDropdownMenu();
    }

    @Test
    @Feature({"TextInput"})
    public void allItemsArePresentInDropdownMenu() {
        // Adds numItemsPerGroup to each menu group and then builds a dropdown menu. Asserts that
        // all the items were added properly by adding the items to a set at creation time and
        // removing them again when building the dropdown menu.
        int numItemsPerGroup = 8;
        HashSet<Integer> ids = new HashSet<>();
        PendingSelectionMenu pendingMenu =
                new PendingSelectionMenu(
                        mContext,
                        MenuType.DROPDOWN,
                        false,
                        false,
                        "",
                        mSelectionActionMenuDelegate);
        for (@ItemGroupOffset
        int group :
                new int[] {
                    ItemGroupOffset.ASSIST_ITEMS,
                    ItemGroupOffset.DEFAULT_ITEMS,
                    ItemGroupOffset.SECONDARY_ASSIST_ITEMS,
                    ItemGroupOffset.TEXT_PROCESSING_ITEMS
                }) {
            for (int i = 0; i < numItemsPerGroup; i++) {
                int id = group + i;
                pendingMenu.addMenuItem(
                        new SelectionMenuItem.Builder("")
                                .setId(id)
                                .setOrderAndCategory(i, group)
                                .build());
                ids.add(id);
            }
        }
        TestSelectionDropdownMenuDelegate delegate =
                new TestSelectionDropdownMenuDelegate() {
                    @Override
                    public MVCListAdapter.ListItem getMenuItem(
                            String title,
                            @Nullable String contentDescription,
                            int groupId,
                            int id,
                            @Nullable Drawable startIcon,
                            boolean isIconTintable,
                            boolean groupContainsIcon,
                            boolean enabled,
                            @Nullable Intent intent,
                            int order) {
                        ids.remove(id);
                        return super.getMenuItem(
                                title,
                                contentDescription,
                                groupId,
                                id,
                                startIcon,
                                isIconTintable,
                                groupContainsIcon,
                                enabled,
                                intent,
                                order);
                    }
                };
        pendingMenu.getMenuAsDropdown(delegate);
        assertTrue(ids.isEmpty());
    }

    @Test
    @Feature({"TextInput"})
    public void testShowPasteMenuWhenSourceIsLongPressWithNoSelection() {
        setDropdownMenuFeatureEnabled(true);
        SelectionPopupControllerImpl spyController = Mockito.spy(mController);
        SelectionDropdownMenuDelegate dropdownMenuDelegate =
                Mockito.spy(new TestSelectionDropdownMenuDelegate());
        spyController.setDropdownMenuDelegate(dropdownMenuDelegate);
        showSelectionMenu(
                spyController, "", /* selectionStartOffset= */ 0, MenuSourceType.LONG_PRESS);
        Mockito.verify(spyController, times(1)).showActionModeOrClearOnFailure();
        Mockito.verify(dropdownMenuDelegate, times(1)).dismiss();
        Mockito.verify(spyController, never()).createAndShowDropdownMenu();
    }

    @Test
    @Feature({"TextInput"})
    public void testShowSelectionActionMenuWhenSourceIsLongPressWithSelection() {
        setDropdownMenuFeatureEnabled(true);
        SelectionPopupControllerImpl spyController = Mockito.spy(mController);
        SelectionDropdownMenuDelegate dropdownMenuDelegate =
                Mockito.spy(new TestSelectionDropdownMenuDelegate());
        spyController.setDropdownMenuDelegate(dropdownMenuDelegate);
        showSelectionMenu(
                spyController,
                AMPHITHEATRE_FULL,
                /* selectionStartOffset= */ 0,
                MenuSourceType.LONG_PRESS);
        Mockito.verify(spyController, times(1)).showActionModeOrClearOnFailure();
        Mockito.verify(dropdownMenuDelegate, times(1)).dismiss();
        Mockito.verify(spyController, never()).createAndShowDropdownMenu();
    }

    @Test
    public void testMenuIsCachedForSameSelectionStateIfDelegateIsNull() {
        Assert.assertNull(mController.getSelectionMenuCachedResultForTesting());

        // Called twice to check the selection menu has been cached properly.
        showSelectionMenu(
                mController,
                AMPHITHEATRE_FULL,
                /* selectionStartOffset= */ 0,
                MenuSourceType.MOUSE);

        PendingSelectionMenu pendingMenu = mController.getPendingSelectionMenu(MenuType.FLOATING);
        showSelectionMenu(
                mController,
                AMPHITHEATRE_FULL,
                /* selectionStartOffset= */ 0,
                MenuSourceType.MOUSE);

        Assert.assertNotNull(mController.getSelectionMenuCachedResultForTesting());
        Assert.assertSame(pendingMenu, mController.getPendingSelectionMenu(MenuType.FLOATING));
    }

    @Test
    public void testCacheHitBypassesClassificationRequest() {
        Assert.assertNull(mController.getSelectionMenuCachedResultForTesting());

        mView.mActionModeForStart = mActionMode;

        SelectionClient.Result result = resultForNoChange();
        mTestSelectionClient.setResult(result);
        mController.setSelectionClient(mTestSelectionClient);

        // First show: Cache miss, should call requestSelectionPopupUpdates
        showSelectionMenu(
                mController,
                AMPHITHEATRE_FULL,
                /* selectionStartOffset= */ 0,
                MenuSourceType.MOUSE);
        mController.getPendingSelectionMenu(MenuType.FLOATING);

        Mockito.verify(mTestSelectionClient, times(1)).requestSelectionPopupUpdates(anyBoolean());
        Assert.assertNotNull(mController.getSelectionMenuCachedResultForTesting());

        // Second show (same selection): Cache hit, should NOT call requestSelectionPopupUpdates
        showSelectionMenu(
                mController,
                AMPHITHEATRE_FULL,
                /* selectionStartOffset= */ 0,
                MenuSourceType.MOUSE);

        // Verify it was still only called once (from the first show)
        Mockito.verify(mTestSelectionClient, times(1)).requestSelectionPopupUpdates(anyBoolean());
    }

    @Test
    public void testCacheHitDoesNotBypassClassificationAfterEmptyResult() {
        verifyClassificationRetriedAfterEmptyResult(resultForNoChange());
    }

    @Test
    public void testCacheHitDoesNotBypassClassificationAfterEmptyResult_textOnlyRetry() {
        SelectionClient.Result textOnlyResult = new SelectionClient.Result();
        textOnlyResult.text = AMPHITHEATRE_FULL;
        verifyClassificationRetriedAfterEmptyResult(textOnlyResult);
    }

    private void verifyClassificationRetriedAfterEmptyResult(SelectionClient.Result retryResult) {
        Assert.assertNull(mController.getSelectionMenuCachedResultForTesting());

        mView.mActionModeForStart = mActionMode;

        // An empty result is what the SelectionClient delivers when classification fails or times
        // out.
        mTestSelectionClient.setResult(new SelectionClient.Result());
        mController.setSelectionClient(mTestSelectionClient);

        // First show: the menu built from the empty result is cached.
        showSelectionMenu(
                mController,
                AMPHITHEATRE_FULL,
                /* selectionStartOffset= */ 0,
                MenuSourceType.MOUSE);
        mController.getPendingSelectionMenu(MenuType.FLOATING);

        Mockito.verify(mTestSelectionClient, times(1)).requestSelectionPopupUpdates(anyBoolean());
        Assert.assertNotNull(mController.getSelectionMenuCachedResultForTesting());

        // Second show (same selection): the cached entry holds no real classification, so the
        // request has to be made again instead of reusing the failure.
        mTestSelectionClient.setResult(retryResult);
        showSelectionMenu(
                mController,
                AMPHITHEATRE_FULL,
                /* selectionStartOffset= */ 0,
                MenuSourceType.MOUSE);
        mController.getPendingSelectionMenu(MenuType.FLOATING);

        Mockito.verify(mTestSelectionClient, times(2)).requestSelectionPopupUpdates(anyBoolean());
        Assert.assertSame(retryResult, mController.getClassificationResult());

        // Third show (same selection): Cache hit, the retry result replaced the empty one.
        showSelectionMenu(
                mController,
                AMPHITHEATRE_FULL,
                /* selectionStartOffset= */ 0,
                MenuSourceType.MOUSE);

        Mockito.verify(mTestSelectionClient, times(2)).requestSelectionPopupUpdates(anyBoolean());
        Assert.assertSame(retryResult, mController.getClassificationResult());
    }

    @Test
    public void testMenuCacheClearedOnWindowAndroidChanged() {
        showSelectionMenu(
                mController,
                AMPHITHEATRE_FULL,
                /* selectionStartOffset= */ 0,
                MenuSourceType.MOUSE);
        mController.getPendingSelectionMenu(MenuType.FLOATING);
        Assert.assertNotNull(mController.getSelectionMenuCachedResultForTesting());

        mController.onWindowAndroidChanged(mNewWindowAndroid);

        Assert.assertNull(mController.getSelectionMenuCachedResultForTesting());
    }

    @Test
    public void testSelectionHandlesCleared_clearsClassificationResult() {
        mView.mActionModeForStart = mActionMode;
        mTestSelectionClient.setResult(resultForNoChange());
        mController.setSelectionClient(mTestSelectionClient);

        // Populate cache and mClassificationResult
        showSelectionMenu(mController, AMPHITHEATRE_FULL, 0, MenuSourceType.MOUSE);
        mController.getPendingSelectionMenu(MenuType.FLOATING);
        Assert.assertNotNull(mController.getClassificationResult());

        // Trigger SELECTION_HANDLES_CLEARED
        mController.onSelectionEvent(SelectionEventType.SELECTION_HANDLES_CLEARED, 0, 0, 0, 0);

        // Verify mClassificationResult is cleared
        Assert.assertNull(mController.getClassificationResult());

        // Next show should be a cache hit (restored from cache)
        showSelectionMenu(mController, AMPHITHEATRE_FULL, 0, MenuSourceType.MOUSE);
        Assert.assertNotNull(mController.getClassificationResult());
        Mockito.verify(mTestSelectionClient, times(1)).requestSelectionPopupUpdates(anyBoolean());
    }

    @Test
    public void testSelectionChangedToEmpty_clearsClassificationResult() {
        mView.mActionModeForStart = mActionMode;
        mTestSelectionClient.setResult(resultForNoChange());
        mController.setSelectionClient(mTestSelectionClient);

        // Populate cache and mClassificationResult
        showSelectionMenu(mController, AMPHITHEATRE_FULL, 0, MenuSourceType.MOUSE);
        mController.getPendingSelectionMenu(MenuType.FLOATING);
        Assert.assertNotNull(mController.getClassificationResult());

        // Trigger onSelectionChanged("") (unselect)
        mController.onSelectionChanged("");

        // Verify mClassificationResult is cleared
        Assert.assertNull(mController.getClassificationResult());

        // Next show should be a cache hit
        showSelectionMenu(mController, AMPHITHEATRE_FULL, 0, MenuSourceType.MOUSE);
        Assert.assertNotNull(mController.getClassificationResult());
        Mockito.verify(mTestSelectionClient, times(1)).requestSelectionPopupUpdates(anyBoolean());
    }

    @Test
    public void testSelectionHandlesMovedDuringDrag_clearsClassificationResult() {
        mView.mActionModeForStart = mActionMode;
        mTestSelectionClient.setResult(resultForNoChange());
        mController.setSelectionClient(mTestSelectionClient);

        // Populate cache and mClassificationResult
        showSelectionMenu(mController, AMPHITHEATRE_FULL, 0, MenuSourceType.MOUSE);
        mController.getPendingSelectionMenu(MenuType.FLOATING);
        Assert.assertNotNull(mController.getClassificationResult());

        // Start drag
        mController.onSelectionEvent(SelectionEventType.SELECTION_HANDLE_DRAG_STARTED, 0, 0, 0, 0);

        // Move handles during drag
        mController.onSelectionEvent(SelectionEventType.SELECTION_HANDLES_MOVED, 0, 0, 0, 0);

        // Verify mClassificationResult is cleared
        Assert.assertNull(mController.getClassificationResult());

        // Drag stopped, reshow menu
        mController.onSelectionEvent(SelectionEventType.SELECTION_HANDLE_DRAG_STOPPED, 0, 0, 0, 0);

        // Simulate reshowing the menu
        showSelectionMenu(mController, AMPHITHEATRE_FULL, 0, MenuSourceType.MOUSE);

        // Next show should be a cache hit (restored from cache)
        Assert.assertNotNull(mController.getClassificationResult());
        Mockito.verify(mTestSelectionClient, times(1)).requestSelectionPopupUpdates(anyBoolean());
    }

    @Test
    public void testSelectionHandlesMovedNotDuringDrag_doesNotClearClassificationResult() {
        mView.mActionModeForStart = mActionMode;
        mTestSelectionClient.setResult(resultForNoChange());
        mController.setSelectionClient(mTestSelectionClient);

        // Populate cache and mClassificationResult
        showSelectionMenu(mController, AMPHITHEATRE_FULL, 0, MenuSourceType.MOUSE);
        mController.getPendingSelectionMenu(MenuType.FLOATING);
        Assert.assertNotNull(mController.getClassificationResult());

        // Move handles NOT during drag (mIsInHandleDragging is false)
        mController.onSelectionEvent(SelectionEventType.SELECTION_HANDLES_MOVED, 0, 0, 0, 0);

        // Verify mClassificationResult is NOT cleared
        Assert.assertNotNull(mController.getClassificationResult());

        // Next show should be a cache hit (total 1 requestSelectionPopupUpdates)
        showSelectionMenu(mController, AMPHITHEATRE_FULL, 0, MenuSourceType.MOUSE);
        Mockito.verify(mTestSelectionClient, times(1)).requestSelectionPopupUpdates(anyBoolean());
    }

    @Test
    public void testMenuIsProcessedForSameSelectionStateIfCachingNotEnabledByDelegate() {
        Assert.assertNull(mController.getSelectionMenuCachedResultForTesting());
        mController.setSelectionActionMenuDelegate(mSelectionActionMenuDelegate);
        when(mSelectionActionMenuDelegate.canReuseCachedSelectionMenu(anyInt())).thenReturn(false);

        // Called twice to check the selection menu has been cached properly.
        showSelectionMenu(
                mController,
                AMPHITHEATRE_FULL,
                /* selectionStartOffset= */ 0,
                MenuSourceType.MOUSE);

        PendingSelectionMenu pendingMenu = mController.getPendingSelectionMenu(MenuType.FLOATING);
        showSelectionMenu(
                mController,
                AMPHITHEATRE_FULL,
                /* selectionStartOffset= */ 0,
                MenuSourceType.MOUSE);

        Assert.assertNotNull(mController.getSelectionMenuCachedResultForTesting());
        Assert.assertNotSame(pendingMenu, mController.getPendingSelectionMenu(MenuType.FLOATING));
    }

    @Test
    public void testMenuIsCachedForSameSelectionStateIfCachingEnabledByDelegate() {
        Assert.assertNull(mController.getSelectionMenuCachedResultForTesting());
        mController.setSelectionActionMenuDelegate(mSelectionActionMenuDelegate);
        when(mSelectionActionMenuDelegate.canReuseCachedSelectionMenu(anyInt())).thenReturn(true);

        // Called twice to check the selection menu has been cached properly.
        showSelectionMenu(
                mController,
                AMPHITHEATRE_FULL,
                /* selectionStartOffset= */ 0,
                MenuSourceType.MOUSE);

        PendingSelectionMenu pendingMenu = mController.getPendingSelectionMenu(MenuType.FLOATING);
        showSelectionMenu(
                mController,
                AMPHITHEATRE_FULL,
                /* selectionStartOffset= */ 0,
                MenuSourceType.MOUSE);

        Assert.assertNotNull(mController.getSelectionMenuCachedResultForTesting());
        Assert.assertSame(pendingMenu, mController.getPendingSelectionMenu(MenuType.FLOATING));
    }

    @Test
    @SuppressWarnings("AssertSameIncompatible")
    public void testNewMenuIsProcessedForDifferentSelectionState() {
        Assert.assertNull(mController.getSelectionMenuCachedResultForTesting());

        showSelectionMenu(
                mController,
                AMPHITHEATRE_FULL,
                /* selectionStartOffset= */ 0,
                MenuSourceType.MOUSE);

        PendingSelectionMenu pendingMenu = mController.getPendingSelectionMenu(MenuType.FLOATING);
        showSelectionMenu(
                mController, AMPHITHEATRE, /* selectionStartOffset= */ 0, MenuSourceType.MOUSE);

        // Check the menu is different and not similar to the one we have stored.
        Assert.assertNotNull(mController.getSelectionMenuCachedResultForTesting());
        Assert.assertNotSame(pendingMenu, mController.getPendingSelectionMenu(MenuType.FLOATING));
        Assert.assertNotSame(
                mController.getSelectionMenuCachedResultForTesting(),
                mController.getPendingSelectionMenu(MenuType.FLOATING));
    }

    @Test
    @Feature({"TextInput"})
    public void testNotSetExclusionRectsOnSelectionHandlesShownEvent() {
        mController.onSelectionEvent(SelectionEventType.SELECTION_HANDLES_SHOWN, 0, 0, 0, 0);
        assertEquals(SENTINEL_EXCLUSION_RECTS, mView.getSystemGestureExclusionRects());
    }

    @Test
    @Feature({"TextInput"})
    public void testNotSetExclusionRectsOnSelectionHandlesMovedEvent() {
        mController.onSelectionEvent(SelectionEventType.SELECTION_HANDLES_MOVED, 0, 0, 0, 0);
        assertEquals(SENTINEL_EXCLUSION_RECTS, mView.getSystemGestureExclusionRects());
    }

    @Test
    @Feature({"TextInput"})
    public void testSetExclusionRectsOnSelectionHandlesClearedEvent() {
        ReflectionHelpers.setStaticField(Build.VERSION.class, "SDK_INT", 29);
        mController.onSelectionEvent(SelectionEventType.SELECTION_HANDLES_CLEARED, 0, 0, 0, 0);
        assertEquals(List.of(new Rect(0, 0, 0, 0)), mView.getSystemGestureExclusionRects());
    }

    @Test
    @Feature({"TextInput"})
    public void testNotSetExclusionRectsOnSelectionHandlesDragStartedEvent() {
        mController.onSelectionEvent(SelectionEventType.SELECTION_HANDLE_DRAG_STARTED, 0, 0, 0, 0);
        assertEquals(SENTINEL_EXCLUSION_RECTS, mView.getSystemGestureExclusionRects());
    }

    @Test
    @Feature({"TextInput"})
    public void testNotSetExclusionRectsOnInsertionHandlesShownEvent() {
        mController.onSelectionEvent(SelectionEventType.INSERTION_HANDLE_SHOWN, 0, 0, 0, 0);
        assertEquals(SENTINEL_EXCLUSION_RECTS, mView.getSystemGestureExclusionRects());
    }

    @Test
    @Feature({"TextInput"})
    public void testNotSetExclusionRectsOnInsertionHandlesMovedEvent() {
        mController.onSelectionEvent(SelectionEventType.INSERTION_HANDLE_MOVED, 0, 0, 0, 0);
        assertEquals(SENTINEL_EXCLUSION_RECTS, mView.getSystemGestureExclusionRects());
    }

    @Test
    @Feature({"TextInput"})
    public void testNotSetExclusionRectsOnInsertionHandleTappedEvent() {
        mController.onSelectionEvent(SelectionEventType.INSERTION_HANDLE_TAPPED, 0, 0, 0, 0);
        assertEquals(SENTINEL_EXCLUSION_RECTS, mView.getSystemGestureExclusionRects());
    }

    @Test
    @Feature({"TextInput"})
    public void testNotSetExclusionRectsOnInsertionHandleClearedEvent() {
        mController.onSelectionEvent(SelectionEventType.INSERTION_HANDLE_CLEARED, 0, 0, 0, 0);
        assertEquals(SENTINEL_EXCLUSION_RECTS, mView.getSystemGestureExclusionRects());
    }

    @Test
    @Feature({"TextInput"})
    public void testNotSetExclusionRectsOnInsertionHandleDragStartedEvent() {
        mController.onSelectionEvent(SelectionEventType.INSERTION_HANDLE_DRAG_STARTED, 0, 0, 0, 0);
        assertEquals(SENTINEL_EXCLUSION_RECTS, mView.getSystemGestureExclusionRects());
    }

    @Test
    @Feature({"TextInput"})
    public void testNotSetExclusionRectsOnInsertionHandleDragStoppedEvent() {
        mController.onSelectionEvent(SelectionEventType.INSERTION_HANDLE_DRAG_STOPPED, 0, 0, 0, 0);
        assertEquals(SENTINEL_EXCLUSION_RECTS, mView.getSystemGestureExclusionRects());
    }

    @Test
    @Feature({"TextInput"})
    public void testSetExclusionRectsOnSelectionHandleDragStopped() {
        SelectionPopupControllerImpl mockController =
                Mockito.spy(
                        SelectionPopupControllerImpl.createForTesting(
                                mWebContents, mPopupController));
        when(mWebContents.getRenderCoordinates()).thenReturn(mRenderCoordinates);
        when(mRenderCoordinates.getDeviceScaleFactor()).thenReturn(1.0f);
        when(mRenderCoordinates.getContentOffsetTopPix()).thenReturn(0.0f);
        ReflectionHelpers.setStaticField(Build.VERSION.class, "SDK_INT", 29);
        Object[] handleRects = new Rect[2];
        handleRects[0] = new Rect(0, 0, 10, 10);
        handleRects[1] = new Rect(10, 10, 20, 20);
        List<Rect> rects = new ArrayList<>();
        rects.add((Rect) handleRects[0]);
        rects.add((Rect) handleRects[1]);
        when(mockController.getTouchHandleRects()).thenReturn(handleRects);
        mockController.onSelectionEvent(
                SelectionEventType.SELECTION_HANDLE_DRAG_STOPPED, 0, 0, 0, 0);
        assertEquals(rects, mView.getSystemGestureExclusionRects());
    }

    @Test
    @Feature({"TextInput"})
    public void testNotSetExclusionRectsWithNullView() {
        ReflectionHelpers.setStaticField(Build.VERSION.class, "SDK_INT", 29);
        when(mWebContents.getViewAndroidDelegate()).thenReturn(null);
        mController.onSelectionEvent(SelectionEventType.SELECTION_HANDLE_DRAG_STOPPED, 0, 0, 0, 0);
        assertEquals(SENTINEL_EXCLUSION_RECTS, mView.getSystemGestureExclusionRects());
    }

    @Test
    @Feature("ExtensionContextMenuItems")
    public void testExtraMenuItems() {
        setDropdownMenuFeatureEnabled(true);
        List<ListItem> extraItems =
                List.of(
                        new ListItem(
                                MENU_ITEM,
                                new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                                        .with(TITLE, EXTRA_MENU_ITEM_TITLE)
                                        .build()));
        when(mMenuModelBridge.getListItems()).thenReturn(extraItems);
        SelectionPopupControllerImpl spyController = Mockito.spy(mController);
        SelectionDropdownMenuDelegate dropdownMenuDelegate =
                Mockito.spy(new TestSelectionDropdownMenuDelegate());
        spyController.setDropdownMenuDelegate(dropdownMenuDelegate);
        showSelectionMenu(
                spyController,
                AMPHITHEATRE_FULL,
                /* selectionStartOffset= */ 0,
                MenuSourceType.MOUSE);
        ArgumentCaptor<ModelList> modelList = ArgumentCaptor.captor();
        Mockito.verify(dropdownMenuDelegate, times(1))
                .show(any(), any(), modelList.capture(), any(), any(), anyInt(), anyInt());
        // Assert that extra item inserted at end.
        ModelList result = modelList.getValue();
        ListItem lastItem = result.get(result.size() - 1);
        assertEquals(
                "Expected extra item to have title " + EXTRA_MENU_ITEM_TITLE,
                EXTRA_MENU_ITEM_TITLE,
                lastItem.model.get(TITLE));
    }

    @Test
    @Feature("ExtensionContextMenuItems")
    public void testSubMenuInDropdownMenu() {
        setDropdownMenuFeatureEnabled(true);

        // Create submenu items
        List<ListItem> submenuItems = new ArrayList<>();
        PropertyModel submenuItem1 =
                new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                        .with(ListMenuItemProperties.TITLE, "Submenu Item 1")
                        .build();
        submenuItems.add(new ListItem(MENU_ITEM, submenuItem1));

        // Create main menu item with submenu
        PropertyModel mainMenuItem =
                new PropertyModel.Builder(ListMenuSubmenuItemProperties.ALL_KEYS)
                        .with(ListMenuItemProperties.TITLE, "Main Menu Item with Submenu")
                        .with(ListMenuSubmenuItemProperties.SUBMENU_PROVIDER, () -> submenuItems)
                        .build();
        ListItem mainListItem = new ListItem(MENU_ITEM, mainMenuItem);

        List<ListItem> items = List.of(mainListItem);

        when(mMenuModelBridge.getListItems()).thenReturn(items);
        SelectionPopupControllerImpl spyController = Mockito.spy(mController);
        spyController.setActionModeCallback(mActionModeCallback);
        SelectionDropdownMenuDelegate dropdownMenuDelegate =
                Mockito.spy(new TestSelectionDropdownMenuDelegate());
        spyController.setDropdownMenuDelegate(dropdownMenuDelegate);
        showSelectionMenu(
                spyController,
                AMPHITHEATRE_FULL,
                /* selectionStartOffset= */ 0,
                MenuSourceType.MOUSE);
        Mockito.verify(dropdownMenuDelegate, times(1))
                .show(
                        any(),
                        any(),
                        any(),
                        mClickListenerCaptor.capture(),
                        any(),
                        anyInt(),
                        anyInt());
        SelectionDropdownMenuDelegate.ItemClickListener listener = mClickListenerCaptor.getValue();

        // Click on the main menu item with submenu, menu should not be dismissed.
        listener.onItemClick(mainListItem.model);
        Mockito.verify(mActionModeCallback, times(1)).onDropdownItemClicked(any(), eq(false));

        // Click on the submenu item, menu should be dismissed.
        listener.onItemClick(submenuItems.get(0).model);
        Mockito.verify(mActionModeCallback, times(1)).onDropdownItemClicked(any(), eq(true));
    }

    private void showSelectionMenu(
            SelectionPopupControllerImpl selectionPopupController,
            String selectedText,
            int selectionStartOffset,
            int sourceType) {
        selectionPopupController.showSelectionMenu(
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                /* isEditable= */ true,
                /* isPasswordType= */ false,
                selectedText,
                selectionStartOffset,
                /* canSelectAll= */ true,
                /* canRichlyEdit= */ true,
                /* shouldSuggest= */ true,
                sourceType,
                mRenderFrameHost,
                mMenuModelBridge);
    }

    private void setDropdownMenuFeatureEnabled(boolean enabled) {
        SelectionPopupControllerImpl.setEnableTabletUiModeForTesting(enabled);
    }

    @Test
    @Feature({"TextInput"})
    public void testShowSelectionMenuLatencyMetric() {
        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.SelectionMenu.TimeToShowMenu.ActionMode")) {
            showSelectionMenu(
                    mController,
                    AMPHITHEATRE_FULL,
                    /* selectionStartOffset= */ 0,
                    MenuSourceType.LONG_PRESS);
        }
    }

    @Test
    @Feature({"TextInput"})
    public void testShowSelectionMenuLatencyMetricTablet() {
        setDropdownMenuFeatureEnabled(true);
        mController.setDropdownMenuDelegate(new TestSelectionDropdownMenuDelegate());
        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.SelectionMenu.TimeToShowMenu.Dropdown")) {
            // MOUSE source type triggers dropdown which uses tablet path if enabled
            showSelectionMenu(
                    mController,
                    AMPHITHEATRE_FULL,
                    /* selectionStartOffset= */ 0,
                    MenuSourceType.MOUSE);
        }
    }

    // Result generated by long press "Amphitheatre" in "1600 Amphitheatre Parkway".
    private SelectionClient.Result resultForAmphitheatre() {
        SelectionClient.Result result = new SelectionClient.Result();
        result.startAdjust = -5;
        result.endAdjust = 8;
        result.textClassification = createSingleActionTextClassification("Maps");
        return result;
    }

    // Result generated by long press "Mountain" in "585 Franklin Street, Mountain View, CA 94041".
    private SelectionClient.Result resultForMountain() {
        SelectionClient.Result result = new SelectionClient.Result();
        result.startAdjust = -21;
        result.endAdjust = 15;
        result.textClassification = createSingleActionTextClassification("Maps");
        return result;
    }

    private SelectionClient.Result resultForNoChange() {
        SelectionClient.Result result = new SelectionClient.Result();
        result.startAdjust = 0;
        result.endAdjust = 0;
        result.textClassification = createSingleActionTextClassification("Maps");
        return result;
    }

    private TextClassification createSingleActionTextClassification(String title) {
        Icon actionIcon = Icon.createWithData(new byte[] {}, 0, 0);
        PendingIntent intent =
                PendingIntent.getBroadcast(
                        mContext,
                        0,
                        new Intent(),
                        IntentUtils.getPendingIntentMutabilityFlag(false));
        RemoteAction action = new RemoteAction(actionIcon, title, "This is a menu item", intent);
        return new TextClassification.Builder().addAction(action).build();
    }

    @Test
    @Feature("ExtensionContextMenuItems")
    public void testIntersperseMenuItems() {
        ModelList items = new ModelList();

        // Add standard item (order = 16, e.g. Search Google)
        PropertyModel searchModel =
                new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                        .with(ListMenuItemProperties.ORDER, 16)
                        .with(TITLE, "Search Google")
                        .build();
        items.add(new ListItem(ListItemType.MENU_ITEM, searchModel));

        // Add divider (no ORDER property)
        PropertyModel dividerModel = new PropertyModel(new PropertyKey[] {});
        items.add(new ListItem(ListItemType.DIVIDER, dividerModel));

        // Add text processing item (order = 30)
        PropertyModel textProcModel =
                new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                        .with(ListMenuItemProperties.ORDER, 30)
                        .with(TITLE, "Translate")
                        .build();
        items.add(new ListItem(ListItemType.MENU_ITEM, textProcModel));

        // Add Print item (order = 100)
        PropertyModel printModel =
                new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                        .with(ListMenuItemProperties.ORDER, 100)
                        .with(TITLE, "Print")
                        .build();
        SelectionPopupControllerImpl.intersperseMenuItems(
                items, List.of(new ListItem(ListItemType.MENU_ITEM, printModel)));

        // No existing item has order > 100, so Print is appended at the end.
        assertEquals(4, items.size());
        assertEquals("Print", items.get(3).model.get(TITLE));
    }

    @Test
    @Feature("ExtensionContextMenuItems")
    public void testIntersperseMenuItems_insertsBeforeDividerOfNextGroup() {
        ModelList items = new ModelList();
        items.add(
                new ListItem(
                        ListItemType.MENU_ITEM,
                        new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                                .with(ListMenuItemProperties.ORDER, 16)
                                .with(TITLE, "Search Google")
                                .build()));
        items.add(new ListItem(ListItemType.DIVIDER, new PropertyModel(new PropertyKey[] {})));
        items.add(
                new ListItem(
                        ListItemType.MENU_ITEM,
                        new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                                .with(ListMenuItemProperties.ORDER, 262144) // CATEGORY_ALTERNATIVE
                                .with(TITLE, "Alternative item")
                                .build()));

        PropertyModel printModel =
                new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                        .with(ListMenuItemProperties.ORDER, 100)
                        .with(TITLE, "Print")
                        .build();
        SelectionPopupControllerImpl.intersperseMenuItems(
                items, List.of(new ListItem(ListItemType.MENU_ITEM, printModel)));

        // Print (100) joins the group preceding the divider that heads the 262144 group.
        assertEquals(4, items.size());
        assertEquals("Print", items.get(1).model.get(TITLE));
        assertEquals(ListItemType.DIVIDER, items.get(2).type);
    }

    @Test
    @Feature("ExtensionContextMenuItems")
    public void testIntersperseMenuItems_orderZeroAndNegative() {
        ModelList items = new ModelList();
        items.add(
                new ListItem(
                        ListItemType.MENU_ITEM,
                        new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                                .with(ListMenuItemProperties.ORDER, 16)
                                .with(TITLE, "Search Google")
                                .build()));

        PropertyModel topModel =
                new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                        .with(ListMenuItemProperties.ORDER, 0)
                        .with(TITLE, "Top Item")
                        .build();
        PropertyModel defaultModel =
                new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                        .with(ListMenuItemProperties.ORDER, -1)
                        .with(TITLE, "Default Item")
                        .build();
        SelectionPopupControllerImpl.intersperseMenuItems(
                items,
                List.of(
                        new ListItem(ListItemType.MENU_ITEM, topModel),
                        new ListItem(ListItemType.MENU_ITEM, defaultModel)));

        assertEquals(3, items.size());
        assertEquals("Top Item", items.get(0).model.get(TITLE));
        assertEquals("Search Google", items.get(1).model.get(TITLE));
        assertEquals("Default Item", items.get(2).model.get(TITLE));
    }

    @Test
    @Feature("ExtensionContextMenuItems")
    public void testIntersperseMenuItems_extensionAndInspectOrder() {
        ModelList items = new ModelList();
        items.add(
                new ListItem(
                        ListItemType.MENU_ITEM,
                        new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                                .with(ListMenuItemProperties.ORDER, 262144)
                                .with(TITLE, "Ask Gemini")
                                .build()));
        items.add(
                new ListItem(
                        ListItemType.MENU_ITEM,
                        new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                                .with(ListMenuItemProperties.ORDER, 1000000)
                                .with(TITLE, "Inspect")
                                .build()));

        PropertyModel extModel =
                new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                        .with(ListMenuItemProperties.ORDER, 300000)
                        .with(TITLE, "Extension")
                        .build();
        SelectionPopupControllerImpl.intersperseMenuItems(
                items, List.of(new ListItem(ListItemType.MENU_ITEM, extModel)));

        assertEquals(3, items.size());
        assertEquals("Ask Gemini", items.get(0).model.get(TITLE));
        assertEquals("Extension", items.get(1).model.get(TITLE));
        assertEquals("Inspect", items.get(2).model.get(TITLE));
    }

    @Test
    @Feature("ExtensionContextMenuItems")
    public void testIntersperseMenuItems_sanitizesConsecutiveAndEdgeDividers() {
        ModelList items = new ModelList();
        // Leading divider.
        items.add(new ListItem(ListItemType.DIVIDER, new PropertyModel(new PropertyKey[] {})));
        items.add(
                new ListItem(
                        ListItemType.MENU_ITEM,
                        new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                                .with(ListMenuItemProperties.ORDER, 100)
                                .with(TITLE, "Item 1")
                                .build()));

        // Duplicate dividers.
        items.add(new ListItem(ListItemType.DIVIDER, new PropertyModel(new PropertyKey[] {})));
        items.add(new ListItem(ListItemType.DIVIDER, new PropertyModel(new PropertyKey[] {})));

        List<ListItem> extraItems = new ArrayList<>();
        extraItems.add(
                new ListItem(
                        ListItemType.MENU_ITEM,
                        new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                                .with(ListMenuItemProperties.ORDER, 300000)
                                .with(TITLE, "Item 2")
                                .build()));
        // Trailing divider.
        extraItems.add(
                new ListItem(
                        ListItemType.DIVIDER,
                        new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                                .with(ListMenuItemProperties.ORDER, 400000)
                                .build()));

        SelectionPopupControllerImpl.intersperseMenuItems(items, extraItems);

        // Leading, duplicate, and trailing dividers are stripped.
        assertEquals(3, items.size());
        assertEquals("Item 1", items.get(0).model.get(TITLE));
        assertEquals(ListItemType.DIVIDER, items.get(1).type);
        assertEquals("Item 2", items.get(2).model.get(TITLE));
    }

    @Test
    @Feature({"TextInput", "SmartSelection"})
    public void testOnClassifiedAndOnClassifiedLateIgnoreDestroyedWebContents() {
        TestSelectionClient client = new SelectionClientOnlyReturnTrue();
        mController.setSelectionClient(client);

        showSelectionMenu(
                mController,
                AMPHITHEATRE,
                /* selectionStartOffset= */ 5,
                MenuSourceType.LONG_PRESS);
        assertTrue(mController.hasSelection());

        when(mWebContents.isDestroyed()).thenReturn(true);

        SelectionClient.Result result = resultForAmphitheatre();
        result.text = AMPHITHEATRE_FULL;
        result.start = 0;
        result.end = AMPHITHEATRE_FULL.length();

        mController.getResultCallback().onClassified(result);
        assertNull(mController.getClassificationResult());

        mController.getResultCallback().onClassifiedLate(result);
        assertNull(mController.getClassificationResult());
        assertNull(mController.getSelectionMenuCachedResultForTesting());
    }

    @Test
    @Feature({"TextInput", "SmartSelection"})
    public void testForwardTextSelectionToSystemUi_withSurroundingTextAndDestroy() {
        AconfigFlaggedApiDelegate delegate = Mockito.mock(AconfigFlaggedApiDelegate.class);
        when(delegate.isForwardTextSelectionToSystemUiEnabled()).thenReturn(true);
        AconfigFlaggedApiDelegate.setInstanceForTesting(delegate);

        SelectionClient.Result result = new SelectionClient.Result();
        result.text = AMPHITHEATRE_FULL;
        result.start = 5;
        result.end = 17;

        TestSelectionClient client = new TestSelectionClient();
        client.setResult(result);
        client.setResultCallback(mController.getResultCallback());
        mController.setSelectionClient(client);

        mView.mActionModeForStart = mActionMode;
        showSelectionMenu(
                mController,
                AMPHITHEATRE,
                /* selectionStartOffset= */ 5,
                MenuSourceType.LONG_PRESS);

        mController.onPrepareActionMode(mActionMode, new RoboMenu());
        Mockito.verify(delegate, times(1))
                .setTextSelection(
                        eq(mActionMode),
                        eq(AMPHITHEATRE_FULL),
                        eq(5),
                        eq(17),
                        any(LocaleList.class));

        mController.onDestroyActionMode();
        Mockito.verify(delegate, times(1)).clearTextSelection(eq(mActionMode));
    }

    @Test
    @Feature({"TextInput", "SmartSelection"})
    public void testForwardTextSelectionToSystemUi_fallbackToSelectedText() {
        AconfigFlaggedApiDelegate delegate = Mockito.mock(AconfigFlaggedApiDelegate.class);
        when(delegate.isForwardTextSelectionToSystemUiEnabled()).thenReturn(true);
        AconfigFlaggedApiDelegate.setInstanceForTesting(delegate);

        mView.mActionModeForStart = mActionMode;
        showSelectionMenu(
                mController,
                AMPHITHEATRE,
                /* selectionStartOffset= */ 5,
                MenuSourceType.LONG_PRESS);

        mController.onPrepareActionMode(mActionMode, new RoboMenu());
        Mockito.verify(delegate, times(1))
                .setTextSelection(
                        eq(mActionMode),
                        eq(AMPHITHEATRE),
                        eq(0),
                        eq(AMPHITHEATRE.length()),
                        any(LocaleList.class));
    }

    @Test
    @Feature({"TextInput", "SmartSelection"})
    public void
            testForwardTextSelectionToSystemUi_skippedForPasswordIncognitoAndCustomClassifier() {
        AconfigFlaggedApiDelegate delegate = Mockito.mock(AconfigFlaggedApiDelegate.class);
        when(delegate.isForwardTextSelectionToSystemUiEnabled()).thenReturn(true);
        AconfigFlaggedApiDelegate.setInstanceForTesting(delegate);

        mView.mActionModeForStart = mActionMode;

        // 1. Password selection should not forward text selection.
        mController.showSelectionMenu(
                0,
                0,
                0,
                0,
                0,
                0,
                0,
                /* isEditable= */ true,
                /* isPasswordType= */ true,
                AMPHITHEATRE,
                /* selectionStartOffset= */ 0,
                /* canSelectAll= */ true,
                /* canRichlyEdit= */ true,
                /* shouldSuggest= */ true,
                MenuSourceType.LONG_PRESS,
                mRenderFrameHost,
                mMenuModelBridge);
        mController.onPrepareActionMode(mActionMode, new RoboMenu());
        Mockito.verify(delegate, never()).setTextSelection(any(), any(), anyInt(), anyInt(), any());

        // 2. Incognito should not forward text selection.
        when(mWebContents.isIncognito()).thenReturn(true);
        showSelectionMenu(
                mController,
                AMPHITHEATRE,
                /* selectionStartOffset= */ 5,
                MenuSourceType.LONG_PRESS);
        mController.onPrepareActionMode(mActionMode, new RoboMenu());
        Mockito.verify(delegate, never()).setTextSelection(any(), any(), anyInt(), anyInt(), any());
        when(mWebContents.isIncognito()).thenReturn(false);

        // 3. Custom TextClassifier should not forward text selection.
        TestSelectionClient customClient =
                new TestSelectionClient() {
                    @Override
                    public TextClassifier getCustomTextClassifier() {
                        return Mockito.mock(TextClassifier.class);
                    }
                };
        customClient.setResult(new SelectionClient.Result());
        customClient.setResultCallback(mController.getResultCallback());
        mController.setSelectionClient(customClient);
        showSelectionMenu(
                mController,
                AMPHITHEATRE,
                /* selectionStartOffset= */ 5,
                MenuSourceType.LONG_PRESS);
        mController.onPrepareActionMode(mActionMode, new RoboMenu());
        Mockito.verify(delegate, never()).setTextSelection(any(), any(), anyInt(), anyInt(), any());
        mController.onDestroyActionMode();
        Mockito.verify(delegate, never()).clearTextSelection(any());
    }

    @Test
    @Feature({"TextInput", "SmartSelection"})
    public void testForwardTextSelectionToSystemUi_clearsOnDestroyAfterMenuStateChanges() {
        AconfigFlaggedApiDelegate delegate = Mockito.mock(AconfigFlaggedApiDelegate.class);
        when(delegate.isForwardTextSelectionToSystemUiEnabled()).thenReturn(true);
        AconfigFlaggedApiDelegate.setInstanceForTesting(delegate);

        mView.mActionModeForStart = mActionMode;
        showSelectionMenu(
                mController,
                AMPHITHEATRE,
                /* selectionStartOffset= */ 5,
                MenuSourceType.LONG_PRESS);
        mController.onPrepareActionMode(mActionMode, new RoboMenu());
        Mockito.verify(delegate, times(1))
                .setTextSelection(
                        eq(mActionMode),
                        eq(AMPHITHEATRE),
                        eq(0),
                        eq(AMPHITHEATRE.length()),
                        any(LocaleList.class));

        // Even if a custom TextClassifier is installed afterward (so
        // shouldForwardTextSelectionToSystemUi() now returns false), destroying the ActionMode
        // must still clear the previously forwarded text selection exactly once.
        TestSelectionClient customClient =
                new TestSelectionClient() {
                    @Override
                    public TextClassifier getCustomTextClassifier() {
                        return Mockito.mock(TextClassifier.class);
                    }
                };
        mController.setSelectionClient(customClient);

        mController.onDestroyActionMode();
        mController.onDestroyActionMode();
        Mockito.verify(delegate, times(1)).clearTextSelection(eq(mActionMode));
    }

    private void populateMenuWithTextProcessingItems(Menu menu) {
        if (!mController.isSelectActionModeAllowed(MENU_ITEM_PROCESS_TEXT)) {
            return;
        }

        PendingSelectionMenu pendingMenu =
                new PendingSelectionMenu(
                        mContext,
                        MenuType.FLOATING,
                        false,
                        false,
                        "test",
                        mController.getSelectionActionMenuDelegate());
        SelectActionMenuHelper.addTextProcessingItems(pendingMenu, mContext, true);
        pendingMenu.getMenuAsActionMode(menu);
    }
}
