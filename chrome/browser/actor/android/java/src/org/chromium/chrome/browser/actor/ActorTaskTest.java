// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;

import java.util.Set;

/** Unit tests for {@link ActorTask}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ActorTaskTest {
    private static final long NATIVE_TASK_PTR = 123L;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private ActorTask.Natives mActorTaskJni;
    @Mock private Profile mProfile;

    private ActorTask mTask;

    @Before
    public void setUp() {
        ActorTaskJni.setInstanceForTesting(mActorTaskJni);
        mTask =
                new ActorTask(
                        NATIVE_TASK_PTR,
                        1,
                        "Task",
                        mProfile,
                        /* glicConversationId= */ null,
                        /* isExperimentalTriggering= */ false);
    }

    @After
    public void tearDown() {
        ActorTaskJni.setInstanceForTesting(null);
    }

    @Test
    public void testGetTargetTabId() {
        when(mActorTaskJni.getLastActuatedTabId(NATIVE_TASK_PTR)).thenReturn(789);
        when(mActorTaskJni.getTabs(NATIVE_TASK_PTR)).thenReturn(new int[] {456});
        assertEquals(789, mTask.getTargetTabId());

        // Fall back to any associated tab when last actuated tab ID is invalid.
        when(mActorTaskJni.getLastActuatedTabId(NATIVE_TASK_PTR)).thenReturn(Tab.INVALID_TAB_ID);
        assertEquals(456, mTask.getTargetTabId());

        when(mActorTaskJni.getTabs(NATIVE_TASK_PTR)).thenReturn(new int[0]);
        assertEquals(Tab.INVALID_TAB_ID, mTask.getTargetTabId());

        // Fallback tab ID is preserved after native destruction while getLastActuatedTabId()
        // still returns Tab.INVALID_TAB_ID.
        when(mActorTaskJni.getTabs(NATIVE_TASK_PTR)).thenReturn(new int[] {456});
        mTask.clearNativePtr();
        assertEquals(Tab.INVALID_TAB_ID, mTask.getLastActuatedTabId());
        assertEquals(456, mTask.getTargetTabId());
    }

    @Test
    public void testGetGlicPinnedTabs_nullNativePtr_returnsEmptySet() {
        mTask.clearNativePtr();

        assertTrue(mTask.getGlicPinnedTabs().isEmpty());
        verify(mActorTaskJni, never()).getGlicPinnedTabs(anyLong());
    }

    @Test
    public void testGetGlicPinnedTabs_convertsNativeIdsToSet() {
        when(mActorTaskJni.getGlicPinnedTabs(NATIVE_TASK_PTR)).thenReturn(new int[] {10, 20});

        assertEquals(Set.of(10, 20), mTask.getGlicPinnedTabs());
    }

    @Test
    public void testHasHeadlessSurface_nullNativePtr_returnsFalse() {
        mTask.clearNativePtr();

        assertFalse(mTask.hasHeadlessSurface());
        verify(mActorTaskJni, never()).hasHeadlessSurface(anyLong());
    }

    @Test
    public void testHasHeadlessSurface_delegatesToNative() {
        when(mActorTaskJni.hasHeadlessSurface(NATIVE_TASK_PTR)).thenReturn(false);
        assertFalse(mTask.hasHeadlessSurface());

        when(mActorTaskJni.hasHeadlessSurface(NATIVE_TASK_PTR)).thenReturn(true);
        assertTrue(mTask.hasHeadlessSurface());
    }
}
