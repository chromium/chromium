// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp.search;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;

import android.content.ClipDescription;
import android.content.Context;
import android.view.ContextThemeWrapper;
import android.view.DragEvent;
import android.view.InputDevice;
import android.view.LayoutInflater;
import android.view.MotionEvent;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.shadows.DragEventBuilder;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.ntp.R;
import org.chromium.chrome.browser.omnibox.GlifStrokeDrawable;
import org.chromium.components.browser_ui.util.motion.MotionEventTestUtils;
import org.chromium.ui.base.MimeTypeUtils;
import org.chromium.ui.base.UiAndroidFeatures;

import java.util.concurrent.atomic.AtomicInteger;

/** Unit tests for {@link SearchBoxContainerView}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SearchBoxContainerViewUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    private Context mContext;
    private SearchBoxContainerView mSearchBoxLayout;
    private GlifStrokeDrawable mGlifStrokeDrawable;

    @Before
    public void setup() {
        mContext =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        mSearchBoxLayout =
                (SearchBoxContainerView)
                        LayoutInflater.from(mContext)
                                .inflate(R.layout.fake_search_box_layout, null);
        mGlifStrokeDrawable = spy(mSearchBoxLayout.mGlifStrokeDrawable);
        mSearchBoxLayout.mGlifStrokeDrawable = mGlifStrokeDrawable;
    }

    @Test
    public void testGlifStrokeDrawable_HoverEnters() {
        mSearchBoxLayout.mAiChip.setVisibility(android.view.View.VISIBLE);

        MotionEvent hoverEnterEvent =
                MotionEventTestUtils.createMotionEvent(
                        /* downTime= */ 1,
                        /* eventTime= */ 1,
                        /* action= */ MotionEvent.ACTION_HOVER_ENTER,
                        /* x= */ 0,
                        /* y= */ 0,
                        /* source= */ InputDevice.SOURCE_CLASS_POINTER,
                        /* toolType= */ MotionEvent.TOOL_TYPE_MOUSE);
        mSearchBoxLayout.mAiChip.dispatchGenericMotionEvent(hoverEnterEvent);

        verify(mGlifStrokeDrawable).start();
    }

    @Test
    @DisableFeatures(UiAndroidFeatures.ANDROID_BOOKMARK_DRAG_EXTERNAL_TARGETS)
    public void testDispatchDragEvent_bookmarkDrag_featureDisabled_notDispatchedToChildren() {
        AtomicInteger childDragEvents = new AtomicInteger();
        mSearchBoxLayout.mHintTextView.setOnDragListener(
                (v, event) -> {
                    childDragEvents.incrementAndGet();
                    return false;
                });

        assertFalse(
                mSearchBoxLayout.dispatchDragEvent(
                        createDragStartedEvent(MimeTypeUtils.CHROME_MIMETYPE_BOOKMARK_ITEM)));
        assertFalse(
                mSearchBoxLayout.dispatchDragEvent(
                        createDragStartedEvent(MimeTypeUtils.CHROME_MIMETYPE_BOOKMARK_FOLDER)));
        assertEquals(0, childDragEvents.get());
    }

    @Test
    @EnableFeatures(UiAndroidFeatures.ANDROID_BOOKMARK_DRAG_EXTERNAL_TARGETS)
    public void testDispatchDragEvent_bookmarkDrag_featureEnabled_dispatchedToChildren() {
        AtomicInteger childDragEvents = new AtomicInteger();
        mSearchBoxLayout.mHintTextView.setOnDragListener(
                (v, event) -> {
                    childDragEvents.incrementAndGet();
                    return false;
                });

        mSearchBoxLayout.dispatchDragEvent(
                createDragStartedEvent(MimeTypeUtils.CHROME_MIMETYPE_BOOKMARK_ITEM));
        assertTrue(childDragEvents.get() > 0);
    }

    private static DragEvent createDragStartedEvent(String mimeType) {
        return DragEventBuilder.newBuilder()
                .setAction(DragEvent.ACTION_DRAG_STARTED)
                .setClipDescription(new ClipDescription(/* label= */ null, new String[] {mimeType}))
                .build();
    }
}
