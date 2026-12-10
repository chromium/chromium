// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin.fullscreen_signin;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.when;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.ChildAccountStatusLoaded;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.MediatorCreated;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.NativeReady;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.PoliciesLoaded;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninReducer.ExternalState;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninReducer.Phase;

import java.util.List;

/**
 * Unit tests for {@link FullscreenSigninReducer}.
 *
 * <p>Behaviour visible outside the screen is tested through {@link FullscreenSigninMediatorTest}.
 * These tests cover only transitions that can't be observed or set up through the mediator.
 */
@RunWith(BaseRobolectricTestRunner.class)
@NullMarked
public class FullscreenSigninReducerTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private ExternalState mExternalState;
    private FullscreenSigninReducer mReducer;

    @Before
    public void setUp() {
        mReducer = new FullscreenSigninReducer(mExternalState);
    }

    @Test
    public void testLoadEventsAfterReady_areIgnored() {
        when(mExternalState.getAccountIdsIfLoaded()).thenReturn(List.of());
        when(mExternalState.isChildAccountStatusLoaded()).thenReturn(true);
        when(mExternalState.arePoliciesLoaded()).thenReturn(true);
        mReducer.handle(new MediatorCreated());
        assertEquals(Phase.READY, mReducer.getPhase());

        assertTrue(mReducer.handle(new NativeReady()).isEmpty());
        assertTrue(mReducer.handle(new PoliciesLoaded()).isEmpty());
        assertTrue(mReducer.handle(new ChildAccountStatusLoaded()).isEmpty());
        assertEquals(Phase.READY, mReducer.getPhase());
    }
}
