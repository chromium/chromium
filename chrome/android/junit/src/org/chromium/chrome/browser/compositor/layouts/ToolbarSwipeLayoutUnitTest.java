// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.layouts;

import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.widget.FrameLayout;

import androidx.test.core.app.ApplicationProvider;

import org.jni_zero.JniRawPtr;
import org.jni_zero.JniTypeToken;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.browser_controls.BrowserControlsVisibilityManager;
import org.chromium.chrome.browser.compositor.scene_layer.ToolbarSwipeSceneLayer;
import org.chromium.chrome.browser.compositor.scene_layer.ToolbarSwipeSceneLayerJni;
import org.chromium.chrome.browser.layouts.LayoutManager;
import org.chromium.chrome.browser.layouts.scene_layer.SceneLayer;
import org.chromium.chrome.browser.layouts.scene_layer.SceneLayerJni;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.theme.ToolbarThemeColorProvider;
import org.chromium.chrome.browser.toolbar.top.TopToolbarSceneLayer;
import org.chromium.chrome.browser.toolbar.top.TopToolbarSceneLayerJni;

import java.util.HashMap;
import java.util.Map;

/** Unit tests for {@link ToolbarSwipeLayout}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ToolbarSwipeLayoutUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private LayoutUpdateHost mUpdateHost;
    @Mock private LayoutRenderHost mRenderHost;
    @Mock private BrowserControlsVisibilityManager mBrowserControlsVisibilityManager;
    @Mock private LayoutManager mLayoutManager;
    @Mock private ToolbarThemeColorProvider mToolbarColorProvider;
    @Mock private TabContentManager mTabContentManager;
    @Mock private SceneLayer.Natives mSceneLayerNatives;
    @Mock private TopToolbarSceneLayer.Natives mTopToolbarSceneLayerNatives;
    @Mock private ToolbarSwipeSceneLayer.Natives mToolbarSwipeSceneLayerNatives;

    private final Map<Long, SceneLayer> mNativeSceneLayers = new HashMap<>();
    private long mNextNativePtr = 1L;
    private ToolbarSwipeLayout mToolbarSwipeLayout;

    @Before
    public void setUp() {
        Context context = ApplicationProvider.getApplicationContext();
        context.setTheme(R.style.Theme_BrowserUI_DayNight);

        SceneLayerJni.setInstanceForTesting(mSceneLayerNatives);
        TopToolbarSceneLayerJni.setInstanceForTesting(mTopToolbarSceneLayerNatives);
        ToolbarSwipeSceneLayerJni.setInstanceForTesting(mToolbarSwipeSceneLayerNatives);

        when(mTopToolbarSceneLayerNatives.init(any()))
                .thenAnswer(invocation -> registerNativeLayer(invocation.getArgument(0)));
        when(mToolbarSwipeSceneLayerNatives.init(any()))
                .thenAnswer(invocation -> registerNativeLayer(invocation.getArgument(0)));
        doAnswer(
                        invocation -> {
                            long ptr = invocation.getArgument(0);
                            SceneLayer layer = mNativeSceneLayers.remove(ptr);
                            if (layer != null) {
                                layer.setNativePtr(0L);
                            }
                            return null;
                        })
                .when(mSceneLayerNatives)
                .destroy(anyLong());

        mToolbarSwipeLayout =
                new ToolbarSwipeLayout(
                        context,
                        mUpdateHost,
                        mRenderHost,
                        mBrowserControlsVisibilityManager,
                        mLayoutManager,
                        mToolbarColorProvider,
                        ObservableSuppliers.createNonNull(0),
                        new FrameLayout(context),
                        /* controlContainer= */ null,
                        () -> {});
        mToolbarSwipeLayout.setTabContentManager(mTabContentManager);
    }

    private <T extends JniTypeToken> JniRawPtr<T> registerNativeLayer(SceneLayer layer) {
        long ptr = mNextNativePtr++;
        layer.setNativePtr(ptr);
        mNativeSceneLayers.put(ptr, layer);
        return JniRawPtr.createForTesting(ptr);
    }

    @Test
    public void testDestroy_destroysOverlaysAndSceneLayer() {
        assertNotNull(mToolbarSwipeLayout.getSceneLayer());

        mToolbarSwipeLayout.destroy();

        assertNull(mToolbarSwipeLayout.getSceneLayer());
        assertTrue(mNativeSceneLayers.isEmpty());
        verify(mSceneLayerNatives, times(3)).destroy(anyLong());
        verify(mBrowserControlsVisibilityManager, times(2)).removeObserver(any());
        verify(mLayoutManager, times(2)).removeObserver(any());

        // Calling destroy() again is a safe no-op.
        mToolbarSwipeLayout.destroy();
        verify(mSceneLayerNatives, times(3)).destroy(anyLong());
    }
}
