// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.base;

import static android.view.WindowInsets.Type.systemGestures;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyFloat;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import android.content.ClipData;
import android.content.ClipDescription;
import android.content.Context;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.ProviderInfo;
import android.graphics.Insets;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.PersistableBundle;
import android.os.Process;
import android.view.DragEvent;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.MotionEvent.PointerCoords;
import android.view.Surface;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.WindowInsets;
import android.widget.FrameLayout;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowContentResolver;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.ui.base.EventForwarder.TouchSequenceObserver;
import org.chromium.ui.dragdrop.DropDataAndroid;
import org.chromium.ui.dragdrop.DropDataContentProvider;
import org.chromium.ui.dragdrop.DropDataProviderImpl;
import org.chromium.ui.util.MotionEventUtils;

import java.io.IOException;
import java.util.concurrent.atomic.AtomicInteger;

/** Tests logic in the {@link EventForwarder} class. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(UiAndroidFeatures.HAS_CONTENT_URI)
public class EventForwarderTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock EventForwarder.Natives mNativeMock;
    @Mock TouchSequenceObserver mTouchSequenceObserver;
    @Mock WindowInsets mWindowInsets;

    private final FrameLayout mDecorView = new FrameLayout(ContextUtils.getApplicationContext());
    private final View mView =
            new View(ContextUtils.getApplicationContext()) {
                // Robolectric does not provide a way to set the root window insets.
                @Override
                public WindowInsets getRootWindowInsets() {
                    return mWindowInsets;
                }
            };

    private static final long NATIVE_EVENT_FORWARDER_ID = 1;

    /** A URI of a provider of this app other than its DropDataProvider. */
    private static final String FILE_PROVIDER_URI =
            "content://"
                    + ContextUtils.getApplicationContext().getPackageName()
                    + ".FileProvider/images/image.jpg";

    private final int mScaledTouchSlop =
            ViewConfiguration.get(ContextUtils.getApplicationContext()).getScaledTouchSlop();

    @Before
    public void setUp() {
        EventForwarderJni.setInstanceForTesting(mNativeMock);
        mDecorView.addView(mView);
    }

    @Test
    public void testSendTrackpadClicksAsMouseEventToNative() {
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, true, false, mScaledTouchSlop);

        // Left click
        MotionEvent leftClickEvent = MotionEventTestUtils.getTrackpadLeftClickEvent();
        eventForwarder.onTouchEvent(leftClickEvent);
        verifyNativeMouseEventSent(NATIVE_EVENT_FORWARDER_ID, leftClickEvent, eventForwarder, 1);

        // Right click
        MotionEvent rightClickEvent = MotionEventTestUtils.getTrackRightClickEvent();
        eventForwarder.onTouchEvent(rightClickEvent);
        verifyNativeMouseEventSent(NATIVE_EVENT_FORWARDER_ID, rightClickEvent, eventForwarder, 1);
        eventForwarder.destroy();
    }

    @Test
    public void testSendTrackpadClickReleaseAsMouseEventToNative() {
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, true, false, mScaledTouchSlop);

        // Left click
        MotionEvent leftClickReleaseEvent =
                MotionEventTestUtils.getTrackpadEvent(
                        MotionEvent.ACTION_BUTTON_RELEASE, MotionEvent.BUTTON_PRIMARY);
        eventForwarder.onTouchEvent(leftClickReleaseEvent);
        verifyNativeMouseEventSent(
                NATIVE_EVENT_FORWARDER_ID, leftClickReleaseEvent, eventForwarder, 1);

        // Right click
        MotionEvent rightClickReleaseEvent =
                MotionEventTestUtils.getTrackpadEvent(
                        MotionEvent.ACTION_BUTTON_RELEASE, MotionEvent.BUTTON_SECONDARY);
        eventForwarder.onTouchEvent(rightClickReleaseEvent);
        verifyNativeMouseEventSent(
                NATIVE_EVENT_FORWARDER_ID, rightClickReleaseEvent, eventForwarder, 1);
        eventForwarder.destroy();
    }

    @Test
    public void testSendTrackpadClickAndDragAsMouseEventToNative() {
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, true, false, mScaledTouchSlop);
        MotionEvent clickAndDragEvent =
                MotionEventTestUtils.getTrackpadEvent(
                        MotionEvent.ACTION_MOVE, MotionEvent.BUTTON_PRIMARY);
        eventForwarder.onTouchEvent(clickAndDragEvent);
        verifyNativeMouseEventSent(NATIVE_EVENT_FORWARDER_ID, clickAndDragEvent, eventForwarder, 1);
        eventForwarder.destroy();
    }

    @Test
    public void testSendTrackpadHoverAsMouseEventToNative() {
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, true, false, mScaledTouchSlop);
        MotionEvent hoverEvent =
                MotionEventTestUtils.getTrackpadEvent(MotionEvent.ACTION_HOVER_MOVE, 0);
        eventForwarder.onHoverEvent(hoverEvent);
        verifyNativeMouseEventSent(NATIVE_EVENT_FORWARDER_ID, hoverEvent, eventForwarder, 1);
        eventForwarder.destroy();
    }

    @Test
    public void testMotionEventWithHistory_unbufferedInput() {
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, false, false, mScaledTouchSlop);
        final long downTime = 100;
        final long eventTime = 200;
        final long latestEventTime = 400;
        MotionEvent dragEvent =
                MotionEvent.obtain(
                        downTime,
                        eventTime,
                        MotionEvent.ACTION_MOVE,
                        /* x= */ 14,
                        /* y= */ 21,
                        /* metaState= */ 0);
        var pointerCoords = new PointerCoords();
        pointerCoords.x = 16;
        pointerCoords.y = 23;
        PointerCoords[] newMovements = {pointerCoords};
        dragEvent.addBatch(latestEventTime, newMovements, /* metaState= */ 0);
        eventForwarder.onTouchEvent(dragEvent);

        // Check that the timestamp is forwarded from the first event in the batch (dragEvent) while
        // coordinates are forwarded from the last (pointerCoords).
        verify(mNativeMock, times(1))
                .onTouchEvent(
                        EventForwarderTest.NATIVE_EVENT_FORWARDER_ID,
                        dragEvent,
                        /* oldestEventTimeNs= */ eventTime * 1_000_000,
                        /* latestEventTimeNs= */ latestEventTime * 1_000_000,
                        /* action= */ dragEvent.getActionMasked(),
                        /* touchMajor0= */ 0.0f,
                        /* touchMajor1= */ 0.0f,
                        /* touchMinor0= */ 0.0f,
                        /* touchMinor1= */ 0.0f,
                        /* gestureClassification= */ 0,
                        /* isTouchHandleEvent= */ false,
                        /* isLatestEventTimeResampled= */ false);
        eventForwarder.destroy();
    }

    @Test
    // TODO(https://crbug.com/417198082): Support Android 35+.
    @Config(sdk = Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    public void testMotionEventWithHistory_bufferedInput() {
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, false, true, mScaledTouchSlop);
        final long downTime = 100;
        final long eventTime = 200;
        final long latestEventTime = 400;
        MotionEvent dragEvent =
                MotionEvent.obtain(
                        downTime,
                        eventTime,
                        MotionEvent.ACTION_MOVE,
                        /* x= */ 14,
                        /* y= */ 21,
                        /* metaState= */ 0);
        var pointerCoords = new PointerCoords();
        pointerCoords.x = 16;
        pointerCoords.y = 23;
        PointerCoords[] newMovements = {pointerCoords};
        dragEvent.addBatch(latestEventTime, newMovements, /* metaState= */ 0);
        eventForwarder.onTouchEvent(dragEvent);

        // Check that both the timestamp and coordinates are forwarded from the last event in the
        // batch (pointerCoords).
        verify(mNativeMock, times(1))
                .onTouchEvent(
                        EventForwarderTest.NATIVE_EVENT_FORWARDER_ID,
                        dragEvent,
                        /* oldestEventTimeNs= */ latestEventTime * 1_000_000,
                        /* latestEventTimeNs= */ latestEventTime * 1_000_000,
                        /* action= */ dragEvent.getActionMasked(),
                        /* touchMajor0= */ 0.0f,
                        /* touchMajor1= */ 0.0f,
                        /* touchMinor0= */ 0.0f,
                        /* touchMinor1= */ 0.0f,
                        /* gestureClassification= */ 0,
                        /* isTouchHandleEvent= */ false,
                        /* isLatestEventTimeResampled= */ true);
        eventForwarder.destroy();
    }

    @Test
    public void testSendTrackEventAsTouchEventWhenButtonIsNotClicked() {
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, true, false, mScaledTouchSlop);
        MotionEvent trackpadTouchDownEventNoClick =
                MotionEventTestUtils.getTrackpadTouchDownEventNoClick();
        eventForwarder.onTouchEvent(trackpadTouchDownEventNoClick);
        verify(mNativeMock, times(1))
                .onTouchEvent(
                        anyLong(),
                        any(MotionEvent.class),
                        /* oldestEventTimeNs= */ anyLong(),
                        /* latestEventTimeNs= */ anyLong(),
                        /* action= */ anyInt(),
                        /* touchMajor0= */ anyFloat(),
                        /* touchMajor1= */ anyFloat(),
                        /* touchMinor0= */ anyFloat(),
                        /* touchMinor1= */ anyFloat(),
                        /* gestureClassification= */ anyInt(),
                        /* isTouchHandleEvent= */ anyBoolean(),
                        /* isLatestEventTimeResampled= */ anyBoolean());
        verify(mNativeMock, never())
                .onMouseEvent(
                        anyLong(), any(MotionEvent.class), anyLong(), anyInt(), anyInt(), anyInt(),
                        anyBoolean());
        eventForwarder.destroy();
    }

    @Test
    public void testNotSendTrackpadClickAsMouseEventWhenFeatureDisabled() {
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, false, false, mScaledTouchSlop);
        MotionEvent trackpadClickDownEvent = MotionEventTestUtils.getTrackpadLeftClickEvent();
        eventForwarder.onTouchEvent(trackpadClickDownEvent);
        verify(mNativeMock, never())
                .onMouseEvent(
                        anyLong(), any(MotionEvent.class), anyLong(), anyInt(), anyInt(), anyInt(),
                        anyBoolean());
        eventForwarder.destroy();
    }

    @Test
    @EnableFeatures(UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_FILES)
    public void testDragDropEvent() throws IOException {
        // Text.
        validateDragDropEvent(
                new String[] {"text/plain"},
                new ClipData.Item[] {new ClipData.Item("text content")},
                /* uriPermissionsGranted= */ true,
                /* expectedFilenames= */ new String[][] {},
                /* expectedText= */ "text content",
                /* expectedHtml= */ null,
                /* expectedUrl= */ null);

        // Html.
        validateDragDropEvent(
                new String[] {"text/html"},
                new ClipData.Item[] {new ClipData.Item("text content", "html content")},
                /* uriPermissionsGranted= */ true,
                /* expectedFilenames= */ new String[][] {},
                /* expectedText= */ "text content",
                /* expectedHtml= */ "html content",
                /* expectedUrl= */ null);

        // Url.
        validateDragDropEvent(
                new String[] {"text/x-moz-url"},
                new ClipData.Item[] {new ClipData.Item("url content")},
                /* uriPermissionsGranted= */ true,
                /* expectedFilenames= */ new String[][] {},
                /* expectedText= */ "url content",
                /* expectedHtml= */ null,
                /* expectedUrl= */ "url content");

        // Files.
        validateDragDropEvent(
                new String[] {"image/jpeg", "text/plain"},
                new ClipData.Item[] {
                    new ClipData.Item(Uri.parse("content://com.pkg/foo/image.jpg")),
                    new ClipData.Item(Uri.parse("content://com.pkg/foo/hello.txt"))
                },
                /* uriPermissionsGranted= */ true,
                /* expectedFilenames= */ new String[][] {
                    {"content://com.pkg/foo/image.jpg", ""}, {"content://com.pkg/foo/hello.txt", ""}
                },
                /* expectedText= */ null,
                /* expectedHtml= */ null,
                /* expectedUrl= */ null);

        // Non content-URIs disallowed.
        validateDragDropEvent(
                new String[] {"text/plain"},
                new ClipData.Item[] {new ClipData.Item(Uri.parse("/foo/image.jpg"))},
                /* uriPermissionsGranted= */ true,
                /* expectedFilenames= */ new String[][] {},
                /* expectedText= */ null,
                /* expectedHtml= */ null,
                /* expectedUrl= */ null);
        validateDragDropEvent(
                new String[] {"text/plain"},
                new ClipData.Item[] {new ClipData.Item(Uri.parse("file:///foo/image.jpg"))},
                /* uriPermissionsGranted= */ true,
                /* expectedFilenames= */ new String[][] {},
                /* expectedText= */ null,
                /* expectedHtml= */ null,
                /* expectedUrl= */ null);
        validateDragDropEvent(
                new String[] {"text/plain"},
                new ClipData.Item[] {new ClipData.Item(Uri.parse("CONtent:///foo/image.jpg"))},
                /* uriPermissionsGranted= */ true,
                /* expectedFilenames= */ new String[][] {},
                /* expectedText= */ null,
                /* expectedHtml= */ null,
                /* expectedUrl= */ null);
    }

    @Test
    @EnableFeatures({
        UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_FILES,
        UiAndroidFeatures.DRAG_DROP_REQUIRES_URI_PERMISSIONS
    })
    public void testDragDropEvent_contentUrisRequirePermissions() {
        // Content URIs are ignored if the drop did not grant permissions.
        validateDragDropEvent(
                new String[] {"image/jpeg"},
                new ClipData.Item[] {new ClipData.Item(Uri.parse("content://com.pkg/foo/a.jpg"))},
                /* uriPermissionsGranted= */ false,
                /* expectedFilenames= */ new String[][] {},
                /* expectedText= */ null,
                /* expectedHtml= */ null,
                /* expectedUrl= */ null);

        // Content URIs are used if the drop granted permissions.
        validateDragDropEvent(
                new String[] {"image/jpeg"},
                new ClipData.Item[] {new ClipData.Item(Uri.parse("content://com.pkg/foo/a.jpg"))},
                /* uriPermissionsGranted= */ true,
                /* expectedFilenames= */ new String[][] {{"content://com.pkg/foo/a.jpg", ""}},
                /* expectedText= */ null,
                /* expectedHtml= */ null,
                /* expectedUrl= */ null);
    }

    /** Forwards a drop of {@code uri} and returns the filenames passed to native. */
    private String[][] dropAndGetFilenames(EventForwarder eventForwarder, String uri) {
        String[] mimeTypes = new String[] {"image/jpeg"};
        DragEvent event = mock(DragEvent.class);
        doReturn(DragEvent.ACTION_DROP).when(event).getAction();
        doReturn(new ClipData("label", mimeTypes, new ClipData.Item(Uri.parse(uri))))
                .when(event)
                .getClipData();
        doReturn(new ClipDescription("label", mimeTypes)).when(event).getClipDescription();
        eventForwarder.onDragEvent(event, mView);

        ArgumentCaptor<String[][]> filenames = ArgumentCaptor.forClass(String[][].class);
        verify(mNativeMock)
                .onDragEvent(
                        eq(NATIVE_EVENT_FORWARDER_ID),
                        eq(DragEvent.ACTION_DROP),
                        anyFloat(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat(),
                        any(),
                        anyBoolean(),
                        filenames.capture(),
                        any(),
                        any(),
                        any(),
                        any(),
                        any(),
                        any(),
                        any(),
                        any(),
                        any());
        clearInvocations(mNativeMock);
        return filenames.getValue();
    }

    @Test
    @EnableFeatures({
        UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_FILES,
        UiAndroidFeatures.DRAG_DROP_REQUIRES_URI_PERMISSIONS
    })
    public void testDragDropEvent_contentUriPermissionsOnlyApplyToNextDrop() {
        String uri = "content://com.pkg/foo/a.jpg";
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, false, false, mScaledTouchSlop);
        try {
            // The first drop granted permissions, so its content URI is used.
            eventForwarder.setDropUriPermissionsGranted(true);
            assertArrayEquals(new String[][] {{uri, ""}}, dropAndGetFilenames(eventForwarder, uri));

            // The next drop did not set permissions, so its content URI is ignored.
            assertArrayEquals(new String[][] {}, dropAndGetFilenames(eventForwarder, uri));
        } finally {
            eventForwarder.destroy();
        }
    }

    @Test
    @EnableFeatures(UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_FILES)
    @DisableFeatures(UiAndroidFeatures.DRAG_DROP_REQUIRES_URI_PERMISSIONS)
    public void testDragDropEvent_contentUrisWithoutPermissions_featureDisabled() {
        validateDragDropEvent(
                new String[] {"image/jpeg"},
                new ClipData.Item[] {new ClipData.Item(Uri.parse("content://com.pkg/foo/a.jpg"))},
                /* uriPermissionsGranted= */ false,
                /* expectedFilenames= */ new String[][] {{"content://com.pkg/foo/a.jpg", ""}},
                /* expectedText= */ null,
                /* expectedHtml= */ null,
                /* expectedUrl= */ null);
    }

    @Test
    public void testCapturedPointerTrackpadMoveEvent() {
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, true, false, mScaledTouchSlop);

        MotionEvent moveEvent = MotionEventTestUtils.getCapturedTrackpadMoveEvent(14, 21);

        eventForwarder.onCapturedPointerEvent(moveEvent, Surface.ROTATION_0);
        verify(mNativeMock, never())
                .onMouseEvent(
                        anyLong(), any(MotionEvent.class), anyLong(), anyInt(), anyInt(), anyInt(),
                        anyBoolean());
        eventForwarder.destroy();
    }

    @Test
    public void testCapturedPointerTrackpadMoveEventAfterDown() {
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, true, false, mScaledTouchSlop);
        final long downTime = 100;
        final long eventTime = 200;
        MotionEvent downEvent =
                MotionEvent.obtain(
                        downTime,
                        eventTime,
                        MotionEvent.ACTION_DOWN,
                        /* x= */ 14,
                        /* y= */ 21,
                        /* metaState= */ 0);
        downEvent.setSource(InputDevice.SOURCE_TOUCHPAD);
        eventForwarder.onCapturedPointerEvent(downEvent, Surface.ROTATION_0);

        MotionEvent moveEvent = MotionEventTestUtils.getCapturedTrackpadMoveEvent(16, 23);
        eventForwarder.onCapturedPointerEvent(moveEvent, Surface.ROTATION_0);

        MotionEvent.PointerCoords expectedCoords = new MotionEvent.PointerCoords();
        expectedCoords.x = moveEvent.getX() - downEvent.getX();
        expectedCoords.y = moveEvent.getY() - downEvent.getY();

        MotionEvent expectedEvent =
                MotionEvent.obtain(
                        /* downTime= */ moveEvent.getDownTime(),
                        /* eventTime= */ moveEvent.getEventTime(),
                        /* action= */ moveEvent.getAction(),
                        /* pointerCount= */ moveEvent.getPointerCount(),
                        /* pointerProperties= */ MotionEventTestUtils.getToolTypeFingerProperties(
                                moveEvent.getPointerCount()),
                        /* pointerCoords= */ new MotionEvent.PointerCoords[] {expectedCoords},
                        /* metaState= */ moveEvent.getMetaState(),
                        /* buttonState= */ moveEvent.getButtonState(),
                        /* xPrecision= */ 0,
                        /* yPrecision= */ 0,
                        /* deviceId= */ 0,
                        /* edgeFlags= */ 0,
                        /* source= */ InputDevice.SOURCE_MOUSE,
                        /* flags= */ 0);

        ArgumentCaptor<MotionEvent> captor = ArgumentCaptor.forClass(MotionEvent.class);
        verify(mNativeMock, times(1))
                .onMouseEvent(
                        eq(NATIVE_EVENT_FORWARDER_ID),
                        captor.capture(),
                        eq(MotionEventUtils.getEventTimeNanos(expectedEvent)),
                        eq(expectedEvent.getActionMasked()),
                        eq(EventForwarder.getMouseEventActionButton(expectedEvent)),
                        eq(MotionEvent.TOOL_TYPE_MOUSE),
                        eq(false));
        MotionEventTestUtils.assertEquals(captor.getValue(), expectedEvent);
        eventForwarder.destroy();
    }

    @Test
    public void testCapturedPointerTrackpadRightClickEvent() {
        testCapturedPointerTrackpadMultiTouchClickEvent(2, MotionEvent.BUTTON_SECONDARY);
    }

    @Test
    public void testCapturedPointerTrackpadMiddleClickEvent() {
        testCapturedPointerTrackpadMultiTouchClickEvent(3, MotionEvent.BUTTON_TERTIARY);
    }

    @Test
    public void testCapturedPointerMouseReleasePreservesActionButton() {
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, true, false, mScaledTouchSlop);
        MotionEvent.PointerProperties properties = new MotionEvent.PointerProperties();
        properties.id = 0;
        properties.toolType = MotionEvent.TOOL_TYPE_MOUSE;
        MotionEvent.PointerCoords coords = new MotionEvent.PointerCoords();
        MotionEvent event =
                spy(
                        MotionEvent.obtain(
                                /* downTime= */ 0,
                                /* eventTime= */ 0,
                                MotionEvent.ACTION_BUTTON_RELEASE,
                                /* pointerCount= */ 1,
                                new MotionEvent.PointerProperties[] {properties},
                                new MotionEvent.PointerCoords[] {coords},
                                /* metaState= */ 0,
                                /* buttonState= */ MotionEvent.BUTTON_SECONDARY,
                                /* xPrecision= */ 1f,
                                /* yPrecision= */ 1f,
                                /* deviceId= */ 1,
                                /* edgeFlags= */ 0,
                                InputDevice.SOURCE_MOUSE_RELATIVE,
                                /* flags= */ 0));
        doReturn(MotionEvent.BUTTON_SECONDARY).when(event).getActionButton();
        long eventTimeNanos = MotionEventUtils.getEventTimeNanos(event);

        eventForwarder.onCapturedPointerEvent(event, Surface.ROTATION_0);

        ArgumentCaptor<MotionEvent> captor = ArgumentCaptor.forClass(MotionEvent.class);
        verify(mNativeMock)
                .onMouseEvent(
                        eq(NATIVE_EVENT_FORWARDER_ID),
                        captor.capture(),
                        eq(eventTimeNanos),
                        eq(MotionEvent.ACTION_BUTTON_RELEASE),
                        eq(MotionEvent.BUTTON_SECONDARY),
                        eq(MotionEvent.TOOL_TYPE_MOUSE),
                        eq(true));
        Assert.assertEquals(0, captor.getValue().getButtonState());
        eventForwarder.destroy();
    }

    @Test
    public void testCapturedPointerRelativeTrackpadReleaseUsesButtonStateFallback() {
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, true, false, mScaledTouchSlop);
        MotionEvent.PointerProperties properties = new MotionEvent.PointerProperties();
        properties.id = 0;
        properties.toolType = MotionEvent.TOOL_TYPE_FINGER;
        MotionEvent.PointerCoords coords = new MotionEvent.PointerCoords();
        MotionEvent event =
                spy(
                        MotionEvent.obtain(
                                /* downTime= */ 0,
                                /* eventTime= */ 0,
                                MotionEvent.ACTION_BUTTON_RELEASE,
                                /* pointerCount= */ 1,
                                new MotionEvent.PointerProperties[] {properties},
                                new MotionEvent.PointerCoords[] {coords},
                                /* metaState= */ 0,
                                /* buttonState= */ MotionEvent.BUTTON_SECONDARY,
                                /* xPrecision= */ 1f,
                                /* yPrecision= */ 1f,
                                /* deviceId= */ 1,
                                /* edgeFlags= */ 0,
                                InputDevice.SOURCE_MOUSE_RELATIVE,
                                /* flags= */ 0));
        // Captured trackpads may report BUTTON_PRIMARY as actionButton even for a two-finger
        // secondary click. The buttonState fallback must remain authoritative for this path.
        doReturn(MotionEvent.BUTTON_PRIMARY).when(event).getActionButton();
        long eventTimeNanos = MotionEventUtils.getEventTimeNanos(event);

        eventForwarder.onCapturedPointerEvent(event, Surface.ROTATION_0);

        ArgumentCaptor<MotionEvent> captor = ArgumentCaptor.forClass(MotionEvent.class);
        verify(mNativeMock)
                .onMouseEvent(
                        eq(NATIVE_EVENT_FORWARDER_ID),
                        captor.capture(),
                        eq(eventTimeNanos),
                        eq(MotionEvent.ACTION_BUTTON_RELEASE),
                        eq(0),
                        eq(MotionEvent.TOOL_TYPE_FINGER),
                        eq(true));
        Assert.assertEquals(MotionEvent.BUTTON_SECONDARY, captor.getValue().getButtonState());
        eventForwarder.destroy();
    }

    private void testCapturedPointerTrackpadMultiTouchClickEvent(int pointersCnt, int buttonState) {
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, true, false, mScaledTouchSlop);

        MotionEvent moveEvent =
                MotionEvent.obtain(
                        /* downTime= */ 0,
                        /* eventTime= */ 0,
                        /* action= */ MotionEvent.ACTION_BUTTON_PRESS,
                        /* pointerCount= */ pointersCnt,
                        /* pointerProperties= */ MotionEventTestUtils.getToolTypeFingerProperties(
                                pointersCnt),
                        /* pointerCoords= */ MotionEventTestUtils.getPointerCoords(pointersCnt),
                        /* metaState= */ 0,
                        /* buttonState= */ MotionEvent.BUTTON_PRIMARY,
                        /* xPrecision= */ 0,
                        /* yPrecision= */ 0,
                        /* deviceId= */ 0,
                        /* edgeFlags= */ 0,
                        /* source= */ InputDevice.SOURCE_TOUCHPAD,
                        /* flags= */ 0);

        eventForwarder.onCapturedPointerEvent(moveEvent, Surface.ROTATION_0);

        MotionEvent.PointerCoords[] ps = new MotionEvent.PointerCoords[pointersCnt];
        for (int i = 0; i < pointersCnt; i++) {
            ps[i] = new MotionEvent.PointerCoords();
            ps[i].x = i;
            ps[i].y = i;
        }

        MotionEvent transformed =
                MotionEvent.obtain(
                        /* downTime= */ 0,
                        /* eventTime= */ 0,
                        /* action= */ MotionEvent.ACTION_BUTTON_PRESS,
                        /* pointerCount= */ pointersCnt,
                        /* pointerProperties= */ MotionEventTestUtils.getToolTypeFingerProperties(
                                pointersCnt),
                        /* pointerCoords= */ ps,
                        /* metaState= */ 0,
                        /* buttonState= */ buttonState,
                        /* xPrecision= */ 0,
                        /* yPrecision= */ 0,
                        /* deviceId= */ 0,
                        /* edgeFlags= */ 0,
                        /* source= */ InputDevice.SOURCE_MOUSE,
                        /* flags= */ 0);

        ArgumentCaptor<MotionEvent> captor = ArgumentCaptor.forClass(MotionEvent.class);
        verify(mNativeMock, times(1))
                .onMouseEvent(
                        eq(NATIVE_EVENT_FORWARDER_ID),
                        captor.capture(),
                        eq(MotionEventUtils.getEventTimeNanos(transformed)),
                        eq(transformed.getActionMasked()),
                        eq(EventForwarder.getMouseEventActionButton(transformed)),
                        eq(MotionEvent.TOOL_TYPE_MOUSE),
                        eq(false));

        MotionEventTestUtils.assertEquals(captor.getValue(), transformed);
        eventForwarder.destroy();
    }

    @Test
    public void testCapturedPointerMouseMoveEvent() {
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, true, false, mScaledTouchSlop);
        float scaleFactor = PointerLockEventHelper.MOUSE_MOVEMENT_SCALE_FACTOR;

        final long downTime = 100;
        final long eventTime = 200;
        MotionEvent moveEvent =
                MotionEvent.obtain(
                        downTime,
                        eventTime,
                        MotionEvent.ACTION_MOVE,
                        /* x= */ 1,
                        /* y= */ -1,
                        /* metaState= */ 0);
        moveEvent.setSource(InputDevice.SOURCE_MOUSE_RELATIVE);

        MotionEvent expectedEvent1 =
                MotionEvent.obtain(
                        downTime,
                        eventTime,
                        MotionEvent.ACTION_MOVE,
                        /* x= */ scaleFactor,
                        /* y= */ -scaleFactor,
                        /* metaState= */ 0);
        expectedEvent1.setSource(InputDevice.SOURCE_MOUSE);

        eventForwarder.onCapturedPointerEvent(moveEvent, Surface.ROTATION_0);

        MotionEvent expectedEvent2 =
                MotionEvent.obtain(
                        downTime,
                        eventTime,
                        MotionEvent.ACTION_MOVE,
                        /* x= */ moveEvent.getX() * 2 * scaleFactor,
                        /* y= */ moveEvent.getY() * 2 * scaleFactor,
                        /* metaState= */ 0);
        expectedEvent2.setSource(InputDevice.SOURCE_MOUSE);

        eventForwarder.onCapturedPointerEvent(moveEvent, Surface.ROTATION_0);

        ArgumentCaptor<MotionEvent> captor = ArgumentCaptor.forClass(MotionEvent.class);
        verify(mNativeMock, times(2))
                .onMouseEvent(
                        eq(NATIVE_EVENT_FORWARDER_ID),
                        captor.capture(),
                        eq(MotionEventUtils.getEventTimeNanos(moveEvent)),
                        eq(moveEvent.getActionMasked()),
                        eq(EventForwarder.getMouseEventActionButton(moveEvent)),
                        eq(moveEvent.getToolType(0)),
                        eq(true));
        MotionEventTestUtils.assertEquals(captor.getAllValues().get(0), expectedEvent1);
        MotionEventTestUtils.assertEquals(captor.getAllValues().get(1), expectedEvent2);
        eventForwarder.destroy();
    }

    @Test
    @DisableFeatures(UiAndroidFeatures.POINTER_LOCK_MOUSE_SCALING)
    public void testCapturedPointerMouseMoveEventWhenScalingDisabled() {
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, true, false, mScaledTouchSlop);
        MotionEvent moveEvent =
                MotionEvent.obtain(0, 0, MotionEvent.ACTION_MOVE, /* x= */ 1, /* y= */ 0, 0);
        moveEvent.setSource(InputDevice.SOURCE_MOUSE_RELATIVE);

        eventForwarder.onCapturedPointerEvent(moveEvent, Surface.ROTATION_0);

        verify(mNativeMock)
                .onMouseEvent(
                        eq(NATIVE_EVENT_FORWARDER_ID),
                        any(MotionEvent.class),
                        eq(MotionEventUtils.getEventTimeNanos(moveEvent)),
                        eq(MotionEvent.ACTION_MOVE),
                        anyInt(),
                        anyInt(),
                        eq(false));
        eventForwarder.destroy();
    }

    @Test
    @DisableFeatures(UiAndroidFeatures.POINTER_LOCK_MOUSE_DENSITY_COMPENSATION)
    public void testCapturedPointerMouseMoveEventWhenDensityCompensationDisabled() {
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, true, false, mScaledTouchSlop);
        float scaleFactor = PointerLockEventHelper.LEGACY_MOUSE_MOVEMENT_SCALE_FACTOR;

        final long downTime = 100;
        final long eventTime = 200;
        MotionEvent moveEvent =
                MotionEvent.obtain(
                        downTime,
                        eventTime,
                        MotionEvent.ACTION_MOVE,
                        /* x= */ 1,
                        /* y= */ -1,
                        /* metaState= */ 0);
        moveEvent.setSource(InputDevice.SOURCE_MOUSE_RELATIVE);

        MotionEvent expectedEvent =
                MotionEvent.obtain(
                        downTime,
                        eventTime,
                        MotionEvent.ACTION_MOVE,
                        /* x= */ scaleFactor,
                        /* y= */ -scaleFactor,
                        /* metaState= */ 0);
        expectedEvent.setSource(InputDevice.SOURCE_MOUSE);

        eventForwarder.onCapturedPointerEvent(moveEvent, Surface.ROTATION_0);

        ArgumentCaptor<MotionEvent> captor = ArgumentCaptor.forClass(MotionEvent.class);
        verify(mNativeMock)
                .onMouseEvent(
                        eq(NATIVE_EVENT_FORWARDER_ID),
                        captor.capture(),
                        eq(MotionEventUtils.getEventTimeNanos(moveEvent)),
                        eq(moveEvent.getActionMasked()),
                        eq(EventForwarder.getMouseEventActionButton(moveEvent)),
                        eq(moveEvent.getToolType(0)),
                        eq(false));
        MotionEventTestUtils.assertEquals(captor.getValue(), expectedEvent);
        eventForwarder.destroy();
    }

    @Test
    public void testCapturedPointerMouseScrollEvent() {
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, true, false, mScaledTouchSlop);

        final long downTime = 100;
        final long eventTime = 200;
        MotionEvent scrollEvent =
                MotionEvent.obtain(
                        downTime,
                        eventTime,
                        MotionEvent.ACTION_SCROLL,
                        /* x= */ 0,
                        /* y= */ 0,
                        /* metaState= */ 0);
        scrollEvent.setSource(InputDevice.SOURCE_MOUSE_RELATIVE);

        eventForwarder.onCapturedPointerEvent(scrollEvent, Surface.ROTATION_0);
        verify(mNativeMock, times(1))
                .onGenericMotionEvent(anyLong(), any(MotionEvent.class), anyLong(), anyLong());
        eventForwarder.destroy();
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    public void testTrackpadScrollDirection() {
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, true, false, mScaledTouchSlop);

        // Swipe RIGHT: X increases.
        long downTime = 100;
        long eventTime1 = 200;
        MotionEvent downEvent =
                spy(
                        MotionEvent.obtain(
                                downTime,
                                eventTime1,
                                MotionEvent.ACTION_DOWN,
                                /* x= */ 10,
                                /* y= */ 20,
                                /* metaState= */ 0));
        downEvent.setSource(InputDevice.SOURCE_MOUSE);
        doReturn(MotionEvent.CLASSIFICATION_TWO_FINGER_SWIPE).when(downEvent).getClassification();
        eventForwarder.onTouchEvent(downEvent);

        long eventTime2 = 300;
        MotionEvent moveEvent =
                spy(
                        MotionEvent.obtain(
                                downTime,
                                eventTime2,
                                MotionEvent.ACTION_MOVE,
                                /* x= */ 15, // DeltaX = +5
                                /* y= */ 25, // DeltaY = +5
                                /* metaState= */ 0));
        moveEvent.setSource(InputDevice.SOURCE_MOUSE);
        doReturn(MotionEvent.CLASSIFICATION_TWO_FINGER_SWIPE).when(moveEvent).getClassification();
        eventForwarder.onTouchEvent(moveEvent);

        // Verify onMouseWheelEvent is called with POSITIVE deltaX (5.0f) and POSITIVE deltaY
        // (5.0f).
        // Before the fix, it would have been -5.0f for deltaX.
        verify(mNativeMock)
                .onMouseWheelEvent(
                        eq(NATIVE_EVENT_FORWARDER_ID),
                        eq(moveEvent),
                        eq(eventTime2 * 1_000_000L),
                        eq(MotionEvent.ACTION_MOVE),
                        eq(10.0f), // startX
                        eq(20.0f), // startY
                        eq(10.0f), // startRawX
                        eq(20.0f), // startRawY
                        eq(5.0f), // deltaX (NOT negated anymore)
                        eq(5.0f)); // deltaY

        eventForwarder.destroy();
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    public void testTrackpadFlingDirection() {
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, true, false, mScaledTouchSlop);

        long downTime = 100;
        long eventTime1 = 200;
        MotionEvent downEvent =
                spy(
                        MotionEvent.obtain(
                                downTime,
                                eventTime1,
                                MotionEvent.ACTION_DOWN,
                                /* x= */ 10,
                                /* y= */ 20,
                                /* metaState= */ 0));
        downEvent.setSource(InputDevice.SOURCE_MOUSE);
        doReturn(MotionEvent.CLASSIFICATION_TWO_FINGER_SWIPE).when(downEvent).getClassification();
        eventForwarder.onTouchEvent(downEvent);

        long eventTime2 = 300;
        MotionEvent moveEvent =
                spy(
                        MotionEvent.obtain(
                                downTime,
                                eventTime2,
                                MotionEvent.ACTION_MOVE,
                                /* x= */ 20,
                                /* y= */ 20,
                                /* metaState= */ 0));
        moveEvent.setSource(InputDevice.SOURCE_MOUSE);
        doReturn(MotionEvent.CLASSIFICATION_TWO_FINGER_SWIPE).when(moveEvent).getClassification();
        eventForwarder.onTouchEvent(moveEvent);

        long eventTime3 = 400;
        MotionEvent upEvent =
                spy(
                        MotionEvent.obtain(
                                downTime,
                                eventTime3,
                                MotionEvent.ACTION_UP,
                                /* x= */ 30,
                                /* y= */ 20,
                                /* metaState= */ 0));
        upEvent.setSource(InputDevice.SOURCE_MOUSE);
        doReturn(MotionEvent.CLASSIFICATION_TWO_FINGER_SWIPE).when(upEvent).getClassification();
        eventForwarder.onTouchEvent(upEvent);

        // Fling Right (+X) -> velocityX is positive.
        // We verify that startFling is called with positive velocityX.
        ArgumentCaptor<Float> velocityXCaptor = ArgumentCaptor.forClass(Float.class);
        verify(mNativeMock)
                .startFling(
                        eq(NATIVE_EVENT_FORWARDER_ID),
                        eq(eventTime3),
                        eq(10f),
                        eq(20f),
                        eq(10f),
                        eq(20f),
                        velocityXCaptor.capture(),
                        anyFloat(),
                        eq(false),
                        eq(false),
                        eq(true),
                        eq(false));
        Assert.assertTrue(
                "VelocityX should be positive for swipe right", velocityXCaptor.getValue() > 0);

        eventForwarder.destroy();
    }

    private void verifyNativeMouseEventSent(
            long nativeEventForwarder,
            MotionEvent event,
            EventForwarder eventForwarder,
            int times) {
        verify(mNativeMock, times(times))
                .onMouseEvent(
                        nativeEventForwarder,
                        event,
                        MotionEventUtils.getEventTimeNanos(event),
                        event.getActionMasked(),
                        EventForwarder.getMouseEventActionButton(event),
                        MotionEvent.TOOL_TYPE_MOUSE,
                        false);
    }

    private void validateDragDropEvent(
            String[] mimeTypes,
            ClipData.Item[] items,
            boolean uriPermissionsGranted,
            String[][] expectedFilenames,
            String expectedText,
            String expectedHtml,
            String expectedUrl) {
        validateDragDropEvent(
                mimeTypes,
                items,
                uriPermissionsGranted,
                expectedFilenames,
                expectedText,
                expectedHtml,
                expectedUrl,
                /* allowIntraAppImageDrops= */ false,
                /* dragId= */ null,
                /* expectedImageBytes= */ null,
                /* expectedImageExtension= */ null,
                /* expectedImageFilename= */ null);
    }

    private void validateDragDropEvent(
            String[] mimeTypes,
            ClipData.Item[] items,
            boolean uriPermissionsGranted,
            String[][] expectedFilenames,
            String expectedText,
            String expectedHtml,
            String expectedUrl,
            boolean allowIntraAppImageDrops,
            String dragId,
            byte[] expectedImageBytes,
            String expectedImageExtension,
            String expectedImageFilename) {
        ClipData clipData = new ClipData("label", mimeTypes, items[0]);
        for (int i = 1; i < items.length; i++) {
            clipData.addItem(items[i]);
        }
        ClipDescription clipDescription = new ClipDescription("label", mimeTypes);
        if (dragId != null) {
            PersistableBundle extras = new PersistableBundle();
            extras.putString(DropDataAndroid.EXTRA_DRAG_ID, dragId);
            clipDescription.setExtras(extras);
        }
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, false, false, mScaledTouchSlop);
        try {
            eventForwarder.setDropUriPermissionsGranted(uriPermissionsGranted);
            eventForwarder.setAllowIntraAppImageDrops(allowIntraAppImageDrops);
            DragEvent event = mock(DragEvent.class);
            doReturn(DragEvent.ACTION_DROP).when(event).getAction();
            doReturn(14f).when(event).getX();
            doReturn(21f).when(event).getY();
            doReturn(clipData).when(event).getClipData();
            doReturn(clipDescription).when(event).getClipDescription();
            HistogramWatcher histograms =
                    HistogramWatcher.newBuilder()
                            .expectIntRecord(
                                    "Android.DragDrop.Files.Count", expectedFilenames.length)
                            .build();
            ArgumentCaptor<String[][]> filenames = ArgumentCaptor.forClass(String[][].class);
            eventForwarder.onDragEvent(event, mView);
            verify(mNativeMock, times(1))
                    .onDragEvent(
                            eq(EventForwarderTest.NATIVE_EVENT_FORWARDER_ID),
                            eq(DragEvent.ACTION_DROP),
                            eq(14.0f), // x
                            eq(21.0f), // y
                            eq(14.0f), // screenX
                            eq(21.0f), // screenY
                            eq(mimeTypes),
                            anyBoolean(), // hasFiles
                            filenames.capture(),
                            eq(expectedText),
                            eq(expectedHtml),
                            eq(expectedUrl),
                            isNull(),
                            isNull(),
                            eq(dragId),
                            eq(expectedImageBytes),
                            eq(expectedImageExtension),
                            eq(expectedImageFilename));
            assertArrayEquals(expectedFilenames, filenames.getValue());
            clearInvocations(mNativeMock);
            histograms.assertExpected();
        } finally {
            eventForwarder.destroy();
        }
    }

    /**
     * Installs this app's DropDataProvider: with the ContentResolver so that ContentResolver#call
     * reaches it, and with the PackageManager so that ContentUriUtils#isUriFromThisApp recognises
     * its URIs (and those of FILE_PROVIDER_URI) as this app's. Returns the backing implementation.
     */
    private DropDataProviderImpl installDropDataProvider() {
        Context context = ContextUtils.getApplicationContext();
        String authority = DropDataProviderImpl.FULL_AUTH_URI.getAuthority();

        DropDataProviderImpl dropDataProviderImpl = new DropDataProviderImpl();
        DropDataContentProvider provider = new DropDataContentProvider();
        ProviderInfo providerInfo = new ProviderInfo();
        providerInfo.authority = authority;
        provider.attachInfo(context, providerInfo);
        provider.setDropDataProviderImpl(dropDataProviderImpl);
        ShadowContentResolver.registerProviderInternal(authority, provider);

        PackageInfo packageInfo = new PackageInfo();
        packageInfo.packageName = context.getPackageName();
        packageInfo.applicationInfo = new ApplicationInfo();
        packageInfo.applicationInfo.packageName = packageInfo.packageName;
        packageInfo.applicationInfo.uid = Process.myUid();
        ProviderInfo fileProviderInfo = new ProviderInfo();
        fileProviderInfo.authority = Uri.parse(FILE_PROVIDER_URI).getAuthority();
        for (ProviderInfo info : new ProviderInfo[] {providerInfo, fileProviderInfo}) {
            info.packageName = packageInfo.packageName;
            info.applicationInfo = packageInfo.applicationInfo;
        }
        packageInfo.providers = new ProviderInfo[] {providerInfo, fileProviderInfo};
        Shadows.shadowOf(context.getPackageManager()).installPackage(packageInfo);
        return dropDataProviderImpl;
    }

    @Test
    public void testDragEventForwardsDragId() {
        String[] mimeTypes = new String[] {"image/jpeg"};
        ClipDescription clipDescription = new ClipDescription("label", mimeTypes);
        PersistableBundle extras = new PersistableBundle();
        extras.putString(DropDataAndroid.EXTRA_DRAG_ID, "DRAG_ID");
        clipDescription.setExtras(extras);
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, false, false, mScaledTouchSlop);
        DragEvent event = mock(DragEvent.class);
        // The drag ID is in the ClipDescription, which (unlike ClipData) is available before the
        // drop.
        doReturn(DragEvent.ACTION_DRAG_ENTERED).when(event).getAction();
        doReturn(clipDescription).when(event).getClipDescription();

        eventForwarder.onDragEvent(event, mView);

        verify(mNativeMock, times(1))
                .onDragEvent(
                        eq(EventForwarderTest.NATIVE_EVENT_FORWARDER_ID),
                        eq(DragEvent.ACTION_DRAG_ENTERED),
                        anyFloat(),
                        anyFloat(),
                        anyFloat(),
                        anyFloat(),
                        eq(mimeTypes),
                        anyBoolean(),
                        any(),
                        isNull(),
                        isNull(),
                        isNull(),
                        isNull(),
                        isNull(),
                        eq("DRAG_ID"),
                        isNull(),
                        isNull(),
                        isNull());
        eventForwarder.destroy();
    }

    @Test
    @EnableFeatures(UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_FILES)
    public void testDragDropEvent_intraAppImage() {
        DropDataProviderImpl dropDataProvider = installDropDataProvider();
        String[] mimeTypes = new String[] {"image/jpeg"};
        byte[] imageBytes = new byte[] {1, 2, 3};
        Uri liveUri = dropDataProvider.cache(imageBytes, "jpg", "image.jpg", "DRAG_ID");
        ClipData.Item[] liveUriItems = new ClipData.Item[] {new ClipData.Item(liveUri)};

        // Targets that did not opt in receive this app's DropDataProvider URI as a file, not as
        // in-memory image bytes.
        validateDragDropEvent(
                mimeTypes,
                liveUriItems,
                /* uriPermissionsGranted= */ true,
                /* expectedFilenames= */ new String[][] {{liveUri.toString(), "image.jpg"}},
                /* expectedText= */ null,
                /* expectedHtml= */ null,
                /* expectedUrl= */ null,
                /* allowIntraAppImageDrops= */ false,
                "DRAG_ID",
                /* expectedImageBytes= */ null,
                /* expectedImageExtension= */ null,
                /* expectedImageFilename= */ null);

        // An opted-in target receives the image being dragged as bytes, not as a file.
        validateDragDropEvent(
                mimeTypes,
                liveUriItems,
                /* uriPermissionsGranted= */ true,
                /* expectedFilenames= */ new String[][] {},
                /* expectedText= */ null,
                /* expectedHtml= */ null,
                /* expectedUrl= */ null,
                /* allowIntraAppImageDrops= */ true,
                "DRAG_ID",
                imageBytes,
                "jpg",
                "image.jpg");

        // The bytes are bound to the drag they were cached for: a drag that carries the URI
        // without that drag's ID, e.g. one started by another app that received the URI, gets
        // neither the bytes nor the file.
        for (String otherDragId : new String[] {null, "", "OTHER_DRAG_ID"}) {
            validateDragDropEvent(
                    mimeTypes,
                    liveUriItems,
                    /* uriPermissionsGranted= */ true,
                    /* expectedFilenames= */ new String[][] {},
                    /* expectedText= */ null,
                    /* expectedHtml= */ null,
                    /* expectedUrl= */ null,
                    /* allowIntraAppImageDrops= */ true,
                    otherDragId,
                    /* expectedImageBytes= */ null,
                    /* expectedImageExtension= */ null,
                    /* expectedImageFilename= */ null);
        }

        // Any other URI of this app is still rejected, whether it names an image this app's
        // DropDataProvider no longer serves or another of this app's providers.
        validateDragDropEvent(
                mimeTypes,
                new ClipData.Item[] {new ClipData.Item(Uri.withAppendedPath(liveUri, "stale"))},
                /* uriPermissionsGranted= */ true,
                /* expectedFilenames= */ new String[][] {},
                /* expectedText= */ null,
                /* expectedHtml= */ null,
                /* expectedUrl= */ null,
                /* allowIntraAppImageDrops= */ true,
                "DRAG_ID",
                /* expectedImageBytes= */ null,
                /* expectedImageExtension= */ null,
                /* expectedImageFilename= */ null);
        validateDragDropEvent(
                mimeTypes,
                new ClipData.Item[] {new ClipData.Item(Uri.parse(FILE_PROVIDER_URI))},
                /* uriPermissionsGranted= */ true,
                /* expectedFilenames= */ new String[][] {},
                /* expectedText= */ null,
                /* expectedHtml= */ null,
                /* expectedUrl= */ null,
                /* allowIntraAppImageDrops= */ true,
                "DRAG_ID",
                /* expectedImageBytes= */ null,
                /* expectedImageExtension= */ null,
                /* expectedImageFilename= */ null);

        // Files from other apps are unaffected by the opt-in.
        validateDragDropEvent(
                mimeTypes,
                new ClipData.Item[] {
                    new ClipData.Item(Uri.parse("content://com.pkg/foo/image.jpg"))
                },
                /* uriPermissionsGranted= */ true,
                /* expectedFilenames= */ new String[][] {{"content://com.pkg/foo/image.jpg", ""}},
                /* expectedText= */ null,
                /* expectedHtml= */ null,
                /* expectedUrl= */ null,
                /* allowIntraAppImageDrops= */ true,
                /* dragId= */ null,
                /* expectedImageBytes= */ null,
                /* expectedImageExtension= */ null,
                /* expectedImageFilename= */ null);

        // Once the drag ends, a replay during the delayed cache-clear window gets neither the
        // bytes nor the file on an opted-in target.
        dropDataProvider.onDragEnd(true);
        validateDragDropEvent(
                mimeTypes,
                liveUriItems,
                /* uriPermissionsGranted= */ true,
                /* expectedFilenames= */ new String[][] {},
                /* expectedText= */ null,
                /* expectedHtml= */ null,
                /* expectedUrl= */ null,
                /* allowIntraAppImageDrops= */ true,
                "DRAG_ID",
                /* expectedImageBytes= */ null,
                /* expectedImageExtension= */ null,
                /* expectedImageFilename= */ null);
    }

    @Test
    @EnableFeatures(UiAndroidFeatures.CLIPBOARD_CONFUSED_DEPUTY_DEFENSE_FILES)
    public void testDragDropEvent_intraAppImage_otherAppProviderBlocked() {
        Context context = ContextUtils.getApplicationContext();
        String authority = DropDataProviderImpl.FULL_AUTH_URI.getAuthority();
        int otherUid = Process.myUid() + 1;

        ApplicationInfo otherAppInfo = new ApplicationInfo();
        otherAppInfo.packageName = "com.example.other";
        otherAppInfo.uid = otherUid;
        ProviderInfo otherProviderInfo = new ProviderInfo();
        otherProviderInfo.authority = authority;
        otherProviderInfo.packageName = otherAppInfo.packageName;
        otherProviderInfo.name = "com.example.other.OtherDropDataProvider";
        otherProviderInfo.exported = true;
        otherProviderInfo.applicationInfo = otherAppInfo;
        PackageInfo otherPkg = new PackageInfo();
        otherPkg.packageName = otherAppInfo.packageName;
        otherPkg.applicationInfo = otherAppInfo;
        otherPkg.providers = new ProviderInfo[] {otherProviderInfo};
        Shadows.shadowOf(context.getPackageManager()).installPackage(otherPkg);

        ProviderInfo resolved = context.getPackageManager().resolveContentProvider(authority, 0);
        Assert.assertNotNull(resolved);
        Assert.assertEquals(otherUid, resolved.applicationInfo.uid);

        AtomicInteger callCount = new AtomicInteger();
        ShadowContentResolver.registerProviderInternal(
                authority,
                new DropDataContentProvider() {
                    @Override
                    public Bundle call(String method, String arg, Bundle extras) {
                        callCount.incrementAndGet();
                        Bundle bundle = new Bundle();
                        bundle.putByteArray(DropDataProviderImpl.BYTES_PARAM, new byte[] {1, 2, 3});
                        bundle.putString(DropDataProviderImpl.IMAGE_CONTENT_EXTENSION_PARAM, "jpg");
                        bundle.putString(DropDataProviderImpl.IMAGE_FILE_PARAM, "image.jpg");
                        return bundle;
                    }
                });

        Uri uri = Uri.parse("content://" + authority + "/123");
        validateDragDropEvent(
                new String[] {"image/jpeg"},
                new ClipData.Item[] {new ClipData.Item(uri)},
                /* uriPermissionsGranted= */ true,
                /* expectedFilenames= */ new String[][] {},
                /* expectedText= */ null,
                /* expectedHtml= */ null,
                /* expectedUrl= */ null,
                /* allowIntraAppImageDrops= */ true,
                "DRAG_ID",
                /* expectedImageBytes= */ null,
                /* expectedImageExtension= */ null,
                /* expectedImageFilename= */ null);
        Assert.assertEquals("Other app provider should not be called.", 0, callCount.get());
    }

    @Test
    public void testTouchSequenceTracking_tap() {
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, false, false, mScaledTouchSlop);
        eventForwarder.addTouchSequenceObserver(mTouchSequenceObserver);

        MotionEvent down = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 10f, 20f, 0);
        eventForwarder.onTouchEvent(down);

        assertFalse(eventForwarder.hasCurrentTouchExceededTouchSlop());

        MotionEvent up = MotionEvent.obtain(0, 50, MotionEvent.ACTION_UP, 10f, 20f, 0);
        eventForwarder.onTouchEvent(up);

        verify(mTouchSequenceObserver, times(1)).onTouchSequenceEnded(false);

        eventForwarder.removeTouchSequenceObserver(mTouchSequenceObserver);
        eventForwarder.destroy();
    }

    @Test
    public void testTouchSequenceTracking_swipe() {
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, false, false, mScaledTouchSlop);
        eventForwarder.addTouchSequenceObserver(mTouchSequenceObserver);

        MotionEvent down = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 10f, 20f, 0);
        eventForwarder.onTouchEvent(down);

        MotionEvent move = MotionEvent.obtain(0, 50, MotionEvent.ACTION_MOVE, 200f, 20f, 0);
        eventForwarder.onTouchEvent(move);

        assertTrue(eventForwarder.hasCurrentTouchExceededTouchSlop());

        MotionEvent up = MotionEvent.obtain(0, 100, MotionEvent.ACTION_UP, 200f, 20f, 0);
        eventForwarder.onTouchEvent(up);

        verify(mTouchSequenceObserver, times(1)).onTouchSequenceEnded(true);

        eventForwarder.destroy();
    }

    @Test
    public void testTouchSequenceTracking_cancel() {
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, false, false, mScaledTouchSlop);
        eventForwarder.addTouchSequenceObserver(mTouchSequenceObserver);

        MotionEvent down = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 10f, 20f, 0);
        eventForwarder.onTouchEvent(down);

        MotionEvent cancel = MotionEvent.obtain(0, 50, MotionEvent.ACTION_CANCEL, 10f, 20f, 0);
        eventForwarder.onTouchEvent(cancel);

        verify(mTouchSequenceObserver, times(1)).onTouchSequenceEnded(true);

        eventForwarder.destroy();
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    public void testHasTouchOriginatingInGestureInsets() {
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, false, false, mScaledTouchSlop);
        Insets gestureInsets = Insets.of(50, 50, 50, 50);
        doReturn(gestureInsets).when(mWindowInsets).getInsets(systemGestures());
        mDecorView.layout(0, 0, 1000, 2000);

        // No active touch
        assertFalse(eventForwarder.hasTouchOriginatingInGestureInsets(mView));

        // Touch down inside insets (x = 20 < 50)
        MotionEvent downInside = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 20f, 500f, 0);
        eventForwarder.onTouchEvent(downInside);
        assertTrue(eventForwarder.hasTouchOriginatingInGestureInsets(mView));

        // Touch up resets active state
        MotionEvent up = MotionEvent.obtain(0, 50, MotionEvent.ACTION_UP, 20f, 500f, 0);
        eventForwarder.onTouchEvent(up);
        assertFalse(eventForwarder.hasTouchOriginatingInGestureInsets(mView));

        // Touch down outside insets (x = 500, y = 500)
        MotionEvent downOutside =
                MotionEvent.obtain(0, 100, MotionEvent.ACTION_DOWN, 500f, 500f, 0);
        eventForwarder.onTouchEvent(downOutside);
        assertFalse(eventForwarder.hasTouchOriginatingInGestureInsets(mView));

        eventForwarder.destroy();
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    public void testHasTouchOriginatingInGestureInsets_decorViewBounds() {
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, false, false, mScaledTouchSlop);
        mDecorView.layout(0, 0, 1080, 2000);
        mView.layout(0, 0, 800, 2000);

        Insets gestureInsets = Insets.of(50, 50, 50, 50);
        doReturn(gestureInsets).when(mWindowInsets).getInsets(systemGestures());

        // Touch at x = 760: exceeds mView.getWidth() - 50 (750), but inside mDecorView (1080 - 50 =
        // 1030)
        MotionEvent down = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 760f, 500f, 0);
        eventForwarder.onTouchEvent(down);
        assertFalse(eventForwarder.hasTouchOriginatingInGestureInsets(mView));

        // Touch at x = 1050: exceeds mDecorView.getWidth() - 50 (1030)
        MotionEvent downEdge = MotionEvent.obtain(0, 50, MotionEvent.ACTION_DOWN, 1050f, 500f, 0);
        eventForwarder.onTouchEvent(downEdge);
        assertTrue(eventForwarder.hasTouchOriginatingInGestureInsets(mView));

        eventForwarder.destroy();
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    public void testHasTouchOriginatingInGestureInsets_unmeasuredRootView() {
        EventForwarder eventForwarder =
                new EventForwarder(NATIVE_EVENT_FORWARDER_ID, true, false, false, mScaledTouchSlop);
        Insets gestureInsets = Insets.of(50, 50, 50, 50);
        doReturn(gestureInsets).when(mWindowInsets).getInsets(systemGestures());

        MotionEvent downEdge = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 960f, 500f, 0);
        eventForwarder.onTouchEvent(downEdge);
        assertFalse(eventForwarder.hasTouchOriginatingInGestureInsets(mView));

        eventForwarder.destroy();
    }
}
