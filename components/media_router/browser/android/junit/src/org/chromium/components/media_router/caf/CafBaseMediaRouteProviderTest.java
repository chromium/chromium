// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.media_router.caf;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import static org.chromium.components.media_router.caf.CafBaseMediaRouteProvider.NO_SINKS;

import android.content.Context;

import androidx.mediarouter.media.MediaRouteSelector;
import androidx.mediarouter.media.MediaRouter;

import com.google.android.gms.cast.framework.CastContext;
import com.google.android.gms.cast.framework.CastSession;
import com.google.android.gms.cast.framework.SessionManager;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.components.media_router.MediaRoute;
import org.chromium.components.media_router.MediaRouteManager;
import org.chromium.components.media_router.MediaRouterClient;
import org.chromium.components.media_router.MediaSink;
import org.chromium.components.media_router.MediaSource;
import org.chromium.components.media_router.TestMediaRouterClient;

import java.util.ArrayList;
import java.util.List;

/** Robolectric tests for CafBaseMediaRouteProvider. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(
        shadows = {ShadowMediaRouter.class, ShadowCastContext.class, ShadowLooper.class},
        // Required to mock final.
        instrumentedPackages = {"androidx.mediarouter.media.MediaRouteSelector"})
public class CafBaseMediaRouteProviderTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    private Context mContext;
    private TestMRP mProvider;
    private MediaRouterTestHelper mMediaRouterHelper;
    private MediaRouter mMediaRouter;
    @Mock private MediaRouteManager mManager;
    @Mock private CastContext mCastContext;
    @Mock private CastSession mCastSession;
    @Mock private SessionManager mSessionManager;
    @Mock private BaseSessionController mSessionController;

    @Before
    public void setUp() {
        mContext = RuntimeEnvironment.getApplication();
        mMediaRouterHelper = new MediaRouterTestHelper();
        MediaRouterClient.setInstance(new TestMediaRouterClient());
        ShadowCastContext.setInstance(mCastContext);
        mMediaRouter = MediaRouter.getInstance(mContext);
        mProvider = spy(new TestMRP(mMediaRouter, mManager));
        doReturn(mSessionController).when(mProvider).sessionController();
        doReturn(mSessionManager).when(mCastContext).getSessionManager();
    }

    @Test
    public void testOnSinksReceived() {
        List<MediaSink> sinks = new ArrayList<>();
        sinks.add(mock(MediaSink.class));
        sinks.add(mock(MediaSink.class));

        mProvider.onSinksReceived("source-id", sinks);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mManager).onSinksReceived("source-id", mProvider, sinks);
    }

    @Test
    public void testSupportsSource() {
        // Source unsupported.
        doReturn(null).when(mProvider).getSourceFromId(any(String.class));
        assertFalse(mProvider.supportsSource("source-id"));

        // Source supported.
        doReturn(mock(MediaSource.class)).when(mProvider).getSourceFromId(any(String.class));
        assertTrue(mProvider.supportsSource("source-id"));
    }

    @Test
    public void testStartObservingMediaSinks_unsupportedSource() {
        doReturn(null).when(mProvider).getSourceFromId(any(String.class));

        mProvider.startObservingMediaSinks("source-id", "origin");
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mManager).onSinksReceived("source-id", mProvider, NO_SINKS);
        verify(mMediaRouterHelper.getShadowImpl(), never())
                .addCallback(
                        any(MediaRouteSelector.class), any(MediaRouter.Callback.class), anyInt());
        assertTrue(mProvider.mDiscoveryCallbacks.isEmpty());
    }

    @Test
    public void testStartObservingMediaSinks_invalidSelector() {
        MediaSource mockSource = mock(MediaSource.class);
        doReturn(mockSource).when(mProvider).getSourceFromId(any(String.class));
        doReturn(null).when(mockSource).buildRouteSelector();

        mProvider.startObservingMediaSinks("source-id", "origin");
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mManager).onSinksReceived("source-id", mProvider, NO_SINKS);
        verify(mMediaRouterHelper.getShadowImpl(), never())
                .addCallback(
                        any(MediaRouteSelector.class), any(MediaRouter.Callback.class), anyInt());
        assertTrue(mProvider.mDiscoveryCallbacks.isEmpty());
    }

    @Test
    @SuppressWarnings("unchecked")
    public void testStartObservingMediaSinks_twoDifferentAppIds() {
        MediaSource mockSource1 = mock(MediaSource.class);
        MediaSource mockSource2 = mock(MediaSource.class);
        MediaRouteSelector mockSelector1 = mock(MediaRouteSelector.class);
        MediaRouteSelector mockSelector2 = mock(MediaRouteSelector.class);
        prepareMediaSource(mockSource1, mockSelector1, "source-id-1", "app-id-1");
        prepareMediaSource(mockSource2, mockSelector2, "source-id-2", "app-id-2");

        mProvider.startObservingMediaSinks("source-id-1", "origin");
        mProvider.startObservingMediaSinks("source-id-2", "origin");
        RobolectricUtil.runAllBackgroundAndUi();
        RobolectricUtil.runAllBackgroundAndUi();

        // Empty devices are published while the callbacks are constructed.
        verify(mManager).onSinksReceived(eq("source-id-1"), eq(mProvider), eq(NO_SINKS));
        verify(mManager).onSinksReceived(eq("source-id-2"), eq(mProvider), eq(NO_SINKS));
        verify(mMediaRouterHelper.getShadowImpl())
                .addCallback(
                        eq(mockSelector1),
                        any(MediaRouter.Callback.class),
                        eq(MediaRouter.CALLBACK_FLAG_REQUEST_DISCOVERY));
        verify(mMediaRouterHelper.getShadowImpl())
                .addCallback(
                        eq(mockSelector2),
                        any(MediaRouter.Callback.class),
                        eq(MediaRouter.CALLBACK_FLAG_REQUEST_DISCOVERY));

        assertEquals(2, mProvider.mDiscoveryCallbacks.size());
        assertTrue(mProvider.mDiscoveryCallbacks.containsKey("app-id-1"));
        assertTrue(mProvider.mDiscoveryCallbacks.containsKey("app-id-2"));

        // Add one route for source 1.
        MediaRouter.RouteInfo routeInfo = mock(MediaRouter.RouteInfo.class);
        doReturn(true).when(routeInfo).matchesSelector(any(MediaRouteSelector.class));
        mProvider.mDiscoveryCallbacks.get("app-id-1").onRouteAdded(mMediaRouter, routeInfo);
        RobolectricUtil.runAllBackgroundAndUi();

        ArgumentCaptor<List<MediaSink>> sinksCaptor = ArgumentCaptor.forClass(List.class);

        verify(mManager, times(2))
                .onSinksReceived(eq("source-id-1"), eq(mProvider), sinksCaptor.capture());
        assertEquals(1, sinksCaptor.getAllValues().get(1).size());
    }

    @Test
    @SuppressWarnings("unchecked")
    public void testStartObservingMediaSinks_twoSameAppIds() {
        MediaSource mockSource1 = mock(MediaSource.class);
        MediaSource mockSource2 = mock(MediaSource.class);
        MediaRouteSelector mockSelector1 = mock(MediaRouteSelector.class);
        MediaRouteSelector mockSelector2 = mock(MediaRouteSelector.class);
        prepareMediaSource(mockSource1, mockSelector1, "source-id-1", "app-id-1");
        prepareMediaSource(mockSource2, mockSelector2, "source-id-2", "app-id-1");

        mProvider.startObservingMediaSinks("source-id-1", "origin");
        mProvider.startObservingMediaSinks("source-id-2", "origin");
        RobolectricUtil.runAllBackgroundAndUi();
        RobolectricUtil.runAllBackgroundAndUi();

        // Empty devices are published while the callbacks are constructed.
        verify(mManager).onSinksReceived(eq("source-id-1"), eq(mProvider), eq(NO_SINKS));
        verify(mManager).onSinksReceived(eq("source-id-2"), eq(mProvider), eq(NO_SINKS));
        verify(mMediaRouterHelper.getShadowImpl())
                .addCallback(
                        eq(mockSelector1),
                        any(MediaRouter.Callback.class),
                        eq(MediaRouter.CALLBACK_FLAG_REQUEST_DISCOVERY));

        assertEquals(1, mProvider.mDiscoveryCallbacks.size());
        assertTrue(mProvider.mDiscoveryCallbacks.containsKey("app-id-1"));

        // Add one route for source 1.
        MediaRouter.RouteInfo routeInfo = mock(MediaRouter.RouteInfo.class);
        doReturn(true).when(routeInfo).matchesSelector(any(MediaRouteSelector.class));
        mProvider.mDiscoveryCallbacks.get("app-id-1").onRouteAdded(mMediaRouter, routeInfo);
        RobolectricUtil.runAllBackgroundAndUi();

        ArgumentCaptor<List<MediaSink>> sinksCaptor = ArgumentCaptor.forClass(List.class);

        verify(mManager, times(2))
                .onSinksReceived(eq("source-id-1"), eq(mProvider), sinksCaptor.capture());
        assertEquals(1, sinksCaptor.getAllValues().get(1).size());

        sinksCaptor = ArgumentCaptor.forClass(List.class);

        verify(mManager, times(2))
                .onSinksReceived(eq("source-id-2"), eq(mProvider), sinksCaptor.capture());
        assertEquals(1, sinksCaptor.getAllValues().get(1).size());
    }

    @Test
    @SuppressWarnings("unchecked")
    public void testStartObservingMediaSinks_hasMatchingRouteOnStart() {
        doReturn(true)
                .when(mMediaRouterHelper.getCastRoute())
                .matchesSelector(any(MediaRouteSelector.class));
        MediaSource mockSource = mock(MediaSource.class);
        MediaRouteSelector mockSelector = mock(MediaRouteSelector.class);
        prepareMediaSource(mockSource, mockSelector, "source-id", "app-id");

        mProvider.startObservingMediaSinks("source-id", "origin");
        RobolectricUtil.runAllBackgroundAndUi();

        // Existing devices that match the selector should be published upon start observing.
        ArgumentCaptor<List<MediaSink>> sinksCaptor = ArgumentCaptor.forClass(List.class);
        verify(mManager).onSinksReceived(eq("source-id"), eq(mProvider), sinksCaptor.capture());
        assertEquals(1, sinksCaptor.getValue().size());
    }

    @Test
    public void testStopObservingMediaSinks() {
        MediaSource mockSource1 = mock(MediaSource.class);
        MediaSource mockSource2 = mock(MediaSource.class);
        MediaRouteSelector mockSelector1 = mock(MediaRouteSelector.class);
        MediaRouteSelector mockSelector2 = mock(MediaRouteSelector.class);
        prepareMediaSource(mockSource1, mockSelector1, "source-id-1", "app-id-1");
        prepareMediaSource(mockSource2, mockSelector2, "source-id-2", "app-id-1");

        mProvider.startObservingMediaSinks("source-id-1", "origin");
        mProvider.startObservingMediaSinks("source-id-2", "origin");
        mProvider.stopObservingMediaSinks("source-id-1");

        verify(mMediaRouterHelper.getShadowImpl(), never())
                .removeCallback(any(MediaRouter.Callback.class));
        assertEquals(1, mProvider.mDiscoveryCallbacks.size());

        mProvider.stopObservingMediaSinks("source-id-2");

        verify(mMediaRouterHelper.getShadowImpl()).removeCallback(any(MediaRouter.Callback.class));
        assertTrue(mProvider.mDiscoveryCallbacks.isEmpty());
    }

    @Test
    public void testOnLocalNetworkPermissionGranted_reRegistersWithRequestDiscoveryFlag() {
        MediaSource mockSource = mock(MediaSource.class);
        MediaRouteSelector mockSelector = mock(MediaRouteSelector.class);
        prepareMediaSource(mockSource, mockSelector, "source-id-1", "app-id-1");

        mProvider.startObservingMediaSinks("source-id-1", "origin");
        RobolectricUtil.runAllBackgroundAndUi();

        mProvider.onLocalNetworkPermissionGranted();

        verify(mMediaRouterHelper.getShadowImpl()).removeCallback(any(MediaRouter.Callback.class));
        verify(mMediaRouterHelper.getShadowImpl(), times(2))
                .addCallback(
                        eq(mockSelector),
                        any(MediaRouter.Callback.class),
                        eq(MediaRouter.CALLBACK_FLAG_REQUEST_DISCOVERY));
    }

    @Test
    public void testCreateRoute() {
        InOrder inOrder = inOrder(mSessionManager, mSessionController, mManager);
        MediaSource mockSource = mock(MediaSource.class);
        doReturn(mockSource).when(mProvider).getSourceFromId("source-id");

        // Normal case.
        mProvider.createRoute("source-id", "cast-route", "presentation-id", "origin", 1, false, 1);

        inOrder.verify(mSessionManager).addSessionManagerListener(mProvider, CastSession.class);
        inOrder.verify(mSessionController).requestSessionLaunch();
        CreateRouteRequestInfo pendingCreateRouteRequestInfo =
                mProvider.getPendingCreateRouteRequestInfo();
        assertEquals(pendingCreateRouteRequestInfo.getMediaSource(), mockSource);
        assertEquals("cast-route", pendingCreateRouteRequestInfo.sink.getId());
        assertEquals("presentation-id", pendingCreateRouteRequestInfo.presentationId);
        assertEquals("origin", pendingCreateRouteRequestInfo.origin);
        assertEquals(1, pendingCreateRouteRequestInfo.tabId);
        assertEquals(false, pendingCreateRouteRequestInfo.isOffTheRecord);
        assertEquals(1, pendingCreateRouteRequestInfo.nativeRequestId);
        assertEquals(pendingCreateRouteRequestInfo.routeInfo, mMediaRouterHelper.getCastRoute());

        // Second request cancels the first request.
        mProvider.createRoute(
                "source-id", "other-cast-route", "presentation-id-2", "origin-2", 2, true, 2);

        inOrder.verify(mManager).onCreateRouteRequestError(eq("Request replaced"), eq(1));
        inOrder.verify(mSessionManager).addSessionManagerListener(mProvider, CastSession.class);
        inOrder.verify(mSessionController).requestSessionLaunch();
        pendingCreateRouteRequestInfo = mProvider.getPendingCreateRouteRequestInfo();
        assertEquals(pendingCreateRouteRequestInfo.getMediaSource(), mockSource);
        assertEquals("other-cast-route", pendingCreateRouteRequestInfo.sink.getId());
        assertEquals("presentation-id-2", pendingCreateRouteRequestInfo.presentationId);
        assertEquals("origin-2", pendingCreateRouteRequestInfo.origin);
        assertEquals(2, pendingCreateRouteRequestInfo.tabId);
        assertEquals(true, pendingCreateRouteRequestInfo.isOffTheRecord);
        assertEquals(2, pendingCreateRouteRequestInfo.nativeRequestId);
        assertEquals(
                pendingCreateRouteRequestInfo.routeInfo, mMediaRouterHelper.getOtherCastRoute());

        // A new request ends the current session if there's any.
        doReturn(true).when(mSessionController).isConnected();
        mProvider.createRoute("source-id", "cast-route", "presentation-id", "origin", 1, false, 1);
        inOrder.verify(mSessionController).endSession();
        inOrder.verify(mSessionManager).addSessionManagerListener(mProvider, CastSession.class);
        inOrder.verify(mSessionController).requestSessionLaunch();
    }

    @Test
    public void testCreateRoute_invalidRequest() {
        InOrder inOrder = inOrder(mSessionManager, mSessionController, mManager);
        MediaSource mockSource = mock(MediaSource.class);
        doReturn(mockSource).when(mProvider).getSourceFromId("source-id");

        // Invalid sink.
        mProvider.createRoute(
                "source-id", "invalid-route", "presentation-id", "origin", 1, false, 1);
        inOrder.verify(mManager).onCreateRouteRequestError("No sink", 1);

        // Invalid source.
        doReturn(null).when(mProvider).getSourceFromId(anyString());
        mProvider.createRoute("source-id", "cast-route", "presentation-id", "origin", 1, false, 1);
        inOrder.verify(mManager).onCreateRouteRequestError("Unsupported source URL", 1);
    }

    @Test
    public void testCloseRoute() {
        InOrder inOrder = inOrder(mSessionController);
        MediaRoute route = new MediaRoute("sink-id", "source-id", "presentation-id");

        // Normal case.
        mProvider.addRoute(route, "origin", 1, 1, false);
        doReturn(true).when(mSessionController).isConnected();
        mProvider.closeRoute(route.id);
        inOrder.verify(mSessionController).endSession();
        assertContainsRoutes(route);

        // Route doesn't exist.
        mProvider.closeRoute("other-route");
        inOrder.verify(mSessionController, never()).endSession();
        assertContainsRoutes(route);

        // No session.
        doReturn(false).when(mSessionController).isConnected();
        mProvider.closeRoute(route.id);
        inOrder.verify(mSessionController, never()).endSession();
        assertContainsRoutes(/* no route */ );
    }

    @Test
    public void testDetachRoute() {
        InOrder inOrder = inOrder(mSessionController);
        MediaRoute route = new MediaRoute("sink-id", "source-id", "presentation-id");

        mProvider.addRoute(route, "origin", 1, 1, false);
        mProvider.detachRoute(route.id);
        assertContainsRoutes(/* no route */ );
    }

    @Test
    public void testOnSessionStartFailed() {
        InOrder inOrder = inOrder(mProvider, mManager);
        MediaSource mockSource = mock(MediaSource.class);
        doReturn(mockSource).when(mProvider).getSourceFromId("source-id");

        // Request to create a session.
        mProvider.createRoute("source-id", "cast-route", "presentation-id", "origin", 1, false, 1);
        inOrder.verify(mManager, never()).onCreateRouteRequestError(anyString(), anyInt());

        // Session start failed.
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "MediaRouter.AndroidCaf.SessionStartError", 2004);
        mProvider.onSessionStartFailed(mCastSession, 2004);
        histogramWatcher.assertExpected();

        inOrder.verify(mProvider).removeAllRoutes("Launch error");
        inOrder.verify(mManager).onCreateRouteRequestError("Launch error", 1);
        verify(mSessionManager, times(1))
                .removeSessionManagerListener(mProvider, CastSession.class);
        verify(mSessionController, times(1)).clearRouteCreationInfo();

        // Subsequent teardown should not end an unrelated session or re-remove the listener.
        mProvider.teardown();
        verify(mSessionController, never()).endSession();
        verify(mSessionManager, times(1))
                .removeSessionManagerListener(mProvider, CastSession.class);
    }

    @Test
    public void testOnSessionStarted() {
        InOrder inOrder = inOrder(mSessionController);
        MediaSource mockSource = mock(MediaSource.class);
        doReturn(mockSource).when(mProvider).getSourceFromId("source-id");
        doReturn("source-id").when(mockSource).getSourceId();
        doReturn(mCastSession).when(mSessionManager).getCurrentCastSession();

        // Request to create a session.
        mProvider.createRoute("source-id", "cast-route", "presentation-id", "origin", 1, false, 1);

        // Session started.
        mProvider.onSessionStarted(mCastSession, "session-id");

        inOrder.verify(mSessionController).attachToCastSession(mCastSession);
        inOrder.verify(mSessionController).onSessionStarted();
        assertEquals(1, mProvider.mRoutes.size());

        MediaRoute route = (MediaRoute) mProvider.mRoutes.values().toArray()[0];
        assertEquals("cast-route", route.sinkId);
        assertEquals("source-id", route.getSourceId());
        assertEquals("presentation-id", route.presentationId);
        assertNull(mProvider.getPendingCreateRouteRequestInfo());
    }

    @Test
    public void testOnSessionStarted_nonCurrentSession() {
        CastSession otherCastSession = mock(CastSession.class);

        InOrder inOrder = inOrder(mSessionController);
        MediaSource mockSource = mock(MediaSource.class);
        doReturn(mockSource).when(mProvider).getSourceFromId("source-id");
        doReturn("source-id").when(mockSource).getSourceId();
        doReturn(otherCastSession).when(mSessionManager).getCurrentCastSession();

        // Request to create a session.
        mProvider.createRoute("source-id", "cast-route", "presentation-id", "origin", 1, false, 1);

        // Session started.
        mProvider.onSessionStarted(mCastSession, "session-id");

        inOrder.verify(mSessionController, never()).attachToCastSession(mCastSession);
        inOrder.verify(mSessionController, never()).onSessionStarted();
        assertTrue(mProvider.mRoutes.isEmpty());
    }

    @Test
    public void testOnSessionStarted_twiceForSameSession() {
        InOrder inOrder = inOrder(mSessionController);
        MediaSource mockSource = mock(MediaSource.class);
        doReturn(mockSource).when(mProvider).getSourceFromId("source-id");
        doReturn("source-id").when(mockSource).getSourceId();
        doReturn(mCastSession).when(mSessionManager).getCurrentCastSession();

        // Request to create a session.
        mProvider.createRoute("source-id", "cast-route", "presentation-id", "origin", 1, false, 1);

        // Session started.
        mProvider.onSessionStarted(mCastSession, "session-id");

        inOrder.verify(mSessionController).attachToCastSession(mCastSession);
        inOrder.verify(mSessionController).onSessionStarted();
        assertEquals(1, mProvider.mRoutes.size());

        MediaRoute route = (MediaRoute) mProvider.mRoutes.values().toArray()[0];
        assertEquals("cast-route", route.sinkId);
        assertEquals("source-id", route.getSourceId());
        assertEquals("presentation-id", route.presentationId);
        assertNull(mProvider.getPendingCreateRouteRequestInfo());

        // Same session started for the second time.
        mProvider.onSessionStarted(mCastSession, "session-id");

        inOrder.verify(mSessionController, never()).attachToCastSession(mCastSession);
        inOrder.verify(mSessionController, never()).onSessionStarted();
        assertEquals(1, mProvider.mRoutes.size());

        route = (MediaRoute) mProvider.mRoutes.values().toArray()[0];
        assertEquals("cast-route", route.sinkId);
        assertEquals("source-id", route.getSourceId());
        assertEquals("presentation-id", route.presentationId);
        assertNull(mProvider.getPendingCreateRouteRequestInfo());
    }

    @Test
    public void testOnSessionStarted_reentrantCloseRouteEndsSession() {
        MediaSource mockSource = mock(MediaSource.class);
        doReturn(mockSource).when(mProvider).getSourceFromId("source-id");
        doReturn("source-id").when(mockSource).getSourceId();
        doReturn(mCastSession).when(mSessionManager).getCurrentCastSession();
        doAnswer(
                        invocation -> {
                            doReturn(true).when(mSessionController).isConnected();
                            return null;
                        })
                .when(mSessionController)
                .attachToCastSession(any(CastSession.class));
        doAnswer(
                        invocation -> {
                            mProvider.closeRoute(invocation.getArgument(0));
                            return null;
                        })
                .when(mManager)
                .onRouteCreated(anyString(), anyString(), anyInt(), eq(mProvider), anyBoolean());
        doAnswer(
                        invocation -> {
                            mProvider.onSessionEnded(mCastSession, 0);
                            return null;
                        })
                .when(mSessionController)
                .endSession();

        InOrder inOrder =
                inOrder(
                        mSessionController,
                        mProvider,
                        mSessionManager,
                        mMediaRouterHelper.getShadowImpl());

        mProvider.createRoute("source-id", "cast-route", "presentation-id", "origin", 1, false, 1);
        mProvider.onSessionStarted(mCastSession, "session-id");

        inOrder.verify(mSessionController).endSession();
        verifySessionEnd(inOrder);
        verify(mManager).onRouteTerminated(anyString());
        assertTrue(mProvider.mRoutes.isEmpty());
        assertNull(mProvider.getPendingCreateRouteRequestInfo());
    }

    @Test
    public void testOnSessionResumed() {
        mProvider.onSessionResumed(mCastSession, true);

        verify(mSessionController).attachToCastSession(mCastSession);
    }

    @Test
    public void testOnSessionEnding() {
        InOrder inOrder =
                inOrder(
                        mSessionController,
                        mProvider,
                        mSessionManager,
                        mMediaRouterHelper.getShadowImpl());

        mProvider.onSessionEnding(mCastSession);

        verifySessionEnd(inOrder);
    }

    @Test
    public void testOnSessionEnding_hasPendingRequest() {
        // If there's a pending request, then the session ending event comes from ending the
        // previous session.
        InOrder inOrder =
                inOrder(
                        mSessionController,
                        mProvider,
                        mSessionManager,
                        mMediaRouterHelper.getShadowImpl());

        MediaSource mockSource = mock(MediaSource.class);
        doReturn(mockSource).when(mProvider).getSourceFromId("source-id");
        doReturn("source-id").when(mockSource).getSourceId();

        // Request to create a session.
        mProvider.createRoute("source-id", "cast-route", "presentation-id", "origin", 1, false, 1);

        // Simulate a session is ending.
        mProvider.onSessionEnding(mCastSession);

        verifySessionNeverEnd(inOrder);
    }

    @Test
    public void testOnSessionEnded() {
        InOrder inOrder =
                inOrder(
                        mSessionController,
                        mProvider,
                        mSessionManager,
                        mMediaRouterHelper.getShadowImpl());

        mProvider.onSessionEnded(mCastSession, 0);

        verifySessionEnd(inOrder);
    }

    @Test
    public void testOnSessionEnded_hasPendingRequest() {
        // If there's a pending request, then the session ending event comes from ending the
        // previous session.
        InOrder inOrder =
                inOrder(
                        mSessionController,
                        mProvider,
                        mSessionManager,
                        mMediaRouterHelper.getShadowImpl());

        MediaSource mockSource = mock(MediaSource.class);
        doReturn(mockSource).when(mProvider).getSourceFromId("source-id");
        doReturn("source-id").when(mockSource).getSourceId();

        // Request to create a session.
        mProvider.createRoute("source-id", "cast-route", "presentation-id", "origin", 1, false, 1);

        // Simulate a session has ended.
        mProvider.onSessionEnded(mCastSession, 0);

        verifySessionNeverEnd(inOrder);
    }

    @Test
    public void testOnSessionSuspended() {
        mProvider.onSessionSuspended(mCastSession, 0);

        verify(mSessionController).detachFromCastSession();
    }

    @Test
    public void testAddRoute() {
        InOrder inOrder = inOrder(mManager);

        MediaRoute route1 = new MediaRoute("sink-id-1", "source-id-1", "presentation-id-1");
        MediaRoute route2 = new MediaRoute("sink-id-2", "source-id-2", "presentation-id-2");

        // Add the first route.
        mProvider.addRoute(route1, "origin-1", 1, 1, false);
        assertContainsRoutes(route1);
        inOrder.verify(mManager).onRouteCreated(route1.id, "sink-id-1", 1, mProvider, false);

        // Add the second route.
        mProvider.addRoute(route2, "origin-2", 2, 2, true);
        assertContainsRoutes(route1, route2);
        inOrder.verify(mManager).onRouteCreated(route2.id, "sink-id-2", 2, mProvider, true);

        // Add a duplicate route. This should never happen but the manager should be notified just
        // to be safe.
        mProvider.addRoute(route1, "origin-1", 3, 3, false);
        assertContainsRoutes(route1, route2);
        inOrder.verify(mManager).onRouteCreated(route1.id, "sink-id-1", 3, mProvider, false);
    }

    @Test
    public void testRemoveRoute() {
        InOrder inOrder = inOrder(mManager);

        MediaRoute route1 = new MediaRoute("sink-id-1", "source-id-1", "presentation-id-1");
        MediaRoute route2 = new MediaRoute("sink-id-2", "source-id-2", "presentation-id-2");

        mProvider.addRoute(route1, "origin-1", 1, 1, false);
        mProvider.addRoute(route2, "origin-2", 2, 2, true);

        // Remove the first route.
        mProvider.removeRoute(route1.id, "error 1");
        assertContainsRoutes(route2);
        inOrder.verify(mManager).onRouteClosed(route1.id, "error 1");

        // Remove the second route.
        mProvider.removeRoute(route2.id, "error 2");
        assertContainsRoutes(/* no route */ );
        inOrder.verify(mManager).onRouteClosed(route2.id, "error 2");

        // Remove a duplicate route. This should never happen but the manager should be notified
        // just to be safe.
        mProvider.removeRoute(route1.id, "error 3");
        assertContainsRoutes(/* no route */ );
        inOrder.verify(mManager).onRouteClosed(route1.id, "error 3");
    }

    @Test
    public void testRemoveAllRoutes() {
        MediaRoute route1 = new MediaRoute("sink-id-1", "source-id-1", "presentation-id-1");
        MediaRoute route2 = new MediaRoute("sink-id-2", "source-id-2", "presentation-id-2");

        mProvider.addRoute(route1, "origin-1", 1, 1, false);
        mProvider.addRoute(route2, "origin-2", 2, 2, true);

        mProvider.removeAllRoutes("error");

        assertContainsRoutes(/* no route */ );
        verify(mManager).onRouteClosed(route1.id, "error");
        verify(mManager).onRouteClosed(route2.id, "error");
    }

    @Test
    public void testTerminateAllRoutes() {
        MediaRoute route1 = new MediaRoute("sink-id-1", "source-id-1", "presentation-id-1");
        MediaRoute route2 = new MediaRoute("sink-id-2", "source-id-2", "presentation-id-2");

        mProvider.addRoute(route1, "origin-1", 1, 1, false);
        mProvider.addRoute(route2, "origin-2", 2, 2, true);

        mProvider.terminateAllRoutes();

        assertContainsRoutes(/* no route */ );
        verify(mManager).onRouteTerminated(route1.id);
        verify(mManager).onRouteTerminated(route2.id);
        verify(mManager, never()).onRouteClosed(eq(route1.id), anyString());
    }

    @Test
    public void testTeardown_activeSessionAfterDetachRoute() {
        MediaSource mockSource = mock(MediaSource.class);
        MediaRouteSelector mockSelector = mock(MediaRouteSelector.class);
        prepareMediaSource(mockSource, mockSelector, "source-id", "app-id");
        doReturn("source-id").when(mockSource).getSourceId();

        // Register a discovery callback and start an off-the-record Cast session.
        mProvider.startObservingMediaSinks("source-id", "https://incognito-secret.example");
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(1, mProvider.mDiscoveryCallbacks.size());
        MediaRouter.Callback discoveryCallback = mProvider.mDiscoveryCallbacks.get("app-id");

        startOffTheRecordSession();
        doReturn(true).when(mSessionController).isConnected();
        doReturn(mCastSession).when(mSessionController).getSession();

        // Closing the Incognito tab detaches the route without ending the Cast session.
        assertEquals(1, mProvider.mRoutes.size());
        String routeId = mProvider.mRoutes.keySet().iterator().next();
        mProvider.detachRoute(routeId);
        assertTrue(mProvider.mRoutes.isEmpty());

        InOrder inOrder =
                inOrder(
                        mSessionController,
                        mProvider,
                        mSessionManager,
                        mMediaRouterHelper.getShadowImpl());

        mProvider.teardown();

        inOrder.verify(mMediaRouterHelper.getShadowImpl()).removeCallback(discoveryCallback);
        verifyTeardownSessionEnd(inOrder);
        assertTrue(mProvider.mDiscoveryCallbacks.isEmpty());
        assertNull(mProvider.getPendingCreateRouteRequestInfo());
    }

    @Test
    public void testTeardown_suspendedSessionEndsSessionAndCleansUp() {
        startOffTheRecordSession();

        // Suspend detaches the CastSession so getSession() is null and isConnected() is false.
        mProvider.onSessionSuspended(mCastSession, 0);
        doReturn(false).when(mSessionController).isConnected();
        doReturn(null).when(mSessionController).getSession();

        InOrder inOrder =
                inOrder(
                        mSessionController,
                        mProvider,
                        mSessionManager,
                        mMediaRouterHelper.getShadowImpl());

        mProvider.teardown();

        verifyTeardownSessionEnd(inOrder);
    }

    @Test
    public void testCreateRoute_endsSuspendedSession() {
        startOffTheRecordSession();

        mProvider.onSessionSuspended(mCastSession, 0);
        doReturn(false).when(mSessionController).isConnected();
        doReturn(null).when(mSessionController).getSession();

        InOrder inOrder =
                inOrder(
                        mSessionController,
                        mProvider,
                        mSessionManager,
                        mMediaRouterHelper.getShadowImpl());

        mProvider.createRoute(
                "source-id", "cast-route", "presentation-id-2", "origin", 2, false, 2);

        inOrder.verify(mSessionController).endSession();
        verifySessionEnd(inOrder);
    }

    @Test
    public void testTeardown_pendingCreateRouteRequest() {
        createOffTheRecordRoute();
        assertEquals(
                "https://incognito-secret.example",
                mProvider.getPendingCreateRouteRequestInfo().origin);

        InOrder inOrder =
                inOrder(
                        mSessionController,
                        mProvider,
                        mSessionManager,
                        mMediaRouterHelper.getShadowImpl());

        mProvider.teardown();

        assertNull(mProvider.getPendingCreateRouteRequestInfo());
        verifyTeardownSessionEnd(inOrder);
    }

    @Test
    public void testTeardown_idleProviderDoesNotEndGlobalSession() {
        MediaSource mockSource = mock(MediaSource.class);
        MediaRouteSelector mockSelector = mock(MediaRouteSelector.class);
        prepareMediaSource(mockSource, mockSelector, "source-id", "app-id");

        mProvider.startObservingMediaSinks("source-id", "origin");
        RobolectricUtil.runAllBackgroundAndUi();
        MediaRouter.Callback discoveryCallback = mProvider.mDiscoveryCallbacks.get("app-id");

        mProvider.teardown();

        verify(mMediaRouterHelper.getShadowImpl()).removeCallback(discoveryCallback);
        assertTrue(mProvider.mDiscoveryCallbacks.isEmpty());
        verify(mSessionController, never()).endSession();
        verify(mSessionController).clearRouteCreationInfo();
        verify(mMediaRouterHelper.getShadowImpl(), never())
                .selectRoute(mMediaRouterHelper.getDefaultRoute());
        verify(mSessionManager, never())
                .removeSessionManagerListener(mProvider, CastSession.class);
    }

    @Test
    public void testTeardown_cancelsDeferredDiscoveryTask() {
        List<Runnable> deferredTasks = new ArrayList<>();
        MediaRouterClient.setInstance(
                new TestMediaRouterClient() {
                    @Override
                    public void addDeferredTask(Runnable deferredTask) {
                        deferredTasks.add(deferredTask);
                    }
                });

        MediaSource mockSource = mock(MediaSource.class);
        MediaRouteSelector mockSelector = mock(MediaRouteSelector.class);
        prepareMediaSource(mockSource, mockSelector, "source-id", "app-id");

        mProvider.startObservingMediaSinks("source-id", "origin");
        assertEquals(1, deferredTasks.size());

        mProvider.teardown();
        deferredTasks.get(0).run();
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(mProvider.mDiscoveryCallbacks.isEmpty());
        verify(mMediaRouterHelper.getShadowImpl(), never())
                .addCallback(
                        any(MediaRouteSelector.class), any(MediaRouter.Callback.class), anyInt());
    }

    private void createOffTheRecordRoute() {
        if (mProvider.getSourceFromId("source-id") == null) {
            MediaSource mockSource = mock(MediaSource.class);
            doReturn(mockSource).when(mProvider).getSourceFromId("source-id");
            doReturn("source-id").when(mockSource).getSourceId();
        }
        mProvider.createRoute(
                "source-id",
                "cast-route",
                "presentation-id",
                "https://incognito-secret.example",
                1,
                /* isOffTheRecord= */ true,
                1);
    }

    private void startOffTheRecordSession() {
        createOffTheRecordRoute();
        doReturn(mCastSession).when(mSessionManager).getCurrentCastSession();
        mProvider.onSessionStarted(mCastSession, "session-id");
    }

    private void verifyTeardownSessionEnd(InOrder inOrder) {
        inOrder.verify(mSessionManager).removeSessionManagerListener(mProvider, CastSession.class);
        inOrder.verify(mSessionController).endSession();
        inOrder.verify(mSessionController).onSessionEnded();
        inOrder.verify(mSessionController).detachFromCastSession();
        inOrder.verify(mMediaRouterHelper.getShadowImpl())
                .selectRoute(mMediaRouterHelper.getDefaultRoute());
        inOrder.verify(mProvider).terminateAllRoutes();
    }

    private void prepareMediaSource(
            MediaSource source, MediaRouteSelector selector, String sourceId, String appId) {
        doReturn(source).when(mProvider).getSourceFromId(sourceId);
        doReturn(appId).when(source).getApplicationId();
        doReturn(selector).when(source).buildRouteSelector();
    }

    private void verifySessionEnd(InOrder inOrder) {
        inOrder.verify(mSessionController).onSessionEnded();
        inOrder.verify(mSessionController).detachFromCastSession();
        inOrder.verify(mMediaRouterHelper.getShadowImpl())
                .selectRoute(mMediaRouterHelper.getDefaultRoute());
        inOrder.verify(mProvider).terminateAllRoutes();
        inOrder.verify(mSessionManager).removeSessionManagerListener(mProvider, CastSession.class);
    }

    private void verifySessionNeverEnd(InOrder inOrder) {
        inOrder.verify(mSessionController, never()).onSessionEnded();
        inOrder.verify(mSessionController, never()).detachFromCastSession();
        inOrder.verify(mMediaRouterHelper.getShadowImpl(), never())
                .selectRoute(mMediaRouterHelper.getDefaultRoute());
        inOrder.verify(mProvider, never()).terminateAllRoutes();
        inOrder.verify(mSessionManager, never())
                .removeSessionManagerListener(mProvider, CastSession.class);
    }

    private void assertContainsRoutes(MediaRoute... routes) {
        assertEquals(mProvider.mRoutes.size(), routes.length);

        for (MediaRoute route : routes) {
            assertEquals(mProvider.mRoutes.get(route.id), route);
        }
    }

    private static class TestMRP extends CafBaseMediaRouteProvider {
        public TestMRP(MediaRouter androidMediaRouter, MediaRouteManager manager) {
            super(androidMediaRouter, manager);
        }

        @Override
        public MediaSource getSourceFromId(String sourceId) {
            return null;
        }

        @Override
        public BaseSessionController sessionController() {
            return null;
        }

        @Override
        public void sendStringMessage(String routeId, String message) {}

        @Override
        public void joinRoute(
                String routeId,
                String presentationId,
                String origin,
                int tabId,
                int nativeRequestId) {}
    }
}
