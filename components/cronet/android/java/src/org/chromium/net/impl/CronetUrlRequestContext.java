// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.net.impl;

import android.os.ConditionVariable;
import android.os.SystemClock;
import android.util.Pair;

import androidx.annotation.Nullable;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeClassQualifiedName;
import org.jni_zero.NativeMethods;

import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.base.ObserverList;
import org.chromium.base.metrics.ScopedSysTraceEvent;
import org.chromium.build.annotations.UsedByReflection;
import org.chromium.net.BidirectionalStream;
import org.chromium.net.EffectiveConnectionType;
import org.chromium.net.ExperimentalBidirectionalStream;
import org.chromium.net.ExperimentalUrlRequest;
import org.chromium.net.NetError;
import org.chromium.net.NetworkQualityRttListener;
import org.chromium.net.NetworkQualityThroughputListener;
import org.chromium.net.RequestFinishedInfo;
import org.chromium.net.RttThroughputValues;
import org.chromium.net.UploadDataProvider;
import org.chromium.net.UrlRequest;
import org.chromium.net.httpflags.ExperimentalOptionsFlags;
import org.chromium.net.impl.CronetLogger.CronetVersion;
import org.chromium.net.impl.proto.RequestContextConfigOptions;
import org.chromium.net.urlconnection.CronetHttpURLConnection;
import org.chromium.net.urlconnection.CronetURLStreamHandlerFactory;

import java.net.URI;
import java.net.URL;
import java.net.URLConnection;
import java.net.URLStreamHandlerFactory;
import java.nio.ByteBuffer;
import java.util.ArrayList;
import java.util.Collection;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.concurrent.Executor;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.atomic.AtomicInteger;

import javax.annotation.concurrent.GuardedBy;

/** CronetEngine using Chromium HTTP stack implementation. */
@JNINamespace("cronet")
@UsedByReflection("CronetEngine.java")
@VisibleForTesting
public class CronetUrlRequestContext extends CronetEngineBase {
    static final String LOG_TAG = CronetUrlRequestContext.class.getSimpleName();

    /** Synchronize access to mUrlRequestContextAdapter and shutdown routine. */
    private final Object mLock = new Object();

    private final ConditionVariable mInitCompleted = new ConditionVariable(false);

    /**
     * The number of started requests where the terminal callback (i.e.
     * onSucceeded/onCancelled/onFailed) has not yet been called.
     */
    private final AtomicInteger mRunningRequestCount = new AtomicInteger(0);

    /*
     * The number of started requests where the terminal callbacks (i.e.
     * onSucceeded/onCancelled/onFailed, request finished listeners) have not
     * all returned yet.
     *
     * By definition this is always greater than or equal to
     * mRunningRequestCount. The difference between the two is the number of
     * terminal callbacks that are currently running.
     */
    private final AtomicInteger mActiveRequestCount = new AtomicInteger(0);

    @GuardedBy("mLock")
    private long mUrlRequestContextAdapter;

    /**
     * This field is accessed without synchronization, but only for the purposes of reference
     * equality comparison with other threads. If such a comparison is performed on the network
     * thread, then there is a happens-before edge between the write of this field and the
     * subsequent read; if it's performed on another thread, then observing a value of null won't
     * change the result of the comparison.
     */
    private Thread mNetworkThread;

    private final boolean mNetworkQualityEstimatorEnabled;

    /**
     * Locks operations on network quality listeners, because listener addition and removal may
     * occur on a different thread from notification.
     */
    private final Object mNetworkQualityLock = new Object();

    /**
     * Locks operations on the list of RequestFinishedInfo.Listeners, because operations can happen
     * on any thread. This should be used for fine-grained locking only. In particular, don't call
     * any UrlRequest methods that acquire mUrlRequestAdapterLock while holding this lock.
     */
    private final Object mFinishedListenerLock = new Object();

    /**
     * Current effective connection type as computed by the network quality
     * estimator.
     */
    @GuardedBy("mNetworkQualityLock")
    private int mEffectiveConnectionType = EffectiveConnectionType.TYPE_UNKNOWN;

    /**
     * Current estimate of the HTTP RTT (in milliseconds) computed by the
     * network quality estimator.
     */
    @GuardedBy("mNetworkQualityLock")
    private int mHttpRttMs = RttThroughputValues.INVALID_RTT_THROUGHPUT;

    /**
     * Current estimate of the transport RTT (in milliseconds) computed by the
     * network quality estimator.
     */
    @GuardedBy("mNetworkQualityLock")
    private int mTransportRttMs = RttThroughputValues.INVALID_RTT_THROUGHPUT;

    /**
     * Current estimate of the downstream throughput (in kilobits per second)
     * computed by the network quality estimator.
     */
    @GuardedBy("mNetworkQualityLock")
    private int mDownstreamThroughputKbps = RttThroughputValues.INVALID_RTT_THROUGHPUT;

    @GuardedBy("mNetworkQualityLock")
    private final ObserverList<VersionSafeCallbacks.NetworkQualityRttListenerWrapper>
            mRttListenerList =
                    new ObserverList<VersionSafeCallbacks.NetworkQualityRttListenerWrapper>();

    @GuardedBy("mNetworkQualityLock")
    private final ObserverList<VersionSafeCallbacks.NetworkQualityThroughputListenerWrapper>
            mThroughputListenerList =
                    new ObserverList<
                            VersionSafeCallbacks.NetworkQualityThroughputListenerWrapper>();

    @GuardedBy("mFinishedListenerLock")
    private final Map<
                    RequestFinishedInfo.Listener, VersionSafeCallbacks.RequestFinishedInfoListener>
            mFinishedListenerMap =
                    new HashMap<
                            RequestFinishedInfo.Listener,
                            VersionSafeCallbacks.RequestFinishedInfoListener>();

    private final ConditionVariable mStopNetLogCompleted = new ConditionVariable();

    /** Set of storage paths currently in use. */
    @GuardedBy("sInUseStoragePaths")
    private static final HashSet<String> sInUseStoragePaths = new HashSet<>();

