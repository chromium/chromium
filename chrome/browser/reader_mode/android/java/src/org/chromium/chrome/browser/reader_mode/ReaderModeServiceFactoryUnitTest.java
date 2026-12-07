// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.reader_mode;

import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertSame;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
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
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.components.web_distiller.core.WebDistillerService;

/** Unit tests for {@link ReaderModeServiceFactory}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ReaderModeServiceFactoryUnitTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Profile mRegularProfile;
    @Mock private Profile mOtrProfile;
    @Mock private Profile mSecondaryOtrProfile;
    @Mock private ReaderModeServiceFactoryJni mReaderModeServiceFactoryJni;
    @Mock private WebDistillerService mRegularService;
    @Mock private WebDistillerService mOtrService;
    @Mock private WebDistillerService mSecondaryOtrService;

    @Before
    public void setUp() {
        ReaderModeServiceFactory.resetForTesting();
        ReaderModeServiceFactoryJni.setInstanceForTesting(mReaderModeServiceFactoryJni);

        when(mRegularProfile.getOriginalProfile()).thenReturn(mRegularProfile);
        when(mRegularProfile.isOffTheRecord()).thenReturn(false);

        when(mOtrProfile.getOriginalProfile()).thenReturn(mRegularProfile);
        when(mOtrProfile.isOffTheRecord()).thenReturn(true);

        when(mSecondaryOtrProfile.getOriginalProfile()).thenReturn(mRegularProfile);
        when(mSecondaryOtrProfile.isOffTheRecord()).thenReturn(true);

        when(mReaderModeServiceFactoryJni.getForProfile(mRegularProfile))
                .thenReturn(mRegularService);
        when(mReaderModeServiceFactoryJni.getForProfile(mOtrProfile)).thenReturn(mOtrService);
        when(mReaderModeServiceFactoryJni.getForProfile(mSecondaryOtrProfile))
                .thenReturn(mSecondaryOtrService);
    }

    @After
    public void tearDown() {
        ReaderModeServiceFactory.resetForTesting();
    }

    @Test
    public void testGetForProfile_IsolatesRegularAndOtrProfiles() {
        WebDistillerService regularResult = ReaderModeServiceFactory.getForProfile(mRegularProfile);
        WebDistillerService otrResult = ReaderModeServiceFactory.getForProfile(mOtrProfile);
        WebDistillerService secondaryOtrResult =
                ReaderModeServiceFactory.getForProfile(mSecondaryOtrProfile);

        assertSame(mRegularService, regularResult);
        assertSame(mOtrService, otrResult);
        assertSame(mSecondaryOtrService, secondaryOtrResult);
        assertNotSame(regularResult, otrResult);
        assertNotSame(otrResult, secondaryOtrResult);

        verify(mReaderModeServiceFactoryJni).getForProfile(mRegularProfile);
        verify(mReaderModeServiceFactoryJni).getForProfile(mOtrProfile);
        verify(mReaderModeServiceFactoryJni).getForProfile(mSecondaryOtrProfile);
    }

    @Test
    public void testOnProfileDestroyed_EvictsOtrServiceWithoutAffectingRegularProfile() {
        assertSame(mRegularService, ReaderModeServiceFactory.getForProfile(mRegularProfile));
        assertSame(mOtrService, ReaderModeServiceFactory.getForProfile(mOtrProfile));

        ProfileManager.onProfileDestroyed(mOtrProfile);
        verify(mOtrService).destroy();
        verify(mRegularService, never()).destroy();

        // Regular profile keeps its cached service without re-querying JNI.
        assertSame(mRegularService, ReaderModeServiceFactory.getForProfile(mRegularProfile));
        verify(mReaderModeServiceFactoryJni, times(1)).getForProfile(mRegularProfile);

        // Destroyed OTR profile entry was evicted and is recreated if queried on a fresh session.
        assertSame(mOtrService, ReaderModeServiceFactory.getForProfile(mOtrProfile));
        verify(mReaderModeServiceFactoryJni, times(2)).getForProfile(mOtrProfile);
    }
}
