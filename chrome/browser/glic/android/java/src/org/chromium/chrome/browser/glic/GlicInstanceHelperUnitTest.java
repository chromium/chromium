// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.glic;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotSame;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.verify;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;

/** Unit tests for {@link GlicInstanceHelper}. */
@RunWith(BaseRobolectricTestRunner.class)
public class GlicInstanceHelperUnitTest {
    private static final long NATIVE_PTR = 0x1234L;

    @Test
    public void testPeerMapLifecycleAndUpdates() {
        GlicInstanceHelper helper =
                GlicInstanceHelper.createJavaObject(NATIVE_PTR, "conv_1", "title_1", 42);
        assertEquals("conv_1", helper.getConversationId());
        assertEquals("title_1", helper.getConversationTitle());
        assertEquals(42, helper.getTaskId());

        GlicInstanceHelper.Observer observer = mock(GlicInstanceHelper.Observer.class);
        helper.addObserver(observer);

        GlicInstanceHelper.onInstanceChanged(NATIVE_PTR, "conv_2", "title_2", 99);
        assertEquals("conv_2", helper.getConversationId());
        assertEquals("title_2", helper.getConversationTitle());
        assertEquals(99, helper.getTaskId());
        verify(observer).onInstanceChanged();

        // createJavaObject() asserts the key is absent, so this also verifies destroy() removed
        // the map entry.
        GlicInstanceHelper.destroy(NATIVE_PTR);
        GlicInstanceHelper recreated =
                GlicInstanceHelper.createJavaObject(NATIVE_PTR, "conv_3", "title_3", 7);
        assertNotSame(helper, recreated);
        GlicInstanceHelper.destroy(NATIVE_PTR);
    }
}