    /** Storage path used by this context. */
    private final String mInUseStoragePath;

    /** True if a NetLog observer is active. */
    @GuardedBy("mLock")
    private boolean mIsLogging;

    /** True if NetLog is being shutdown. */
    @GuardedBy("mLock")
    private boolean mIsStoppingNetLog;

    /** The network handle to be used for requests that do not explicitly specify one. */
    private long mNetworkHandle = DEFAULT_NETWORK_HANDLE;

    /** The ID of this CronetEngine for CronetLogger purposes. */
    private final long mLogId;

    /** The logger to be used for logging. */
    private final CronetLogger mLogger;

    private List<VersionSafeProxyCallback> mProxyCallbacks;

    @Nullable private final String mEffectiveExperimentalOptions;

    @VisibleForTesting final CronetAdaptiveRequestContext mAdaptiveRequestContext;

    long getLogId() {
        return mLogId;
    }

    CronetLogger getCronetLogger() {
        return mLogger;
    }

    @VisibleForTesting
    @Nullable
    public String getEffectiveExperimentalOptionsForTesting() {
        return mEffectiveExperimentalOptions;
    }

    /**
     * Helper class to log a CronetInitializedInfo atom as soon as it's been completely filled by
     * all contributing threads. This is slightly subtle because the contributing threads are racing
     * each other to fill out the atom.
     */
    private static final class CronetInitializedInfoLogger {
        private final CronetLogger mCronetLogger;
        private final long mStartUptimeMillis;
        private final CronetLogger.CronetInitializedInfo mCronetInitializedInfo =
                new CronetLogger.CronetInitializedInfo();

        public CronetInitializedInfoLogger(
                CronetLogger cronetLogger, long cronetInitializationRef, long startUptimeMillis) {
            mCronetLogger = cronetLogger;
            mCronetInitializedInfo.cronetInitializationRef = cronetInitializationRef;
            mCronetInitializedInfo.source = NativeCronetEngineBuilderImpl.getCronetSource();
            mCronetInitializedInfo.cronetImplVersion = ImplVersion.getCronetVersion();
            mStartUptimeMillis = startUptimeMillis;
        }

        public void onUserThreadDone() {
            int elapsedTime = getElapsedTime();
            synchronized (mCronetInitializedInfo) {
                assert mCronetInitializedInfo.engineCreationLatencyMillis < 0;
                mCronetInitializedInfo.engineCreationLatencyMillis = elapsedTime;
                maybeLog();
            }
        }

        public void onInitThreadDone() {
            int elapsedTime = getElapsedTime();
            synchronized (mCronetInitializedInfo) {
                assert mCronetInitializedInfo.engineAsyncLatencyMillis < 0;
                mCronetInitializedInfo.engineAsyncLatencyMillis = elapsedTime;
                maybeLog();
            }
        }

        private void maybeLog() {
            if (mCronetInitializedInfo.engineCreationLatencyMillis < 0
                    || mCronetInitializedInfo.engineAsyncLatencyMillis < 0) {
                return;
            }
            mCronetLogger.logCronetInitializedInfo(mCronetInitializedInfo);
        }

        private int getElapsedTime() {
            int elapsedTime = (int) (SystemClock.uptimeMillis() - mStartUptimeMillis);
            assert elapsedTime >= 0;
            return elapsedTime;
        }
    }

    @UsedByReflection("CronetEngine.java")
    public CronetUrlRequestContext(final CronetEngineBuilderImpl builder, long startUptimeMillis) {
        try (var traceEvent =
                ScopedSysTraceEvent.scoped("CronetUrlRequestContext#CronetUrlRequestContext")) {
            mRttListenerList.disableThreadAsserts();
            mThroughputListenerList.disableThreadAsserts();
            boolean triggeredInitialization =
                    CronetLibraryLoader.ensureInitialized(builder.getContext());
            mNetworkQualityEstimatorEnabled =
                    !shouldDisableNqe() && builder.networkQualityEstimatorEnabled();
            if (builder.httpCacheMode() == HttpCacheType.DISK) {
                mInUseStoragePath = builder.storagePath();
                synchronized (sInUseStoragePaths) {
                    if (!sInUseStoragePaths.add(mInUseStoragePath)) {
                        throw new IllegalStateException("Disk cache storage path already in use");
                    }
                }
            } else {
                mInUseStoragePath = null;
            }

            if (builder.getProxyOptions() != null) {
                mProxyCallbacks = builder.getProxyOptions().createProxyCallbackList();
            }
            var cronetSource = NativeCronetEngineBuilderImpl.getCronetSource();
            mEffectiveExperimentalOptions =
                    ExperimentalOptionsFlags.applyOverrides(
                            builder.experimentalOptions(),
                            HttpFlagsForImpl.getHttpFlags(
                                            ContextUtils.getApplicationContext(), cronetSource)
                                    .flags());
            synchronized (mLock) {
                try (var adapterTraceEvent =
                        ScopedSysTraceEvent.scoped(
                                "CronetUrlRequestContext#CronetUrlRequestContext creating"
                                        + " adapter")) {
                    mUrlRequestContextAdapter =
                            CronetUrlRequestContextJni.get()
                                    .createRequestContextAdapter(
                                            createNativeUrlRequestContextConfig(
                                                    builder, mEffectiveExperimentalOptions));
                }
                if (mUrlRequestContextAdapter == 0) {
                    throw new NullPointerException("Context Adapter creation failed.");
                }
            }
            mLogger = CronetLoggerFactory.createLogger(builder.getContext(), cronetSource);
            mLogId = mLogger.generateId();
            var builderLoggerInfo = builder.toLoggerInfo();
            try {
                mLogger.logCronetEngineCreation(
                        getLogId(), builderLoggerInfo, buildCronetVersion(), cronetSource);
            } catch (RuntimeException e) {
                // Handle any issue gracefully, we should never crash due failures while logging.
                Log.i(LOG_TAG, "Error while trying to log CronetEngine creation: ", e);
            }

            var cronetInitializedInfoLogger =
                    triggeredInitialization
                            ? new CronetInitializedInfoLogger(
                                    mLogger,
                                    builderLoggerInfo.getCronetInitializationRef(),
                                    startUptimeMillis)
                            : null;

            // Init native Chromium URLRequestContext on init thread.
            CronetLibraryLoader.postToInitThread(
                    new Runnable() {
                        @Override
                        public void run() {
                            synchronized (mLock) {
                                try (var requestContextTraceEvent =
                                        ScopedSysTraceEvent.scoped(
                                                "CronetUrlRequestContext#CronetUrlRequestContext"
                                                        + " initializing request context")) {
                                    // mUrlRequestContextAdapter is guaranteed to exist until
                                    // initialization on init and network threads completes and
                                    // initNetworkThread is called back on network thread.
                                    CronetUrlRequestContextJni.get()
                                            .initRequestContextOnInitThread(
                                                    mUrlRequestContextAdapter,
                                                    CronetUrlRequestContext.this);
                                }
                            }

                            if (cronetInitializedInfoLogger != null) {
                                // If we get here, it means all the init thread work (either
                                // scheduled from here or from CronetLibraryLoader) is done, so
                                // one-time async initialization is finished.
                                //
                                // Note: there is one edge case where this code can produce a
                                // misleadingly low latency figure: if we already tried to
                                // initialize Cronet before, but the initialization procedure failed
                                // (e.g. failed to load the native library). In this case, some of
                                // the init thread work has already been done before, and the async
                                // latency on this successful initialization attempt does *not*
                                // capture some/most of the work done on the init thread. This is
                                // probably fine because this "failed to init, but succeeded on a
                                // subsequent try" scenario seems unlikely to occur in practice; in
                                // reality, it's more likely the entire app will crash on the first
                                // failed attempt.
                                //
                                // Note: there is a race condition where, if another thread is also
                                // running this code, it could end up interleaving its own
                                // initRequestContextOnInitThread() call before this one, which
                                // would artificially inflate this latency. This is probably fine
                                // since this is unlikely to happen and even if it did happen, it
                                // would likely have a negligible impact on the metrics.
                                cronetInitializedInfoLogger.onInitThreadDone();
                            }
                        }
                    });

            if (cronetInitializedInfoLogger != null) {
                cronetInitializedInfoLogger.onUserThreadDone();
            }
        }
        mAdaptiveRequestContext = new CronetAdaptiveRequestContext(builder.getContext(), mLogger);
    }

