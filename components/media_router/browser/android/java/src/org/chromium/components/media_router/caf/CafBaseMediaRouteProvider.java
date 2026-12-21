// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.media_router.caf;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.os.Handler;

import androidx.mediarouter.media.MediaRouteSelector;
import androidx.mediarouter.media.MediaRouter;
import androidx.mediarouter.media.MediaRouter.RouteInfo;

import com.google.android.gms.cast.framework.CastSession;
import com.google.android.gms.cast.framework.SessionManagerListener;

import org.chromium.base.Log;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.media_router.DiscoveryCallback;
import org.chromium.components.media_router.DiscoveryDelegate;
import org.chromium.components.media_router.FlingingController;
import org.chromium.components.media_router.MediaRoute;
import org.chromium.components.media_router.MediaRouteManager;
import org.chromium.components.media_router.MediaRouteProvider;
import org.chromium.components.media_router.MediaRouteUmaRecorder;
import org.chromium.components.media_router.MediaRouterClient;
import org.chromium.components.media_router.MediaSink;
import org.chromium.components.media_router.MediaSource;

import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/** A base provider containing common implementation for CAF-based {@link MediaRouteProvider}s. */
@NullMarked
public abstract class CafBaseMediaRouteProvider
        implements MediaRouteProvider, DiscoveryDelegate, SessionManagerListener<CastSession> {
    private static final String TAG = "CafMR";

    protected static final List<MediaSink> NO_SINKS = Collections.emptyList();
    private final MediaRouter mAndroidMediaRouter;
    protected final MediaRouteManager mManager;
    protected final Map<String, DiscoveryCallback> mDiscoveryCallbacks = new HashMap<>();
    protected final Map<String, MediaRoute> mRoutes = new HashMap<>();
    protected Handler mHandler = new Handler();

    private @Nullable CreateRouteRequestInfo mPendingCreateRouteRequestInfo;
    private boolean mIsSessionManagerListenerRegistered;
    private boolean mHasActiveSession;

    protected CafBaseMediaRouteProvider(MediaRouter androidMediaRouter, MediaRouteManager manager) {
        mAndroidMediaRouter = androidMediaRouter;
        mManager = manager;
    }

    /**
     * Returns a {@link MediaSource} object constructed from {@code sourceId}, or null if the
     * derived class does not support the source.
     */
    protected abstract @Nullable MediaSource getSourceFromId(String sourceId);

    /** Forward the sinks back to the native counterpart. */
    private void onSinksReceivedInternal(String sourceId, List<MediaSink> sinks) {
        Log.d(TAG, "Reporting %d sinks for source: %s", sinks.size(), sourceId);
        mManager.onSinksReceived(sourceId, this, sinks);
    }

    /** {@link DiscoveryDelegate} implementation. */
    @Override
    public final void onSinksReceived(String sourceId, List<MediaSink> sinks) {
        Log.d(TAG, "Received %d sinks for sourceId: %s", sinks.size(), sourceId);
        mHandler.post(
                () -> {
                    onSinksReceivedInternal(sourceId, sinks);
                });
    }

    @Override
    public final boolean supportsSource(String sourceId) {
        return getSourceFromId(sourceId) != null;
    }

    @Override
    public final void startObservingMediaSinks(String sourceId, String origin) {
        Log.d(TAG, "startObservingMediaSinks: %s", sourceId);

        MediaSource source = getSourceFromId(sourceId);
        if (source == null) {
            // If the source is invalid or not supported by this provider, report no devices
            // available.
            onSinksReceived(sourceId, NO_SINKS);
            return;
        }

        String applicationId = source.getApplicationId();
        DiscoveryCallback callback = mDiscoveryCallbacks.get(applicationId);

        updateSessionMediaSourceIfNeeded(callback, source, origin);

        // No-op, if already monitoring the application for this source.
        if (callback != null) {
            callback.addSourceUrn(sourceId);
            return;
        }

        MediaRouteSelector routeSelector = source.buildRouteSelector();
        if (routeSelector == null) {
            // If the application invalid, report no devices available.
            onSinksReceived(sourceId, NO_SINKS);
            return;
        }

        // Construct a DiscoveryCallback and add it to mDiscoveryCallbacks so that we don't
        // create duplicate DiscoveryCallback for the same application id.
        callback = new DiscoveryCallback(sourceId, this, routeSelector);
        mDiscoveryCallbacks.put(applicationId, callback);

        // Use deferred task here because it's likely that we need to initialize the
        // GlobalMediaRouter, which is slow and might block the main thread.
        // More details in crbug.com/1368805.
        assumeNonNull(MediaRouterClient.getInstance())
                .addDeferredTask(
                        () -> {
                            DiscoveryCallback discoveryCallback =
                                    mDiscoveryCallbacks.get(applicationId);
                            if (discoveryCallback == null) {
                                return;
                            }

                            // Query Android media router for sinks that have been discovered and
                            // send sink updates to the browser.
                            List<MediaSink> knownSinks =
                                    getKnownSinksFromAndroidMediaRouter(routeSelector);
                            discoveryCallback.setAndUpdateSinks(knownSinks);
                            mAndroidMediaRouter.addCallback(
                                    routeSelector,
                                    discoveryCallback,
                                    MediaRouter.CALLBACK_FLAG_REQUEST_DISCOVERY);
                        });
    }

    @Override
    public final void stopObservingMediaSinks(String sourceId) {
        Log.d(TAG, "stopObservingMediaSinks: %s", sourceId);

        MediaSource source = getSourceFromId(sourceId);
        if (source == null) {
            return;
        }

        // No-op, if not monitoring the application for this source.
        String applicationId = source.getApplicationId();
        DiscoveryCallback callback = mDiscoveryCallbacks.get(applicationId);
        if (callback == null) {
            return;
        }

        callback.removeSourceUrn(sourceId);

        if (callback.isEmpty()) {
            mAndroidMediaRouter.removeCallback(callback);
            mDiscoveryCallbacks.remove(applicationId);
        }
    }

    @Override
    public void onLocalNetworkPermissionGranted() {
        for (DiscoveryCallback callback : mDiscoveryCallbacks.values()) {
            MediaRouteSelector routeSelector = callback.getRouteSelector();
            mAndroidMediaRouter.removeCallback(callback);
            List<MediaSink> knownSinks = getKnownSinksFromAndroidMediaRouter(routeSelector);
            callback.setAndUpdateSinks(knownSinks);
            mAndroidMediaRouter.addCallback(
                    routeSelector, callback, MediaRouter.CALLBACK_FLAG_REQUEST_DISCOVERY);
        }
    }

    @Override
    public final void createRoute(
            String sourceId,
            String sinkId,
            String presentationId,
            String origin,
            int tabId,
            boolean isOffTheRecord,
            int nativeRequestId) {
        Log.d(TAG, "createRoute");
        if (mHasActiveSession || sessionController().isConnected()) {
            // If there is an active session or a pending create route request, force end the
            // current session and clean up the routes (can't wait for session ending as the signal
            // might be delayed).
            sessionController().endSession();
            handleSessionEnd();
        }
        if (mPendingCreateRouteRequestInfo != null) {
            cancelPendingRequest("Request replaced");
        }

        MediaSink sink = MediaSink.fromSinkId(sinkId, mAndroidMediaRouter);
        if (sink == null) {
            mManager.onCreateRouteRequestError("No sink", nativeRequestId);
            return;
        }

        MediaSource source = getSourceFromId(sourceId);
        if (source == null) {
            mManager.onCreateRouteRequestError("Unsupported source URL", nativeRequestId);
            return;
        }

        MediaRouter.RouteInfo targetRouteInfo = null;
        for (MediaRouter.RouteInfo routeInfo : mAndroidMediaRouter.getRoutes()) {
            if (routeInfo.getId().equals(sink.getId())) {
                targetRouteInfo = routeInfo;
                break;
            }
        }
        if (targetRouteInfo == null) {
            mManager.onCreateRouteRequestError("The sink does not exist", nativeRequestId);
        }

        CastUtils.getCastContext()
                .getSessionManager()
                .addSessionManagerListener(this, CastSession.class);
        mIsSessionManagerListenerRegistered = true;

        mPendingCreateRouteRequestInfo =
                new CreateRouteRequestInfo(
                        source,
                        sink,
                        presentationId,
                        origin,
                        tabId,
                        isOffTheRecord,
                        nativeRequestId,
                        targetRouteInfo);

        sessionController().requestSessionLaunch();
    }

    @Override
    public void closeRoute(String routeId) {
        MediaRoute route = mRoutes.get(routeId);
        if (route == null) {
            return;
        }

        if (!hasSession()) {
            removeRoute(routeId, /* error= */ null);
            return;
        }

        // Don't remove the route while the session is still active. All the routes will be removed
        // upon session end.
        sessionController().endSession();
    }

    @Override
    public void detachRoute(String routeId) {
        removeRoute(routeId, /* error= */ null);
    }

    @Override
    public void teardown() {
        for (DiscoveryCallback callback : mDiscoveryCallbacks.values()) {
            mAndroidMediaRouter.removeCallback(callback);
        }
        mDiscoveryCallbacks.clear();
        mHandler.removeCallbacksAndMessages(null);

        boolean hadPendingRequest = mPendingCreateRouteRequestInfo != null;
        mPendingCreateRouteRequestInfo = null;

        // Unregister before endSession() so a synchronous onSessionEnding/onSessionEnded
        // callback from GMS does not re-enter handleSessionEnd().
        if (mIsSessionManagerListenerRegistered) {
            CastUtils.getCastContext()
                    .getSessionManager()
                    .removeSessionManagerListener(this, CastSession.class);
            mIsSessionManagerListenerRegistered = false;
        }

        if (mHasActiveSession
                || hasSession()
                || sessionController().getSession() != null
                || hadPendingRequest) {
            sessionController().endSession();
            handleSessionEnd(/* removeSessionManagerListener= */ false);
        } else {
            terminateAllRoutes();
            sessionController().clearRouteCreationInfo();
        }
    }

    ///////////////////////////////////////////////////////
    // SessionManagerListener implementation begin
    ///////////////////////////////////////////////////////

    @Override
    public final void onSessionStarting(CastSession session) {
        // The session is not connected yet at this point so this is no-op.
    }

    @Override
    public void onSessionStartFailed(CastSession session, int error) {
        MediaRouteUmaRecorder.recordCastSessionStartError(error);
        mHasActiveSession = false;
        removeAllRoutes("Launch error");
        cancelPendingRequest("Launch error");
        if (mIsSessionManagerListenerRegistered) {
            CastUtils.getCastContext()
                    .getSessionManager()
                    .removeSessionManagerListener(this, CastSession.class);
            mIsSessionManagerListenerRegistered = false;
        }
        sessionController().clearRouteCreationInfo();
    }

    @Override
    public void onSessionStarted(CastSession session, String sessionId) {
        Log.d(TAG, "onSessionStarted");

        if (session != CastUtils.getCastContext().getSessionManager().getCurrentCastSession()) {
            // Sometimes the session start signal might come in for an earlier launch request, which
            // should be ignored.
            return;
        }

        if (session == sessionController().getSession() || mPendingCreateRouteRequestInfo == null) {
            // Early return for any possible case that the session start signal comes in twice for
            // the same session.
            return;
        }
        handleSessionStart(session, sessionId);
    }

    @Override
    public final void onSessionResumed(CastSession session, boolean wasSuspended) {
        sessionController().attachToCastSession(session);
    }

    @Override
    public final void onSessionResuming(CastSession session, String sessionId) {}

    @Override
    public final void onSessionResumeFailed(CastSession session, int error) {}

    @Override
    public final void onSessionEnding(CastSession session) {
        handleSessionEnd();
    }

    @Override
    public final void onSessionEnded(CastSession session, int error) {
        Log.d(TAG, "Session ended with error code %d", error);
        handleSessionEnd();
    }

    @Override
    public final void onSessionSuspended(CastSession session, int reason) {
        sessionController().detachFromCastSession();
    }

    ///////////////////////////////////////////////////////
    // SessionManagerListener implementation end
    ///////////////////////////////////////////////////////

    protected void handleSessionStart(CastSession session, String sessionId) {
        mHasActiveSession = true;
        sessionController().attachToCastSession(session);
        sessionController().onSessionStarted();

        CreateRouteRequestInfo requestInfo = assumeNonNull(mPendingCreateRouteRequestInfo);
        // Clear the pending request before notifying native so a synchronous route termination
        // during addRoute() is not ignored by handleSessionEnd().
        mPendingCreateRouteRequestInfo = null;

        MediaSink sink = requestInfo.sink;
        MediaSource source = requestInfo.getMediaSource();
        MediaRoute route =
                new MediaRoute(sink.getId(), source.getSourceId(), requestInfo.presentationId);
        addRoute(
                route,
                requestInfo.origin,
                requestInfo.tabId,
                requestInfo.nativeRequestId,
                /* wasLaunched= */ true);
    }

    private void handleSessionEnd() {
        handleSessionEnd(/* removeSessionManagerListener= */ true);
    }

    private void handleSessionEnd(boolean removeSessionManagerListener) {
        if (mPendingCreateRouteRequestInfo != null) {
            // The Cast SDK notifies about session ending when a route is unselected, even when
            // there's no current session. Because CastSessionController unselects the route to set
            // the receiver app ID, this needs to be guarded by a pending request null check to make
            // sure the listener is not unregistered during a session relaunch.
            return;
        }
        mHasActiveSession = false;
        sessionController().onSessionEnded();
        sessionController().detachFromCastSession();
        mAndroidMediaRouter.selectRoute(mAndroidMediaRouter.getDefaultRoute());
        terminateAllRoutes();
        if (removeSessionManagerListener) {
            CastUtils.getCastContext()
                    .getSessionManager()
                    .removeSessionManagerListener(this, CastSession.class);
            mIsSessionManagerListenerRegistered = false;
        }
    }

    private void cancelPendingRequest(String error) {
        if (mPendingCreateRouteRequestInfo == null) {
            return;
        }

        mManager.onCreateRouteRequestError(error, mPendingCreateRouteRequestInfo.nativeRequestId);
        mPendingCreateRouteRequestInfo = null;
    }

    private List<MediaSink> getKnownSinksFromAndroidMediaRouter(MediaRouteSelector routeSelector) {
        List<MediaSink> knownSinks = new ArrayList<>();
        for (RouteInfo route : mAndroidMediaRouter.getRoutes()) {
            if (route.matchesSelector(routeSelector)) {
                knownSinks.add(MediaSink.fromRoute(route));
            }
        }
        return knownSinks;
    }

    public MediaRouter getAndroidMediaRouter() {
        return mAndroidMediaRouter;
    }

    protected boolean hasSession() {
        return sessionController().isConnected();
    }

    public abstract BaseSessionController sessionController();

    /** Adds a route for bookkeeping. */
    protected void addRoute(
            MediaRoute route, String origin, int tabId, int nativeRequestId, boolean wasLaunched) {
        mRoutes.put(route.id, route);
        mManager.onRouteCreated(route.id, route.sinkId, nativeRequestId, this, wasLaunched);
    }

    /** Updates the media source for the route identified by {@code routeId} */
    public void updateRouteMediaSource(String routeId, String sourceId) {
        assumeNonNull(mRoutes.get(routeId)).setSourceId(sourceId);
        mManager.onRouteMediaSourceUpdated(routeId, sourceId);
    }

    /**
     * Removes a route for bookkeeping and notify the reason. This should be called whenever a route
     * is closed.
     *
     * @param routeId the id of the route to remove.
     * @param error the reason for the route close, {@code null} indicates no error.
     */
    protected void removeRoute(String routeId, @Nullable String error) {
        removeRouteFromRecord(routeId);
        mManager.onRouteClosed(routeId, error);
    }

    /**
     * Removes all routes for bookkeeping and notify the reason. This should be called whenever all
     * routes should be closed.
     *
     * @param error the reason for the route close, {@code null} indicates no error.
     */
    protected void removeAllRoutes(@Nullable String error) {
        Set<String> routeIds = new HashSet<>(mRoutes.keySet());
        for (String routeId : routeIds) {
            removeRoute(routeId, error);
        }
    }

    /**
     * Removes all routes for bookkeeping. This should be called whenever the receiver app is
     * terminated.
     */
    protected void terminateAllRoutes() {
        Set<String> routeIds = new HashSet<>(mRoutes.keySet());
        for (String routeId : routeIds) {
            removeRouteFromRecord(routeId);
            mManager.onRouteTerminated(routeId);
        }
    }

    /**
     * Removes a route for bookkeeping. This method can only be called from {@link #removeRoute()},
     * {@link #removeAllRoutes()} and {@link #terminateAllRoutes()}.
     *
     * <p>Sub-classes can extend this method for additional cleanup.
     */
    protected void removeRouteFromRecord(String routeId) {
        mRoutes.remove(routeId);
    }

    @Override
    public @Nullable FlingingController getFlingingController(String routeId) {
        return null;
    }

    public @Nullable CreateRouteRequestInfo getPendingCreateRouteRequestInfo() {
        return mPendingCreateRouteRequestInfo;
    }

    protected void updateSessionMediaSourceIfNeeded(
            @Nullable DiscoveryCallback callback, MediaSource source, String origin) {}
}
