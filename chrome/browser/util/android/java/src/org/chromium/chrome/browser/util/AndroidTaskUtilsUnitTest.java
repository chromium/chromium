// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.util;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.doThrow;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.ActivityManager;
import android.app.ActivityManager.AppTask;
import android.app.ActivityManager.RecentTaskInfo;
import android.content.Context;
import android.os.Build;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;

import org.chromium.base.test.BaseRobolectricTestRunner;

import java.util.List;

/** Unit tests for {@link AndroidTaskUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(sdk = Build.VERSION_CODES.CINNAMON_BUN)
public class AndroidTaskUtilsUnitTest {
    private static final String REPOSITION_PERMISSION =
            "android.permission.REPOSITION_SELF_WINDOWS";

    @Test
    public void testCanRepositionSelfWindows_permissionGranted_returnsTrue() {
        Shadows.shadowOf(RuntimeEnvironment.getApplication())
                .grantPermissions(REPOSITION_PERMISSION);
        assertTrue(AndroidTaskUtils.canRepositionSelfWindows());
    }

    @Test
    public void testCanRepositionSelfWindows_permissionDenied_returnsFalse() {
        Shadows.shadowOf(RuntimeEnvironment.getApplication())
                .denyPermissions(REPOSITION_PERMISSION);
        assertFalse(AndroidTaskUtils.canRepositionSelfWindows());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.BAKLAVA)
    public void testCanRepositionSelfWindows_belowCinnamonBun_returnsFalse() {
        Shadows.shadowOf(RuntimeEnvironment.getApplication())
                .grantPermissions(REPOSITION_PERMISSION);
        assertFalse(AndroidTaskUtils.canRepositionSelfWindows());
    }

    @Test
    public void testFinishAndRemoveTask_handlesIllegalArgumentException() {
        AppTask task = mock(AppTask.class);
        doThrow(new IllegalArgumentException("Unable to find task ID 1"))
                .when(task)
                .finishAndRemoveTask();
        AndroidTaskUtils.finishAndRemoveTask(task);
        verify(task).finishAndRemoveTask();
    }

    @Test
    public void testGetAppTaskFromId_handlesIllegalArgumentException() {
        AppTask staleTask = mock(AppTask.class);
        when(staleTask.getTaskInfo())
                .thenThrow(new IllegalArgumentException("Unable to find task ID 1"));
        AppTask validTask = mock(AppTask.class);
        RecentTaskInfo validInfo = new RecentTaskInfo();
        validInfo.taskId = 2;
        when(validTask.getTaskInfo()).thenReturn(validInfo);

        Context context = RuntimeEnvironment.getApplication();
        ActivityManager am = (ActivityManager) context.getSystemService(Context.ACTIVITY_SERVICE);
        Shadows.shadowOf(am).setAppTasks(List.of(staleTask, validTask));

        assertEquals(validTask, AndroidTaskUtils.getAppTaskFromId(context, 2));
        assertNull(AndroidTaskUtils.getAppTaskFromId(context, 1));
    }
}