    @VisibleForTesting
    public static long createNativeUrlRequestContextConfig(
            CronetEngineBuilderImpl builder, @Nullable String effectiveExperimentalOptions) {
        final long urlRequestContextConfig =
                CronetUrlRequestContextJni.get()
                        .createRequestContextConfig(
                                createRequestContextConfigOptions(
                                                builder, effectiveExperimentalOptions)
                                        .toByteArray());
        if (urlRequestContextConfig == 0) {
            throw new IllegalArgumentException("Experimental options parsing failed.");
        }
        for (CronetEngineBuilderImpl.QuicHint quicHint : builder.quicHints()) {
            CronetUrlRequestContextJni.get()
                    .addQuicHint(
                            urlRequestContextConfig,
                            quicHint.mHost,
                            quicHint.mPort,
                            quicHint.mAlternatePort);
        }
        for (CronetEngineBuilderImpl.Pkp pkp : builder.publicKeyPins()) {
            CronetUrlRequestContextJni.get()
                    .addPkp(
                            urlRequestContextConfig,
                            pkp.mHost,
                            pkp.mHashes,
                            pkp.mIncludeSubdomains,
                            pkp.mExpirationDate.getTime());
        }
        return urlRequestContextConfig;
    }

    @VisibleForTesting
    public static final String OVERRIDE_NETWORK_THREAD_PRIORITY_FLAG_NAME =
            "Cronet_override_network_thread_priority";

    @VisibleForTesting
    // This experiment wants to measure status quo vs brotli always enabled (regardless of
    // CronetEngine.Builder brotli setting).
    public static final String ALWAYS_ENABLE_BROTLI_FLAG_NAME = "Cronet_always_enable_brotli";

    @VisibleForTesting public static final String DISABLE_NQE_FLAG_NAME = "Cronet_disable_nqe";
    private static Boolean sShouldDisableNqe;

    private static boolean shouldDisableNqe() {
        if (sShouldDisableNqe == null) {
            var disableNqeFlagValue =
                    HttpFlagsForImpl.getHttpFlags(
                                    ContextUtils.getApplicationContext(),
                                    NativeCronetEngineBuilderImpl.getCronetSource())
                            .flags()
                            .get(DISABLE_NQE_FLAG_NAME);
            sShouldDisableNqe = disableNqeFlagValue != null && disableNqeFlagValue.getBoolValue();
        }
        return sShouldDisableNqe;
    }

    @VisibleForTesting
    public static final String DISABLE_SHARED_BROTLI_FLAG_NAME = "Cronet_disable_shared_brotli";

    @Override
    boolean shouldDisableSharedBrotli() {
        var disableSharedBrotliFlagValue =
                HttpFlagsForImpl.getHttpFlags(
                                ContextUtils.getApplicationContext(),
                                NativeCronetEngineBuilderImpl.getCronetSource())
                        .flags()
                        .get(DISABLE_SHARED_BROTLI_FLAG_NAME);
        return disableSharedBrotliFlagValue != null && disableSharedBrotliFlagValue.getBoolValue();
    }

    @VisibleForTesting
    public static final String DISABLE_SET_IDEMPOTENCY_FLAG_NAME = "Cronet_disable_set_idempotency";

    @Override
    boolean shouldDisableSetIdempotency() {
        var disableSetIdempotencyFlagValue =
                HttpFlagsForImpl.getHttpFlags(
                                ContextUtils.getApplicationContext(),
                                NativeCronetEngineBuilderImpl.getCronetSource())
                        .flags()
                        .get(DISABLE_SET_IDEMPOTENCY_FLAG_NAME);
        return disableSetIdempotencyFlagValue != null
                && disableSetIdempotencyFlagValue.getBoolValue();
    }

