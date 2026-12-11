// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.feed;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.mock;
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
import org.chromium.chrome.browser.feed.componentinterfaces.SurfaceCoordinator;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.xsurface.ProcessScope;
import org.chromium.chrome.browser.xsurface_provider.XSurfaceProcessScopeProvider;

/** Unit tests for {@link FeedSurfaceTracker}. */
@RunWith(BaseRobolectricTestRunner.class)
public class FeedSurfaceTrackerTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private FeedServiceBridge.Natives mFeedServiceBridgeJniMock;
    @Mock private Profile mProfile1;
    @Mock private Profile mProfile2;
    @Mock private ProcessScope mProcessScope;

    @Before
    public void setUp() {
        FeedServiceBridgeJni.setInstanceForTesting(mFeedServiceBridgeJniMock);
        XSurfaceProcessScopeProvider.setProcessScopeForTesting(mProcessScope);
    }

    @After
    public void tearDown() {
        FeedSurfaceTracker.resetForTesting();
        XSurfaceProcessScopeProvider.setProcessScopeForTesting(null);
    }

    @Test
    public void testGetForProfile_sameAndDistinctProfiles() {
        FeedSurfaceTracker tracker1 = FeedSurfaceTracker.getForProfile(mProfile1);
        FeedSurfaceTracker tracker2 = FeedSurfaceTracker.getForProfile(mProfile2);

        assertSame(tracker1, FeedSurfaceTracker.getForProfile(mProfile1));
        assertNotSame(tracker1, tracker2);

        Profile otrProfile = mock(Profile.class);
        when(otrProfile.isOffTheRecord()).thenReturn(true);
        assertThrows(AssertionError.class, () -> FeedSurfaceTracker.getForProfile(otrProfile));
    }

    @Test
    public void testProfileDestroyed_cleansUpOnlyDestroyedProfile() {
        SurfaceCoordinator coordinator1 = mock(SurfaceCoordinator.class);
        SurfaceCoordinator coordinator2 = mock(SurfaceCoordinator.class);
        FeedSurfaceTracker.Observer observer1 = mock(FeedSurfaceTracker.Observer.class);
        FeedSurfaceTracker.Observer observer2 = mock(FeedSurfaceTracker.Observer.class);

        FeedSurfaceTracker tracker1 = FeedSurfaceTracker.getForProfile(mProfile1);
        FeedSurfaceTracker tracker2 = FeedSurfaceTracker.getForProfile(mProfile2);
        tracker1.trackSurface(coordinator1);
        tracker1.addObserver(observer1);
        tracker1.startup();
        tracker2.trackSurface(coordinator2);
        tracker2.addObserver(observer2);
        tracker2.startup();

        ProfileManager.onProfileDestroyed(mProfile1);

        verify(coordinator1).removeObserver(tracker1);
        assertNull(tracker1.mCoordinators);
        assertFalse(tracker1.isStartupCalled());
        tracker1.surfaceOpened();
        verify(observer1, never()).surfaceOpened();
        FeedSurfaceTracker freshTracker1 = FeedSurfaceTracker.getForProfile(mProfile1);
        assertNotSame(tracker1, freshTracker1);
        assertFalse(freshTracker1.isStartupCalled());

        // The other profile's tracker remains intact.
        assertSame(tracker2, FeedSurfaceTracker.getForProfile(mProfile2));
        assertTrue(tracker2.isStartupCalled());
        verify(coordinator2, never()).removeObserver(tracker2);
        tracker2.surfaceOpened();
        verify(observer2).surfaceOpened();
    }

    @Test
    public void testClearAllForProfile_untrackedProfileIsNoOp() {
        FeedServiceBridge.clearAll(mProfile1);

        verify(mProcessScope, never()).resetAccount();
    }

    @Test
    public void testClearAllForProfile_clearsOnlyMatchingProfile() {
        SurfaceCoordinator coordinator1 = mock(SurfaceCoordinator.class);
        SurfaceCoordinator coordinator2 = mock(SurfaceCoordinator.class);
        when(coordinator1.isActive()).thenReturn(true);
        when(coordinator2.isActive()).thenReturn(true);

        FeedSurfaceTracker tracker1 = FeedSurfaceTracker.getForProfile(mProfile1);
        FeedSurfaceTracker tracker2 = FeedSurfaceTracker.getForProfile(mProfile2);
        tracker1.trackSurface(coordinator1);
        tracker2.trackSurface(coordinator2);

        FeedServiceBridge.clearAll(mProfile1);

        verify(coordinator1).onSurfaceClosed();
        verify(coordinator1).onSurfaceOpened();
        verify(mProcessScope).resetAccount();
        verify(coordinator2, never()).onSurfaceClosed();
        verify(coordinator2, never()).onSurfaceOpened();
    }
}
