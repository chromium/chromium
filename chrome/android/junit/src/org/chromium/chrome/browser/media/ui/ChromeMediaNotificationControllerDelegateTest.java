// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.media.ui;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertSame;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.support.v4.media.session.MediaSessionCompat;

import androidx.mediarouter.media.MediaRouter;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.Implementation;
import org.robolectric.annotation.Implements;
import org.robolectric.util.ReflectionHelpers;
import org.robolectric.util.ReflectionHelpers.ClassParameter;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.media.ui.ChromeMediaNotificationControllerDelegateTest.ShadowMediaRouter;

/** Tests for {@link ChromeMediaNotificationControllerDelegate}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = {ShadowMediaRouter.class})
public class ChromeMediaNotificationControllerDelegateTest {
    private static final int NOTIFICATION_ID = 1;
    private static final int OTHER_NOTIFICATION_ID = 2;
    private static final int MEDIA_TYPE_ID =
            ChromeMediaNotificationControllerDelegate.PlaybackListenerServiceImpl.MEDIA_TYPE_ID;

    /** Records the session registered with MediaRouter instead of running the real router. */
    @Implements(MediaRouter.class)
    public static class ShadowMediaRouter {
        private static MediaSessionCompat sRegisteredSession;
        private static int sRegisterCount;

        static void reset() {
            sRegisteredSession = null;
            sRegisterCount = 0;
        }

        @Implementation
        public static MediaRouter getInstance(Context context) {
            return ReflectionHelpers.callConstructor(
                    MediaRouter.class, ClassParameter.from(Context.class, context));
        }

        @Implementation
        public void setMediaSessionCompat(MediaSessionCompat session) {
            sRegisteredSession = session;
            sRegisterCount++;
        }

        @Implementation
        public MediaSessionCompat.Token getMediaSessionToken() {
            return sRegisteredSession == null ? null : sRegisteredSession.getSessionToken();
        }
    }

    private ChromeMediaNotificationControllerDelegate mDelegate;

    @Before
    public void setUp() {
        ShadowMediaRouter.reset();
        mDelegate = new ChromeMediaNotificationControllerDelegate(NOTIFICATION_ID, MEDIA_TYPE_ID);
    }

    /** Returns a session whose token is equal only to itself, like tokens of real sessions. */
    private static MediaSessionCompat createSession() {
        // Neither MediaSessionCompat.Token nor the framework token it wraps can be mocked (both
        // are final), so wrap a plain object. Token.equals() compares the wrapped objects.
        MediaSessionCompat.Token token =
                ReflectionHelpers.callConstructor(
                        MediaSessionCompat.Token.class,
                        ClassParameter.from(Object.class, new Object()));
        MediaSessionCompat session = mock(MediaSessionCompat.class);
        when(session.getSessionToken()).thenReturn(token);
        return session;
    }

    @Test
    public void testRegistersSession() {
        MediaSessionCompat session = createSession();

        mDelegate.onMediaSessionUpdated(session);

        assertEquals(1, ShadowMediaRouter.sRegisterCount);
        assertSame(session, ShadowMediaRouter.sRegisteredSession);
    }

    @Test
    public void testDoesNotRegisterSameSessionAgain() {
        MediaSessionCompat session = createSession();
        mDelegate.onMediaSessionUpdated(session);
        assertEquals(1, ShadowMediaRouter.sRegisterCount);

        mDelegate.onMediaSessionUpdated(session);
        mDelegate.onMediaSessionUpdated(session);

        assertEquals(1, ShadowMediaRouter.sRegisterCount);
        assertSame(session, ShadowMediaRouter.sRegisteredSession);
    }

    @Test
    public void testRegistersSessionAgainAfterAnotherSessionWasRegistered() {
        ChromeMediaNotificationControllerDelegate otherDelegate =
                new ChromeMediaNotificationControllerDelegate(OTHER_NOTIFICATION_ID, MEDIA_TYPE_ID);
        MediaSessionCompat session = createSession();
        MediaSessionCompat otherSession = createSession();
        mDelegate.onMediaSessionUpdated(session);
        otherDelegate.onMediaSessionUpdated(otherSession);
        assertEquals(2, ShadowMediaRouter.sRegisterCount);
        assertSame(otherSession, ShadowMediaRouter.sRegisteredSession);

        mDelegate.onMediaSessionUpdated(session);

        assertEquals(3, ShadowMediaRouter.sRegisterCount);
        assertSame(session, ShadowMediaRouter.sRegisteredSession);
    }

    @Test
    public void testRegistersNewSessionFromSameController() {
        // A controller creates a new session after clearNotification() releases the old one, which
        // stays registered with MediaRouter.
        MediaSessionCompat oldSession = createSession();
        MediaSessionCompat newSession = createSession();
        mDelegate.onMediaSessionUpdated(oldSession);
        assertEquals(1, ShadowMediaRouter.sRegisterCount);

        mDelegate.onMediaSessionUpdated(newSession);

        assertEquals(2, ShadowMediaRouter.sRegisterCount);
        assertSame(newSession, ShadowMediaRouter.sRegisteredSession);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.DEDUPE_MEDIA_ROUTER_SESSION_REGISTRATION)
    public void testRegistersSameSessionAgainWithoutDedupe() {
        MediaSessionCompat session = createSession();
        mDelegate.onMediaSessionUpdated(session);
        assertEquals(1, ShadowMediaRouter.sRegisterCount);

        mDelegate.onMediaSessionUpdated(session);
        mDelegate.onMediaSessionUpdated(session);

        assertEquals(3, ShadowMediaRouter.sRegisterCount);
        assertSame(session, ShadowMediaRouter.sRegisteredSession);
    }
}