    private static RequestContextConfigOptions createRequestContextConfigOptions(
            CronetEngineBuilderImpl engineBuilder, @Nullable String effectiveExperimentalOptions) {
        var flags =
                HttpFlagsForImpl.getHttpFlags(
                                ContextUtils.getApplicationContext(),
                                NativeCronetEngineBuilderImpl.getCronetSource())
                        .flags();
        var networkThreadPriorityFlagValue = flags.get(OVERRIDE_NETWORK_THREAD_PRIORITY_FLAG_NAME);
        var alwaysEnableBrotliFlagValue = flags.get(ALWAYS_ENABLE_BROTLI_FLAG_NAME);
        boolean alwaysEnableBrotli =
                alwaysEnableBrotliFlagValue != null
                        ? alwaysEnableBrotliFlagValue.getBoolValue()
                        : false;
        RequestContextConfigOptions.Builder resultBuilder =
                RequestContextConfigOptions.newBuilder()
                        .setQuicEnabled(engineBuilder.quicEnabled())
                        .setHttp2Enabled(engineBuilder.http2Enabled())
                        .setBrotliEnabled(alwaysEnableBrotli || engineBuilder.brotliEnabled())
                        .setDisableCache(engineBuilder.cacheDisabled())
                        .setHttpCacheMode(engineBuilder.httpCacheMode())
                        .setHttpCacheMaxSize(engineBuilder.httpCacheMaxSize())
                        .setMockCertVerifier(engineBuilder.mockCertVerifier())
                        .setEnableNetworkQualityEstimator(
                                !shouldDisableNqe()
                                        && engineBuilder.networkQualityEstimatorEnabled())
                        .setBypassPublicKeyPinningForLocalTrustAnchors(
                                engineBuilder.publicKeyPinningBypassForLocalTrustAnchorsEnabled())
                        .setNetworkThreadPriority(
                                networkThreadPriorityFlagValue != null
                                        ? (int) networkThreadPriorityFlagValue.getIntValue()
                                        : CronetEngineBuilderImpl.NETWORK_THREAD_PRIORITY);
        if (engineBuilder.getProxyOptions() != null) {
            resultBuilder.setProxyOptions(
                    engineBuilder.getProxyOptions().createProxyOptionsProto());
        }
        boolean allowQuicForLocalTrustAnchors = DebugFlags.getAllowQuicForLocalTrustAnchors();
        resultBuilder.setDebugAllowQuicForLocalTrustAnchors(allowQuicForLocalTrustAnchors);

        if (engineBuilder.getUserAgent() != null) {
            resultBuilder.setUserAgent(engineBuilder.getUserAgent());
        }

        if (engineBuilder.storagePath() != null) {
            resultBuilder.setStoragePath(engineBuilder.storagePath());
        }

        if (engineBuilder.getDefaultQuicUserAgentId() != null) {
            resultBuilder.setQuicDefaultUserAgentId(engineBuilder.getDefaultQuicUserAgentId());
        }

        if (effectiveExperimentalOptions != null) {
            resultBuilder.setExperimentalOptions(effectiveExperimentalOptions);
        }

        return resultBuilder.build();
    }

    @Override
    public ExperimentalBidirectionalStream.Builder newBidirectionalStreamBuilder(
            String url, BidirectionalStream.Callback callback, Executor executor) {
        return new BidirectionalStreamBuilderImpl(url, callback, executor, this);
    }

    @Override
    public ExperimentalUrlRequest createRequest(
            String url,
            UrlRequest.Callback callback,
            Executor executor,
            int priority,
            Collection<Object> requestAnnotations,
            boolean disableCache,
            boolean disableConnectionMigration,
            boolean allowDirectExecutor,
            boolean trafficStatsTagSet,
            int trafficStatsTag,
            boolean trafficStatsUidSet,
            int trafficStatsUid,
            RequestFinishedInfo.Listener requestFinishedListener,
            int idempotency,
            long networkHandle,
            String method,
            ArrayList<Map.Entry<String, String>> requestHeaders,
            UploadDataProvider uploadDataProvider,
            Executor uploadDataProviderExecutor,
            byte[] sharedDictionaryHash,
            ByteBuffer sharedDictionary,
            String sharedDictionaryId) {
        // if this request is not bound to network, use the network bound to the engine.
        if (networkHandle == DEFAULT_NETWORK_HANDLE) {
            networkHandle = mNetworkHandle;
        }
        synchronized (mLock) {
            checkHaveAdapter();
            return new CronetUrlRequest(
                    this,
                    url,
                    priority,
                    callback,
                    executor,
                    requestAnnotations,
                    disableCache,
                    disableConnectionMigration,
                    allowDirectExecutor,
                    trafficStatsTagSet,
                    trafficStatsTag,
                    trafficStatsUidSet,
                    trafficStatsUid,
                    requestFinishedListener,
                    idempotency,
                    networkHandle,
                    method,
                    requestHeaders,
                    uploadDataProvider,
                    uploadDataProviderExecutor,
                    sharedDictionaryHash,
                    sharedDictionary,
                    sharedDictionaryId);
        }
    }

