// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content.browser;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;

/** Unit tests for {@link RenderWidgetHostViewImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
public class RenderWidgetHostViewImplTest {
    private static final long NATIVE_RENDER_WIDGET_HOST_VIEW = 1L;

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private RenderWidgetHostViewImpl.Natives mNativesMock;
    @Mock private Callback<String> mCallback;

    private RenderWidgetHostViewImpl mRenderWidgetHostView;

    @Before
    public void setUp() {
        RenderWidgetHostViewImplJni.setInstanceForTesting(mNativesMock);
        mRenderWidgetHostView = RenderWidgetHostViewImpl.create(NATIVE_RENDER_WIDGET_HOST_VIEW);
    }

    @Test
    public void testWriteContentBitmapToDiskAsync_WhenDestroyed() {
        mRenderWidgetHostView.clearNativePtr();

        mRenderWidgetHostView.writeContentBitmapToDiskAsync(100, 200, "/tmp/test.png", mCallback);

        verify(mCallback, times(1)).onResult("RWHVA already destroyed!");
        verify(mNativesMock, never())
                .writeContentBitmapToDiskAsync(anyLong(), anyInt(), anyInt(), anyString(), any());
    }
}
