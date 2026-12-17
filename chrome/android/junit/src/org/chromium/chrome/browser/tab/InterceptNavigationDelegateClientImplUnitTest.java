// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.ArgumentMatchers.notNull;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;

import org.chromium.base.UserDataHost;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.app.tab_activity_glue.ReparentingTask;
import org.chromium.ui.base.WindowAndroid;

import java.lang.ref.WeakReference;

/** Unit tests for {@link InterceptNavigationDelegateClientImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
public class InterceptNavigationDelegateClientImplUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private TabImpl mTab;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private ReparentingTask mReparentingTask;

    private Activity mActivity;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        when(mTab.getWindowAndroid()).thenReturn(mWindowAndroid);
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));

        UserDataHost userDataHost = new UserDataHost();
        userDataHost.setUserData(ReparentingTask.class, mReparentingTask);
        when(mTab.getUserDataHost()).thenReturn(userDataHost);
    }

    @Test
    public void testStartReparentingTask_beginsFromTabActivity() {
        InterceptNavigationDelegateClientImpl.createForTesting(mTab).startReparentingTask();

        ArgumentCaptor<Context> contextCaptor = ArgumentCaptor.forClass(Context.class);
        ArgumentCaptor<Intent> intentCaptor = ArgumentCaptor.forClass(Intent.class);
        verify(mReparentingTask)
                .begin(contextCaptor.capture(), intentCaptor.capture(), isNull(), notNull());
        // Starting from the ApplicationContext can attach a launchDisplayId for a removed
        // display, so the launch must come from the tab's Activity.
        assertEquals(mActivity, contextCaptor.getValue());
        assertTrue((intentCaptor.getValue().getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK) != 0);
    }
}