    @Override
    protected ExperimentalBidirectionalStream createBidirectionalStream(
            String url,
            BidirectionalStream.Callback callback,
            Executor executor,
            String httpMethod,
            List<Map.Entry<String, String>> requestHeaders,
            @StreamPriority int priority,
            boolean delayRequestHeadersUntilFirstFlush,
            Collection<Object> requestAnnotations,
            boolean trafficStatsTagSet,
            int trafficStatsTag,
            boolean trafficStatsUidSet,
            int trafficStatsUid,
            long networkHandle) {
        if (networkHandle == DEFAULT_NETWORK_HANDLE) {
            networkHandle = mNetworkHandle;
        }
        synchronized (mLock) {
            checkHaveAdapter();

            final URI adaptiveUri = mAdaptiveRequestContext.getUriIfAdaptive(url);
            CronetAdaptiveRequestContext.AdaptiveStreamNetworkHandles adaptiveHandles =
                    adaptiveUri != null
                            ? mAdaptiveRequestContext.computeStreamNetworkHandles(
                                    adaptiveUri, networkHandle)
                            : null;
            CronetAdaptiveNetworkBidirectionalStream adaptiveStream =
                    adaptiveHandles != null
                            ? new CronetAdaptiveNetworkBidirectionalStream(
                                    callback,
                                    mAdaptiveRequestContext.getOrCreateScheduledExecutor(),
                                    mAdaptiveRequestContext,
                                    adaptiveUri,
                                    mLogger,
                                    mAdaptiveRequestContext.isFastIdempotentRequest(adaptiveUri))
                            : null;

            CronetBidirectionalStream stream =
                    new CronetBidirectionalStream(
                            this,
                            url,
                            priority,
                            adaptiveStream != null ? adaptiveStream.getCallback() : callback,
                            executor,
                            httpMethod,
                            requestHeaders,
                            delayRequestHeadersUntilFirstFlush,
                            requestAnnotations,
                            trafficStatsTagSet,
                            trafficStatsTag,
                            trafficStatsUidSet,
                            trafficStatsUid,
                            adaptiveHandles != null
                                    ? adaptiveHandles.mPrimaryNetworkHandle
                                    : networkHandle,
                            adaptiveUri != null);
            // Just return the single stream.
            if (adaptiveStream == null) {
                return stream;
            }
            // Continue to configure and return the adaptive stream instead.
            CronetBidirectionalStream fallbackStream =
                    new CronetBidirectionalStream(
                            this,
                            url,
                            priority,
                            adaptiveStream.getCallback(),
                            executor,
                            httpMethod,
                            requestHeaders,
                            delayRequestHeadersUntilFirstFlush,
                            requestAnnotations,
                            trafficStatsTagSet,
                            trafficStatsTag,
                            trafficStatsUidSet,
                            trafficStatsUid,
                            adaptiveHandles.mFallbackNetworkHandle,
                            adaptiveUri != null);
            adaptiveStream.setFallbackStream(fallbackStream);
            adaptiveStream.setPrimaryStream(stream);
            return adaptiveStream;
        }
    }

    @Override
    public String getVersionString() {
        return "Cronet/" + ImplVersion.getCronetVersionWithLastChange();
    }

    @Override
    public int getActiveRequestCount() {
        return mActiveRequestCount.get();
    }

    private CronetVersion buildCronetVersion() {
        String version = getVersionString();
        // getVersionString()'s output looks like "Cronet/w.x.y.z@hash". CronetVersion only cares
        // about the "w.x.y.z" bit.
        version = version.split("/")[1];
        version = version.split("@")[0];
        return new CronetVersion(version);
    }

    @Override
    public void shutdown() {
        try (var traceEvent = ScopedSysTraceEvent.scoped("CronetUrlRequestContext#shutdown")) {
            if (mInUseStoragePath != null) {
                synchronized (sInUseStoragePaths) {
                    sInUseStoragePaths.remove(mInUseStoragePath);
                }
            }
            synchronized (mLock) {
                checkHaveAdapter();
                if (mRunningRequestCount.get() != 0) {
                    throw new IllegalStateException("Cannot shutdown with running requests.");
                }
                // Destroying adapter stops the network thread, so it cannot be
                // called on network thread.
                if (Thread.currentThread() == mNetworkThread) {
                    throw new IllegalThreadStateException("Cannot shutdown from network thread.");
                }
            }
            // Wait for init to complete on init and network thread (without lock,
            // so other thread could access it).
            mInitCompleted.block();

            // If not logging, this is a no-op.
            stopNetLog();

            synchronized (mLock) {
                // It is possible that adapter is already destroyed on another thread.
                if (!haveRequestContextAdapter()) {
                    return;
                }
                CronetUrlRequestContextJni.get().destroy(mUrlRequestContextAdapter);
                mUrlRequestContextAdapter = 0;
            }
        }
    }

    @Override
    public void startNetLogToFile(String fileName, boolean logAll) {
        synchronized (mLock) {
            checkHaveAdapter();
            if (mIsLogging) {
                return;
            }
            if (!CronetUrlRequestContextJni.get()
                    .startNetLogToFile(mUrlRequestContextAdapter, fileName, logAll)) {
                throw new RuntimeException("Unable to start NetLog");
            }
            mIsLogging = true;
        }
    }

    @Override
    public void startNetLogToDisk(String dirPath, boolean logAll, int maxSize) {
        synchronized (mLock) {
            checkHaveAdapter();
            if (mIsLogging) {
                return;
            }
            CronetUrlRequestContextJni.get()
                    .startNetLogToDisk(mUrlRequestContextAdapter, dirPath, logAll, maxSize);

            mIsLogging = true;
        }
    }

    @Override
    public void stopNetLog() {
        synchronized (mLock) {
            checkHaveAdapter();
            if (!mIsLogging || mIsStoppingNetLog) {
                return;
            }
            CronetUrlRequestContextJni.get().stopNetLog(mUrlRequestContextAdapter);
            mIsStoppingNetLog = true;
        }
        mStopNetLogCompleted.block();
        mStopNetLogCompleted.close();
        synchronized (mLock) {
            mIsStoppingNetLog = false;
            mIsLogging = false;
        }
    }

    public void flushWritePropertiesForTesting() {
        synchronized (mLock) {
            CronetUrlRequestContextJni.get()
                    .flushWritePropertiesForTesting(mUrlRequestContextAdapter); // IN-TEST
        }
    }

    @CalledByNative
    public void stopNetLogCompleted() {
        mStopNetLogCompleted.open();
    }

    @CalledByNative
    private void onBeforeTunnelRequest(int chainId, ProxyCallbackRequestImpl request) {
        try (var traceEvent =
                ScopedSysTraceEvent.scoped("CronetUrlRequestContext#onBeforeTunnelRequest")) {
            VersionSafeProxyCallback callback = mProxyCallbacks.get(chainId);
            postTaskToExecutor(
                    callback.getExecutor(),
                    () -> {
                        callback.onBeforeTunnelRequest(request);
                    },
                    "onBeforeTunnelRequest");
        }
    }

    @CalledByNative
    private void onTunnelHeadersReceived(
            int chainId,
            @JniType("std::vector<std::string>") String[] headers,
            int statusCode,
            CompletionOnceCallback callback) {
        try (var traceEvent =
                ScopedSysTraceEvent.scoped("CronetUrlRequestContext#onTunnelHeadersReceived")) {
            ArrayList<Pair<String, String>> headersList = new ArrayList<>();
            for (int i = 0; i < headers.length; i += 2) {
                headersList.add(new Pair<>(headers[i], headers[i + 1]));
            }
            VersionSafeProxyCallback proxyCallback = mProxyCallbacks.get(chainId);
            postTaskToExecutor(
                    proxyCallback.getExecutor(),
                    () -> {
                        try (callback) {
                            boolean success = false;
                            // This nested try block is required to execute the finally block
                            // before `callback` gets closed by the try-with-resources above.
                            // Without this, we are not guaranteed to call
                            // CompletionOnceCallback#run before CompletionOnceCallback#close.
                            try {
                                success =
                                        proxyCallback.onTunnelHeadersReceived(
                                                Collections.unmodifiableList(headersList),
                                                statusCode);
                            } finally {
                                // In case onTunnelHeadersReceived returned false, or threw, report
                                // it as a failure to //net (see
                                // Proxy.Callback.onTunnelHeadersReceived documentation).
                                callback.run(
                                        success
                                                ? NetError.OK
                                                : NetError
                                                        .ERR_PROXY_DELEGATE_CANCELED_CONNECT_RESPONSE);
                            }
                        }
                    },
                    "onTunnelHeadersReceived");
        }
    }

    // This method is intentionally non-static to ensure Cronet native library
    // is loaded by class constructor.
    @Override
    public byte[] getGlobalMetricsDeltas() {
        return new byte[] {};
    }

    @Override
    public int getEffectiveConnectionType() {
        if (shouldDisableNqe()) {
            return EFFECTIVE_CONNECTION_TYPE_UNKNOWN;
        }
        if (!mNetworkQualityEstimatorEnabled) {
            throw new IllegalStateException("Network quality estimator must be enabled");
        }
        synchronized (mNetworkQualityLock) {
            return convertConnectionTypeToApiValue(mEffectiveConnectionType);
        }
    }

    @Override
    public int getHttpRttMs() {
        if (shouldDisableNqe()) {
            return CONNECTION_METRIC_UNKNOWN;
        }
        if (!mNetworkQualityEstimatorEnabled) {
            throw new IllegalStateException("Network quality estimator must be enabled");
        }
        synchronized (mNetworkQualityLock) {
            return mHttpRttMs != RttThroughputValues.INVALID_RTT_THROUGHPUT
                    ? mHttpRttMs
                    : CONNECTION_METRIC_UNKNOWN;
        }
    }

    @Override
    public int getTransportRttMs() {
        if (shouldDisableNqe()) {
            return CONNECTION_METRIC_UNKNOWN;
        }
        if (!mNetworkQualityEstimatorEnabled) {
            throw new IllegalStateException("Network quality estimator must be enabled");
        }
        synchronized (mNetworkQualityLock) {
            return mTransportRttMs != RttThroughputValues.INVALID_RTT_THROUGHPUT
                    ? mTransportRttMs
                    : CONNECTION_METRIC_UNKNOWN;
        }
    }

    @Override
    public int getDownstreamThroughputKbps() {
        if (shouldDisableNqe()) {
            return CONNECTION_METRIC_UNKNOWN;
        }
        if (!mNetworkQualityEstimatorEnabled) {
            throw new IllegalStateException("Network quality estimator must be enabled");
        }
        synchronized (mNetworkQualityLock) {
            return mDownstreamThroughputKbps != RttThroughputValues.INVALID_RTT_THROUGHPUT
                    ? mDownstreamThroughputKbps
                    : CONNECTION_METRIC_UNKNOWN;
        }
    }

    @Override
    public void bindToNetwork(long networkHandle) {
        mNetworkHandle = networkHandle;
    }

    @Override
    public void configureNetworkQualityEstimatorForTesting(
            boolean useLocalHostRequests,
            boolean useSmallerResponses,
            boolean disableOfflineCheck) {
        if (shouldDisableNqe()) {
            return;
        }
        if (!mNetworkQualityEstimatorEnabled) {
            throw new IllegalStateException("Network quality estimator must be enabled");
        }
        synchronized (mLock) {
            checkHaveAdapter();
            CronetUrlRequestContextJni.get()
                    .configureNetworkQualityEstimatorForTesting(
                            mUrlRequestContextAdapter,
                            useLocalHostRequests,
                            useSmallerResponses,
                            disableOfflineCheck);
        }
    }

    @Override
    public void addRttListener(NetworkQualityRttListener listener) {
        if (shouldDisableNqe()) {
            return;
        }
        if (!mNetworkQualityEstimatorEnabled) {
            throw new IllegalStateException("Network quality estimator must be enabled");
        }
        synchronized (mNetworkQualityLock) {
            if (mRttListenerList.isEmpty()) {
                synchronized (mLock) {
                    checkHaveAdapter();
                    CronetUrlRequestContextJni.get()
                            .provideRTTObservations(mUrlRequestContextAdapter, true);
                }
            }
            mRttListenerList.addObserver(
                    new VersionSafeCallbacks.NetworkQualityRttListenerWrapper(listener));
        }
    }

    @Override
    public void removeRttListener(NetworkQualityRttListener listener) {
        if (shouldDisableNqe()) {
            return;
        }
        if (!mNetworkQualityEstimatorEnabled) {
            throw new IllegalStateException("Network quality estimator must be enabled");
        }
        synchronized (mNetworkQualityLock) {
            if (mRttListenerList.removeObserver(
                    new VersionSafeCallbacks.NetworkQualityRttListenerWrapper(listener))) {
                if (mRttListenerList.isEmpty()) {
                    synchronized (mLock) {
                        checkHaveAdapter();
                        CronetUrlRequestContextJni.get()
                                .provideRTTObservations(mUrlRequestContextAdapter, false);
                    }
                }
            }
        }
    }

    @Override
    public void addThroughputListener(NetworkQualityThroughputListener listener) {
        if (shouldDisableNqe()) {
            return;
        }
        if (!mNetworkQualityEstimatorEnabled) {
            throw new IllegalStateException("Network quality estimator must be enabled");
        }
        synchronized (mNetworkQualityLock) {
            if (mThroughputListenerList.isEmpty()) {
                synchronized (mLock) {
                    checkHaveAdapter();
                    CronetUrlRequestContextJni.get()
                            .provideThroughputObservations(mUrlRequestContextAdapter, true);
                }
            }
            mThroughputListenerList.addObserver(
                    new VersionSafeCallbacks.NetworkQualityThroughputListenerWrapper(listener));
        }
    }

    @Override
    public void removeThroughputListener(NetworkQualityThroughputListener listener) {
        if (shouldDisableNqe()) {
            return;
        }
        if (!mNetworkQualityEstimatorEnabled) {
            throw new IllegalStateException("Network quality estimator must be enabled");
        }
        synchronized (mNetworkQualityLock) {
            if (mThroughputListenerList.removeObserver(
                    new VersionSafeCallbacks.NetworkQualityThroughputListenerWrapper(listener))) {
                if (mThroughputListenerList.isEmpty()) {
                    synchronized (mLock) {
                        checkHaveAdapter();
                        CronetUrlRequestContextJni.get()
                                .provideThroughputObservations(mUrlRequestContextAdapter, false);
                    }
                }
            }
        }
    }

    @Override
    public void addRequestFinishedListener(RequestFinishedInfo.Listener listener) {
        synchronized (mFinishedListenerLock) {
            mFinishedListenerMap.put(
                    listener, new VersionSafeCallbacks.RequestFinishedInfoListener(listener));
        }
    }

    @Override
    public void removeRequestFinishedListener(RequestFinishedInfo.Listener listener) {
        synchronized (mFinishedListenerLock) {
            mFinishedListenerMap.remove(listener);
        }
    }

    @Override
    public URLConnection openConnection(URL url) {
        return openConnection(url, java.net.Proxy.NO_PROXY);
    }

    @Override
    public URLConnection openConnection(URL url, java.net.Proxy proxy) {
        if (proxy.type() != java.net.Proxy.Type.DIRECT) {
            throw new UnsupportedOperationException();
        }
        String protocol = url.getProtocol();
        if ("http".equals(protocol) || "https".equals(protocol)) {
            return new CronetHttpURLConnection(url, this);
        }
        throw new UnsupportedOperationException("Unexpected protocol:" + protocol);
    }

    @Override
    public URLStreamHandlerFactory createURLStreamHandlerFactory() {
        return new CronetURLStreamHandlerFactory(this);
    }

    /**
     * Mark request as started for the purposes of getActiveRequestCount(), and
     * to prevent shutdown when there are running requests.
     */
    void onRequestStarted() {
        mActiveRequestCount.incrementAndGet();
        mRunningRequestCount.incrementAndGet();
    }

    /**
     * Mark request as destroyed to allow shutdown when there are no running
     * requests. Should be called *before* the terminal callback is called, so
     * that users can call shutdown() from the terminal callback.
     */
    void onRequestDestroyed() {
        mRunningRequestCount.decrementAndGet();
    }

    /**
     * Mark request as finished for the purposes of getActiveRequestCount().
     * Should be called *after* the terminal callback returns.
     */
    void onRequestFinished() {
        mActiveRequestCount.decrementAndGet();
    }

    @VisibleForTesting
    public long getUrlRequestContextAdapter() {
        synchronized (mLock) {
            checkHaveAdapter();
            return mUrlRequestContextAdapter;
        }
    }

    @GuardedBy("mLock")
    private void checkHaveAdapter() throws IllegalStateException {
        if (!haveRequestContextAdapter()) {
            throw new IllegalStateException("Engine is shut down.");
        }
    }

    @GuardedBy("mLock")
    private boolean haveRequestContextAdapter() {
        return mUrlRequestContextAdapter != 0;
    }

    private static int convertConnectionTypeToApiValue(@EffectiveConnectionType int type) {
        switch (type) {
            case EffectiveConnectionType.TYPE_OFFLINE:
                return EFFECTIVE_CONNECTION_TYPE_OFFLINE;
            case EffectiveConnectionType.TYPE_SLOW_2G:
                return EFFECTIVE_CONNECTION_TYPE_SLOW_2G;
            case EffectiveConnectionType.TYPE_2G:
                return EFFECTIVE_CONNECTION_TYPE_2G;
            case EffectiveConnectionType.TYPE_3G:
                return EFFECTIVE_CONNECTION_TYPE_3G;
            case EffectiveConnectionType.TYPE_4G:
                return EFFECTIVE_CONNECTION_TYPE_4G;
            case EffectiveConnectionType.TYPE_UNKNOWN:
                return EFFECTIVE_CONNECTION_TYPE_UNKNOWN;
            default:
                throw new RuntimeException(
                        "Internal Error: Illegal EffectiveConnectionType value " + type);
        }
    }

    @SuppressWarnings("unused")
    @CalledByNative
    private void initNetworkThread() {
        mNetworkThread = Thread.currentThread();
        mInitCompleted.open();
    }

    @SuppressWarnings("unused")
    @CalledByNative
    private void onEffectiveConnectionTypeChanged(int effectiveConnectionType) {
        synchronized (mNetworkQualityLock) {
            // Convert the enum returned by the network quality estimator to an enum of type
            // EffectiveConnectionType.
            mEffectiveConnectionType = effectiveConnectionType;
        }
    }

    @SuppressWarnings("unused")
    @CalledByNative
    private void onRTTOrThroughputEstimatesComputed(
            final int httpRttMs, final int transportRttMs, final int downstreamThroughputKbps) {
        synchronized (mNetworkQualityLock) {
            mHttpRttMs = httpRttMs;
            mTransportRttMs = transportRttMs;
            mDownstreamThroughputKbps = downstreamThroughputKbps;
        }
    }

    @SuppressWarnings("unused")
    @CalledByNative
    private void onRttObservation(final int rttMs, final long whenMs, final int source) {
        synchronized (mNetworkQualityLock) {
            for (final VersionSafeCallbacks.NetworkQualityRttListenerWrapper listener :
                    mRttListenerList) {
                Runnable task =
                        new Runnable() {
                            @Override
                            public void run() {
                                listener.onRttObservation(rttMs, whenMs, source);
                            }
                        };
                postObservationTaskToExecutor(listener.getExecutor(), task, "onRttObservation");
            }
        }
    }

    @SuppressWarnings("unused")
    @CalledByNative
    private void onThroughputObservation(
            final int throughputKbps, final long whenMs, final int source) {
        synchronized (mNetworkQualityLock) {
            for (final VersionSafeCallbacks.NetworkQualityThroughputListenerWrapper listener :
                    mThroughputListenerList) {
                Runnable task =
                        new Runnable() {
                            @Override
                            public void run() {
                                listener.onThroughputObservation(throughputKbps, whenMs, source);
                            }
                        };
                postObservationTaskToExecutor(
                        listener.getExecutor(), task, "onThroughputObservation");
            }
        }
    }

    void reportRequestFinished(
            final RequestFinishedInfo requestInfo,
            RefCountDelegate inflightCallbackCount,
            VersionSafeCallbacks.RequestFinishedInfoListener extraRequestFinishedInfoListener) {
        List<VersionSafeCallbacks.RequestFinishedInfoListener> currentListeners = new ArrayList<>();
        synchronized (mFinishedListenerLock) {
            currentListeners.addAll(mFinishedListenerMap.values());
        }
        if (extraRequestFinishedInfoListener != null) {
            currentListeners.add(extraRequestFinishedInfoListener);
        }

        for (final VersionSafeCallbacks.RequestFinishedInfoListener listener : currentListeners) {
            Runnable task =
                    new Runnable() {
                        @Override
                        public void run() {
                            listener.onRequestFinished(requestInfo);
                        }
                    };
            postObservationTaskToExecutor(
                    listener.getExecutor(), task, inflightCallbackCount, "reportRequestFinished");
        }
    }

    private static void postTaskToExecutor(Executor executor, Runnable task, String name) {
        executor.execute(
                () -> {
                    try (var callbackTraceEvent =
                            ScopedSysTraceEvent.scoped(
                                    "CronetUrlRequestContext#postTaskToExecutor "
                                            + name
                                            + " running callback")) {
                        task.run();
                    }
                });
    }

    private static void postObservationTaskToExecutor(
            Executor executor, Runnable task, RefCountDelegate inflightCallbackCount, String name) {
        try (var traceEvent =
                ScopedSysTraceEvent.scoped(
                        "CronetUrlRequestContext#postObservationTaskToExecutor " + name)) {
            if (inflightCallbackCount != null) inflightCallbackCount.increment();
            try {
                executor.execute(
                        () -> {
                            try (var callbackTraceEvent =
                                    ScopedSysTraceEvent.scoped(
                                            "CronetUrlRequestContext#postObservationTaskToExecutor "
                                                    + name
                                                    + " running callback")) {
                                try {
                                    task.run();
                                } catch (Exception e) {
                                    Log.e(LOG_TAG, "Exception thrown from observation task", e);
                                } finally {
                                    if (inflightCallbackCount != null) {
                                        inflightCallbackCount.decrement();
                                    }
                                }
                            }
                        });
            } catch (RejectedExecutionException failException) {
                if (inflightCallbackCount != null) inflightCallbackCount.decrement();
                Log.e(
                        CronetUrlRequestContext.LOG_TAG,
                        "Exception posting task to executor",
                        failException);
            }
        }
    }

    private static void postObservationTaskToExecutor(
            Executor executor, Runnable task, String name) {
        postObservationTaskToExecutor(executor, task, null, name);
    }

    public boolean isNetworkThread(Thread thread) {
        return thread == mNetworkThread;
    }

    // Native methods are implemented in cronet_url_request_context_adapter.cc.
    @NativeMethods
    interface Natives {
        long createRequestContextConfig(byte[] serializedRequestContextConfigOptions);

        void addQuicHint(
                long urlRequestContextConfig,
                @JniType("std::string") String host,
                int port,
                int alternatePort);

        void addPkp(
                long urlRequestContextConfig,
                @JniType("std::string") String host,
                byte[][] hashes,
                boolean includeSubdomains,
                long expirationTime);

        long createRequestContextAdapter(long urlRequestContextConfig);

        @NativeClassQualifiedName("CronetContextAdapter")
        void destroy(long nativePtr);

        @NativeClassQualifiedName("CronetContextAdapter")
        boolean startNetLogToFile(
                long nativePtr, @JniType("std::string") String fileName, boolean logAll);

        @NativeClassQualifiedName("CronetContextAdapter")
        void startNetLogToDisk(
                long nativePtr,
                @JniType("std::string") String dirPath,
                boolean logAll,
                int maxSize);

        @NativeClassQualifiedName("CronetContextAdapter")
        void stopNetLog(long nativePtr);

        @NativeClassQualifiedName("CronetContextAdapter")
        void flushWritePropertiesForTesting( // IN-TEST
                long nativePtr);

        @NativeClassQualifiedName("CronetContextAdapter")
        void initRequestContextOnInitThread(long nativePtr, CronetUrlRequestContext self);

        @NativeClassQualifiedName("CronetContextAdapter")
        void configureNetworkQualityEstimatorForTesting(
                long nativePtr,
                boolean useLocalHostRequests,
                boolean useSmallerResponses,
                boolean disableOfflineCheck);

        @NativeClassQualifiedName("CronetContextAdapter")
        void provideRTTObservations(long nativePtr, boolean should);

        @NativeClassQualifiedName("CronetContextAdapter")
        void provideThroughputObservations(long nativePtr, boolean should);
    }
}
