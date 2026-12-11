// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.media;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.graphics.Bitmap;
import android.media.AudioManager;
import android.os.Build;
import android.os.Handler;
import android.os.SystemClock;
import android.text.TextUtils;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.DeviceInfo;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ScreenStateReceiver;
import org.chromium.base.SysUtils;
import org.chromium.base.TimeUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.EnsuresNonNullIf;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.annotations.RequiresNonNull;
import org.chromium.components.browser_ui.media.MediaSessionUma.MediaSessionActionSource;
import org.chromium.components.favicon.LargeIconBridge;
import org.chromium.content_public.browser.MediaSession;
import org.chromium.content_public.browser.MediaSessionObserver;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.Visibility;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContentsObserver;
import org.chromium.media_session.mojom.MediaSession.SuspendType;
import org.chromium.media_session.mojom.MediaSessionAction;
import org.chromium.services.media_session.MediaImage;
import org.chromium.services.media_session.MediaMetadata;
import org.chromium.services.media_session.MediaPosition;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.url.GURL;

import java.util.Collections;
import java.util.List;
import java.util.Set;

/**
 * Glue code that relays events from the {@link org.chromium.content.browser.MediaSession} for a
 * WebContents to a delegate (ultimately, to {@link MediaNotificationController}).
 */
@NullMarked
public class MediaSessionHelper implements MediaImageCallback {
    private static final String UNICODE_PLAY_CHARACTER = "\u25B6";
    @VisibleForTesting public static final int HIDE_NOTIFICATION_DELAY_MILLIS = 500;
    private static final long SYSTEM_SLEEP_THRESHOLD_MS = 1000L;
    private static final long INVALID_DEEP_SLEEP_TIME = -1L;

    private final Delegate mDelegate;
    private @Nullable WebContents mWebContents;
    @VisibleForTesting public @Nullable WebContentsObserver mWebContentsObserver;
    @VisibleForTesting public @Nullable MediaSessionObserver mMediaSessionObserver;
    private final MediaImageManager mMediaImageManager;
    private @Nullable Bitmap mPageMediaImage;
    @VisibleForTesting public @Nullable Bitmap mFavicon;
    private @Nullable Bitmap mCurrentMediaImage;
    // The origin of the media session. Defaults to an empty string to guarantee
    // a non-null origin when constructing MediaNotificationInfo before the origin is resolved.
    private String mOrigin = "";
    private int mPreviousVolumeControlStream = AudioManager.USE_DEFAULT_STREAM_TYPE;
    @VisibleForTesting public MediaNotificationInfo.@Nullable Builder mNotificationInfoBuilder;
    // The fallback title if |mPageMetadata| is null or its title is empty.
    private @Nullable String mFallbackTitle;
    // Set to true if favicon update callback was called at least once.
    private boolean mMaybeHasFavicon;
    // The metadata set by the page.
    private @Nullable MediaMetadata mPageMetadata;
    // The currently showing metadata.
    private @Nullable MediaMetadata mCurrentMetadata;
    private Set<Integer> mMediaSessionActions = Collections.emptySet();
    private @Nullable MediaPosition mMediaPosition;
    private final Handler mHandler;
    // The delayed task to hide notification. Hiding notification can be immediate or delayed.
    // Delayed hiding will schedule this delayed task to |mHandler|. The task will be canceled when
    // showing or immediate hiding.
    private @Nullable Runnable mHideNotificationDelayedTask;
    @VisibleForTesting public @Nullable LargeIconBridge mLargeIconBridge;

    // Used to override the MediaSession object get from WebContents. This is to work around the
    // static getter {@link MediaSession#fromWebContents()}.
    @VisibleForTesting public static @Nullable MediaSession sOverriddenMediaSession;

    public static void setOverriddenMediaSessionForTesting(@Nullable MediaSession mediaSession) {
        sOverriddenMediaSession = mediaSession;
        if (mediaSession != null) {
            ResettersForTesting.register(() -> sOverriddenMediaSession = null);
        }
    }

    public ScreenStateReceiver.ScreenStateObserver getScreenStateObserverForTesting() {
        return mScreenStateObserver;
    }

    public AudioBecomingNoisyReceiver.AudioBecomingNoisyObserver
            getAudioBecomingNoisyObserverForTesting() {
        return mAudioBecomingNoisyObserver;
    }

    // To track deep sleep duration between screen off and screen on.
    private long mDeepSleepTimeAtScreenOffMs = INVALID_DEEP_SLEEP_TIME;
    private boolean mIsPaused;
    private long mTimeOfLastUnplugPauseMs;

    // Tracks deep sleep across screen off/on to pause media on desktop after system suspension.
    private final ScreenStateReceiver.ScreenStateObserver mScreenStateObserver =
            new ScreenStateReceiver.ScreenStateObserver() {
                @Override
                public void onScreenOff(Context context, Intent intent) {
                    // Record deep sleep baseline to detect suspension when the screen turns back
                    // on.
                    mDeepSleepTimeAtScreenOffMs =
                            TimeUtils.elapsedRealtimeMillis() - TimeUtils.uptimeMillis();
                }

                @Override
                public void onScreenOn(Context context, Intent intent) {
                    // Only pause on desktop devices (e.g. laptop lid close) to avoid regressing
                    // background audio on standard Android phones.
                    if (!DeviceInfo.isDesktop()) return;

                    // If the baseline is INVALID_DEEP_SLEEP_TIME, we didn't observe a Screen Off
                    // event first.
                    if (mDeepSleepTimeAtScreenOffMs == INVALID_DEEP_SLEEP_TIME) return;

                    final long currentDeepSleepMs =
                            TimeUtils.elapsedRealtimeMillis() - TimeUtils.uptimeMillis();
                    final long sleepDeltaMs = currentDeepSleepMs - mDeepSleepTimeAtScreenOffMs;

                    // Reset the baseline now that we've processed the wake event.
                    mDeepSleepTimeAtScreenOffMs = INVALID_DEEP_SLEEP_TIME;

                    // If the device spent more than the threshold in deep sleep while the screen
                    // was off, we assume it was a true system suspension (e.g. laptop lid close).
                    if (sleepDeltaMs >= SYSTEM_SLEEP_THRESHOLD_MS
                            && !mIsPaused
                            && mMediaSessionObserver != null
                            && mMediaSessionObserver.getMediaSession() != null) {
                        MediaSessionUma.recordPause(MediaSessionActionSource.SYSTEM_SLEEP);
                        mMediaSessionObserver.getMediaSession().suspend(SuspendType.SYSTEM);
                    }
                }
            };

    // Handles actions when headphones are unplugged.
    private final AudioBecomingNoisyReceiver.AudioBecomingNoisyObserver
            mAudioBecomingNoisyObserver =
                    new AudioBecomingNoisyReceiver.AudioBecomingNoisyObserver() {
                        @Override
                        public void onAudioBecomingNoisy() {
                            if (mIsPaused) return;

                            boolean shouldPause =
                                    MediaFeatureMap.getInstance()
                                            .isEnabledInNative(
                                                    MediaFeatureList
                                                            .PAUSE_MEDIA_ON_HEADPHONE_UNPLUG);

                            if (mMediaSessionObserver != null
                                    && mMediaSessionObserver.getMediaSession() != null) {
                                RecordHistogram.recordBooleanHistogram(
                                        "Media.Android.AudioBecomingNoisyPaused", shouldPause);
                                if (shouldPause) {
                                    mTimeOfLastUnplugPauseMs = TimeUtils.elapsedRealtimeMillis();
                                    MediaSessionUma.recordPause(
                                            MediaSessionActionSource.HEADSET_UNPLUG);
                                    mMediaSessionObserver
                                            .getMediaSession()
                                            .suspend(SuspendType.SYSTEM);
                                }
                            }
                        }
                    };

    private final MediaNotificationListener mControlsListener =
            new MediaNotificationListener() {
                @Override
                public void onPlay(int actionSource) {
                    if (isNotificationHidingOrHidden()) return;

                    MediaSessionUma.recordPlay(
                            MediaSessionHelper.convertMediaActionSourceToUMA(actionSource));

                    if (mMediaSessionObserver.getMediaSession() == null) return;

                    mMediaSessionObserver.getMediaSession().resume(SuspendType.UI);
                }

                @Override
                public void onPause(int actionSource) {
                    if (isNotificationHidingOrHidden()) return;

                    MediaSessionUma.recordPause(
                            MediaSessionHelper.convertMediaActionSourceToUMA(actionSource));

                    mTimeOfLastUnplugPauseMs = 0;

                    if (mMediaSessionObserver.getMediaSession() == null) return;

                    int suspendType =
                            (actionSource == MediaNotificationListener.ACTION_SOURCE_HEADSET_UNPLUG)
                                    ? SuspendType.SYSTEM
                                    : SuspendType.UI;
                    mMediaSessionObserver.getMediaSession().suspend(suspendType);
                }

                @Override
                public void onStop(int actionSource) {
                    if (isNotificationHidingOrHidden()) return;

                    if (mMediaSessionObserver.getMediaSession() != null) {
                        mMediaSessionObserver.getMediaSession().stop();
                    }
                }

                @Override
                public void onMediaSessionAction(int action) {
                    if (!MediaSessionAction.isKnownValue(action)) return;
                    if (mMediaSessionObserver != null) {
                        assumeNonNull(mMediaSessionObserver.getMediaSession())
                                .didReceiveAction(action);
                    }
                }

                @Override
                public void onMediaSessionSeekTo(long pos) {
                    if (mMediaSessionObserver == null) return;
                    assumeNonNull(mMediaSessionObserver.getMediaSession()).seekTo(pos);
                }
            };

    private void hideNotificationDelayed() {
        if (mWebContentsObserver == null) return;
        if (mHideNotificationDelayedTask != null) return;

        mHideNotificationDelayedTask =
                () -> {
                    mHideNotificationDelayedTask = null;
                    hideNotificationInternal();
                };
        mHandler.postDelayed(mHideNotificationDelayedTask, HIDE_NOTIFICATION_DELAY_MILLIS);

        mNotificationInfoBuilder = null;
        mFavicon = null;
    }

    private void hideNotificationImmediately() {
        if (mWebContentsObserver == null) return;
        if (mHideNotificationDelayedTask != null) {
            mHandler.removeCallbacks(mHideNotificationDelayedTask);
            mHideNotificationDelayedTask = null;
        }

        hideNotificationInternal();
        mNotificationInfoBuilder = null;
    }

    /**
     * This method performs the common steps for hiding the notification. It should only be called
     * by {@link #hideNotificationDelayed()} and {@link #hideNotificationImmediately()}.
     */
    private void hideNotificationInternal() {
        mDelegate.hideMediaNotification();
        Activity activity = getActivity();
        if (activity != null) {
            activity.setVolumeControlStream(mPreviousVolumeControlStream);
        }
    }

    private void showNotification() {
        assert mNotificationInfoBuilder != null;
        if (mHideNotificationDelayedTask != null) {
            mHandler.removeCallbacks(mHideNotificationDelayedTask);
            mHideNotificationDelayedTask = null;
        }
        mDelegate.showMediaNotification(mNotificationInfoBuilder.build());
    }

    private MediaSessionObserver createMediaSessionObserver(MediaSession mediaSession) {
        return new MediaSessionObserver(mediaSession) {
            @Override
            public void mediaSessionDestroyed() {
                hideNotificationImmediately();
                cleanupMediaSessionObserver();
            }

            @Override
            public void mediaSessionStateChanged(boolean isControllable, boolean isPaused) {
                mIsPaused = isPaused;
                if (mTimeOfLastUnplugPauseMs > 0 && !isPaused) {
                    long delta = TimeUtils.elapsedRealtimeMillis() - mTimeOfLastUnplugPauseMs;
                    RecordHistogram.recordLongTimesHistogram(
                            "Media.Android.AudioBecomingNoisyPaused.TimeToResume", delta);
                    mTimeOfLastUnplugPauseMs = 0;
                }
                if (!isControllable) {
                    mTimeOfLastUnplugPauseMs = 0;
                    // Skip delayed hide work and volume stream reset when no notification is
                    // shown.
                    if (mNotificationInfoBuilder == null
                            && MediaFeatureList.sOptimizeMediaNotificationUpdatesAndroid
                                    .isEnabled()) {
                        return;
                    }
                    // Keep the hide delay even when locked so brief uncontrollable gaps (such as
                    // track transitions) do not stop the foreground service from the background.
                    hideNotificationDelayed();
                    return;
                }
                assumeNonNull(mWebContents);

                // Initialize fallback title from origin if no page title was set yet.
                maybeSetFallbackTitleFromOrigin(null);

                mCurrentMetadata = getMetadata();
                mCurrentMediaImage = getCachedNotificationImage();
                rebaseMediaPosition(isPaused);
                Intent contentIntent = mDelegate.createBringTabToFrontIntent();
                mNotificationInfoBuilder =
                        mDelegate
                                .createMediaNotificationInfoBuilder()
                                .setMetadata(mCurrentMetadata)
                                .setPaused(isPaused)
                                .setOrigin(mOrigin)
                                .setPrivate(mWebContents.isIncognito())
                                .setNotificationLargeIcon(mCurrentMediaImage)
                                .setMediaSessionImage(mPageMediaImage)
                                .setActions(
                                        MediaNotificationInfo.ACTION_PLAY_PAUSE
                                                | MediaNotificationInfo.ACTION_SWIPEAWAY
                                                | MediaNotificationInfo.ACTION_STOP)
                                .setContentIntent(contentIntent)
                                .setListener(mControlsListener)
                                .setMediaSessionActions(mMediaSessionActions)
                                .setMediaPosition(mMediaPosition);

                // Kick off a favicon fetch to use as fallback artwork, except in incognito
                // contents, which don't show the media icon. If a favicon arrives later, the
                // notification is updated with it; until then no artwork is shown.
                if (!mWebContents.isIncognito() && mCurrentMediaImage == null) {
                    fetchLargeFaviconImage();
                }
                showNotification();
                Activity activity = getActivity();
                if (activity != null) {
                    activity.setVolumeControlStream(AudioManager.STREAM_MUSIC);
                }
            }

            @Override
            public void mediaSessionMetadataChanged(@Nullable MediaMetadata metadata) {
                mPageMetadata = metadata;
                String previousOrigin = mOrigin;
                mOrigin = (metadata != null) ? metadata.getSourceTitle() : "";
                // If mFallbackTitle was previously tracking the old origin, update it to
                // the new origin without overriding any page title set via titleWasSet().
                maybeSetFallbackTitleFromOrigin(previousOrigin);
                updateNotificationMetadata();
            }

            @Override
            public void mediaSessionActionsChanged(Set<Integer> actions) {
                mMediaSessionActions = actions;
                updateNotificationActions();
            }

            @Override
            public void mediaSessionArtworkChanged(List<MediaImage> images) {
                mMediaImageManager.downloadImage(images, MediaSessionHelper.this);
                updateNotificationMetadata();
            }

            @Override
            public void mediaSessionPositionChanged(@Nullable MediaPosition position) {
                mMediaPosition = position;
                updateNotificationPosition();
            }

            /**
             * Adjust `mMediaPosition` so that it's unambiguous about what the current media time
             * is. Otherwise, when transitioning into the paused state, the platform won't know to
             * adjust the time from the `getLastUpdatedTime()`. This is especially bad since the
             * playback rate in the MediaPosition and `isPaused` don't always agree immediately; we
             * can find out about `isPaused` before being told of the final, playback rate = 0,
             * MediaPosition. To avoid this, we adjust the MediaPosition based on its current
             * playback rate, and update the playback rate to zero so that it's unambiguous.
             */
            private void rebaseMediaPosition(boolean isPaused) {
                if (mMediaPosition == null) return;

                long now = SystemClock.elapsedRealtime();
                long rebasedPosition =
                        mMediaPosition.getPosition()
                                + (long)
                                        ((now - mMediaPosition.getLastUpdatedTime())
                                                * mMediaPosition.getPlaybackRate());
                mMediaPosition =
                        new MediaPosition(
                                mMediaPosition.getDuration(),
                                rebasedPosition,
                                isPaused ? 0 : mMediaPosition.getPlaybackRate(),
                                now);
            }
        };
    }

    public void setWebContents(@Nullable WebContents webContents) {
        if (mWebContents == webContents) return;

        mWebContents = webContents;

        if (mWebContentsObserver != null) mWebContentsObserver.observe(null);

        if (webContents == null) {
            mWebContentsObserver = null;
            cleanupMediaSessionObserver();
            return;
        }

        if (mFallbackTitle == null && !TextUtils.isEmpty(webContents.getTitle())) {
            mFallbackTitle = sanitizeMediaTitle(webContents.getTitle());
        }

        mWebContentsObserver =
                new WebContentsObserver(webContents) {
                    @Override
                    public void didFinishNavigationInPrimaryMainFrame(NavigationHandle navigation) {
                        if (!navigation.hasCommitted()) {
                            return;
                        }
                        if (navigation.isSameDocument()) {
                            updateNotificationAttribution();
                            return;
                        }

                        String previousOrigin = mOrigin;
                        mOrigin = "";
                        mFavicon = null;
                        mPageMediaImage = null;
                        mPageMetadata = null;
                        // |mCurrentMetadata| selects either |mPageMetadata| or |mFallbackTitle|. As
                        // there is no guarantee {@link #titleWasSet()} will be called before or
                        // after this method, |mFallbackTitle| is not reset in this callback when it
                        // holds a page title set by {@link #titleWasSet()}. However, if
                        // |mFallbackTitle| was previously derived from |previousOrigin|, clear it
                        // along with |mOrigin| so the stale origin is not mistaken for a page
                        // title.
                        maybeSetFallbackTitleFromOrigin(previousOrigin);
                        mCurrentMetadata = getMetadata();
                        mMediaSessionActions = Collections.emptySet();

                        if (isNotificationHidingOrHidden()) return;

                        mDelegate.updateMediaNotificationInfoBuilder(mNotificationInfoBuilder);
                        mNotificationInfoBuilder.setOrigin(mOrigin);
                        mNotificationInfoBuilder.setNotificationLargeIcon(mFavicon);
                        mNotificationInfoBuilder.setMediaSessionImage(mPageMediaImage);
                        mNotificationInfoBuilder.setMetadata(mCurrentMetadata);
                        mNotificationInfoBuilder.setMediaSessionActions(mMediaSessionActions);
                        showNotification();
                    }

                    @Override
                    public void titleWasSet(String title) {
                        String newFallbackTitle = sanitizeMediaTitle(title);
                        if (!TextUtils.equals(mFallbackTitle, newFallbackTitle)) {
                            mFallbackTitle = newFallbackTitle;
                            updateNotificationMetadata();
                        }
                    }

                    @Override
                    public void onVisibilityChanged(@Visibility int visibility) {
                        // We should activate back the MediaSession eagerly when the WC is visible
                        // again because some old versions of Android will only notify the latest
                        // activated MediaSession. However, we shouldn't attempt to activate a
                        // session that isn't actually active as it needlessly triggers the entire
                        // internal MediaSession machinery.
                        if (visibility == Visibility.VISIBLE && !isNotificationHidingOrHidden()) {
                            mDelegate.activateAndroidMediaSession();
                        }
                    }

                    @Override
                    public void mediaSessionCreated(MediaSession mediaSession) {
                        setUpMediaSessionObserver(mediaSession);
                    }
                };

        MediaSession mediaSession = getMediaSession(webContents);
        setUpMediaSessionObserver(mediaSession);
    }

    private void setUpMediaSessionObserver(@Nullable MediaSession mediaSession) {
        if (mMediaSessionObserver != null
                && mediaSession == mMediaSessionObserver.getMediaSession()) {
            return;
        }

        cleanupMediaSessionObserver();
        if (mediaSession != null) {
            mMediaImageManager.setMediaSession(mediaSession);
            mMediaSessionObserver = createMediaSessionObserver(mediaSession);
        }
    }

    private void cleanupMediaSessionObserver() {
        mMediaImageManager.setMediaSession(null);
        if (mMediaSessionObserver == null) return;
        mMediaSessionObserver.stopObserving();
        mMediaSessionObserver = null;
        mMediaSessionActions = Collections.emptySet();
    }

    /** An interface for dispatching embedder-specific behavior. */
    public interface Delegate {
        /** Returns an intent that brings the associated web contents to the front. */
        Intent createBringTabToFrontIntent();

        /**
         * Returns the {@link LargeIconBridge} to be used while obtaining icons, or null if the
         * embedder doesn't provide a LargeIconService (e.g. WebView), in which case favicons won't
         * be used as fallback artwork.
         */
        @Nullable LargeIconBridge getLargeIconBridge();

        /**
         * Creates a {@link MediaNotificationInfo.Builder} with basic embedder-specific
         * initialization.
         */
        MediaNotificationInfo.Builder createMediaNotificationInfoBuilder();

        /**
         * Updates embedder-specific fields on an existing {@link MediaNotificationInfo.Builder}
         * when the hosting context, verification state, or primary main frame navigation changes.
         *
         * @return Whether any field on {@code builder} was modified.
         */
        default boolean updateMediaNotificationInfoBuilder(MediaNotificationInfo.Builder builder) {
            return false;
        }

        /** Shows a notification with the given metadata. */
        void showMediaNotification(MediaNotificationInfo notificationInfo);

        /** Hides the active notification. */
        void hideMediaNotification();

        /** Activates the Android MediaSession. */
        void activateAndroidMediaSession();
    }

    public MediaSessionHelper(WebContents webContents, Delegate delegate) {
        mDelegate = delegate;
        mMediaImageManager =
                new MediaImageManager(
                        MediaNotificationImageUtils.MINIMAL_MEDIA_IMAGE_SIZE_PX,
                        MediaNotificationImageUtils.getIdealMediaImageSize());
        mHandler = new Handler();
        setWebContents(webContents);

        Activity activity = getActivity();
        if (activity != null) {
            mPreviousVolumeControlStream = activity.getVolumeControlStream();
        }

        ScreenStateReceiver.addObserver(mScreenStateObserver);
        AudioBecomingNoisyReceiver.addObserver(mAudioBecomingNoisyObserver);
    }

    /**
     * Called when this object should no longer manage a media session because owning code no longer
     * requires it.
     */
    public void destroy() {
        mTimeOfLastUnplugPauseMs = 0;
        cleanupMediaSessionObserver();
        hideNotificationImmediately();
        if (mWebContentsObserver != null) mWebContentsObserver.observe(null);
        mWebContentsObserver = null;
        if (mLargeIconBridge != null) mLargeIconBridge.destroy();
        mLargeIconBridge = null;
        ScreenStateReceiver.removeObserver(mScreenStateObserver);
        AudioBecomingNoisyReceiver.removeObserver(mAudioBecomingNoisyObserver);
    }

    /**
     * Removes all the leading/trailing white spaces and the quite common unicode play character. It
     * improves the visibility of the title in the notification.
     *
     * @param title The original tab title, e.g. " ▶ Foo - Bar "
     * @return The sanitized tab title, e.g. "Foo - Bar"
     */
    private String sanitizeMediaTitle(String title) {
        title = title.trim();
        return title.startsWith(UNICODE_PLAY_CHARACTER) ? title.substring(1).trim() : title;
    }

    /**
     * Converts the {@link MediaNotificationListener} action source enum into the
     * {@link MediaSessionUma} one to ensure matching the histogram values.
     * @param source the source id, must be one of the ACTION_SOURCE_* constants defined in the
     *               {@link MediaNotificationListener} interface.
     * @return the corresponding histogram value.
     */
    public static @Nullable @MediaSessionActionSource Integer convertMediaActionSourceToUMA(
            int source) {
        if (source == MediaNotificationListener.ACTION_SOURCE_MEDIA_NOTIFICATION) {
            return MediaSessionActionSource.MEDIA_NOTIFICATION;
        } else if (source == MediaNotificationListener.ACTION_SOURCE_MEDIA_SESSION) {
            return MediaSessionActionSource.MEDIA_SESSION;
        } else if (source == MediaNotificationListener.ACTION_SOURCE_HEADSET_UNPLUG) {
            return MediaSessionActionSource.HEADSET_UNPLUG;
        }

        assert false;
        return null;
    }

    private @Nullable Activity getActivity() {
        if (mWebContents == null) return null;

        WindowAndroid windowAndroid = mWebContents.getTopLevelNativeWindow();
        if (windowAndroid == null) return null;

        return windowAndroid.getActivity().get();
    }

    /** Returns true if a large favicon might be found. */
    @RequiresNonNull("mWebContents")
    private boolean fetchLargeFaviconImage() {
        // The page does not have a favicon yet to fetch since onFaviconUpdated was never called.
        // Don't waste time trying to find it.
        if (!mMaybeHasFavicon) return false;

        GURL pageUrl = mWebContents.getLastCommittedUrl();
        int size = MediaNotificationImageUtils.MINIMAL_MEDIA_IMAGE_SIZE_PX;
        if (mLargeIconBridge == null) {
            mLargeIconBridge = mDelegate.getLargeIconBridge();
            if (mLargeIconBridge == null) return false;
        }
        LargeIconBridge.LargeIconCallback callback =
                new LargeIconBridge.LargeIconCallback() {
                    @Override
                    public void onLargeIconAvailable(
                            @Nullable Bitmap icon,
                            int fallbackColor,
                            boolean isFallbackColorDefault,
                            int iconType) {
                        setLargeIcon(icon);
                    }
                };

        return mLargeIconBridge.getLargeIconForUrl(pageUrl, size, callback);
    }

    /**
     * Refreshes embedder-specific attribution fields on the active notification if one is showing.
     * Only republishes the notification if the delegate modified the builder.
     */
    public void updateNotificationAttribution() {
        if (isNotificationHidingOrHidden()) return;

        if (mDelegate.updateMediaNotificationInfoBuilder(mNotificationInfoBuilder)) {
            showNotification();
        }
    }

    /**
     * Updates the best favicon if the given icon is better and the favicon is shown in
     * notification.
     */
    public void updateFavicon(@Nullable Bitmap icon) {
        if (icon == null) return;

        mMaybeHasFavicon = true;

        // Store the favicon only if notification is being shown. Otherwise the favicon is
        // obtained from large icon bridge when needed.
        if (isNotificationHidingOrHidden() || mPageMediaImage != null) return;

        // Disable favicons in notifications for low memory devices on O
        // where the notification icon is optional.
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O && SysUtils.isLowEndDevice()) return;

        if (!MediaNotificationImageUtils.isBitmapSuitableAsMediaImage(icon)) return;
        if (mFavicon != null
                && (icon.getWidth() < mFavicon.getWidth()
                        || icon.getHeight() < mFavicon.getHeight())) {
            return;
        }
        mFavicon = MediaNotificationImageUtils.downscaleIconToIdealSize(icon);
        updateNotificationImage(mFavicon);
    }

    /** Sets an icon which will preferentially be used in place of a smaller favicon. */
    public void setLargeIcon(@Nullable Bitmap icon) {
        if (isNotificationHidingOrHidden()) return;

        // A null icon means no favicon is available; the notification simply keeps showing
        // no artwork.
        if (icon != null) {
            updateFavicon(icon);
        }
    }

    /**
     * Updates {@link #mFallbackTitle} to track {@link #mOrigin} if uninitialized or if previously
     * derived from {@code previousOrigin}. Preserves real page titles set via {@link #titleWasSet}.
     */
    private void maybeSetFallbackTitleFromOrigin(@Nullable String previousOrigin) {
        if (TextUtils.isEmpty(mFallbackTitle)
                || (!TextUtils.isEmpty(previousOrigin)
                        && TextUtils.equals(mFallbackTitle, sanitizeMediaTitle(previousOrigin)))) {
            mFallbackTitle = sanitizeMediaTitle(mOrigin);
        }
    }

    /**
     * Updates the metadata in media notification. This method should be called whenever
     * |mPageMetadata| or |mFallbackTitle| is changed.
     */
    private void updateNotificationMetadata() {
        if (isNotificationHidingOrHidden()) return;

        MediaMetadata newMetadata = getMetadata();
        if (newMetadata.equals(mCurrentMetadata)) return;

        mCurrentMetadata = newMetadata;
        mNotificationInfoBuilder.setMetadata(mCurrentMetadata);
        mNotificationInfoBuilder.setOrigin(mOrigin);
        showNotification();
    }

    /**
     * @return The up-to-date MediaSession metadata. Returns the cached object like |mPageMetadata|
     * or |mCurrentMetadata| if it reflects the current state. Otherwise will return a new
     * {@link MediaMetadata} object.
     */
    private MediaMetadata getMetadata() {
        String artist = "";
        String album = "";
        String sourceTitle = mOrigin;
        if (mPageMetadata != null) {
            if (!TextUtils.isEmpty(mPageMetadata.getSourceTitle())) {
                sourceTitle = mPageMetadata.getSourceTitle();
            }
            if (!TextUtils.isEmpty(mPageMetadata.getTitle())) return mPageMetadata;

            artist = mPageMetadata.getArtist();
            album = mPageMetadata.getAlbum();
        }

        if (mCurrentMetadata != null
                && TextUtils.equals(mFallbackTitle, mCurrentMetadata.getTitle())
                && TextUtils.equals(artist, mCurrentMetadata.getArtist())
                && TextUtils.equals(album, mCurrentMetadata.getAlbum())
                && TextUtils.equals(sourceTitle, mCurrentMetadata.getSourceTitle())) {
            return mCurrentMetadata;
        }

        return new MediaMetadata(mFallbackTitle, artist, album, sourceTitle);
    }

    private void updateNotificationActions() {
        if (isNotificationHidingOrHidden()) return;

        mNotificationInfoBuilder.setMediaSessionActions(mMediaSessionActions);
        showNotification();
    }

    private void updateNotificationPosition() {
        if (isNotificationHidingOrHidden()) return;

        mNotificationInfoBuilder.setMediaPosition(mMediaPosition);
        showNotification();
    }

    @Override
    public void onImageDownloaded(@Nullable Bitmap image) {
        mPageMediaImage = MediaNotificationImageUtils.downscaleIconToIdealSize(image);
        mFavicon = null;
        updateNotificationImage(mPageMediaImage);
    }

    private void updateNotificationImage(@Nullable Bitmap newMediaImage) {
        if (mCurrentMediaImage == newMediaImage) return;

        mCurrentMediaImage = newMediaImage;

        if (isNotificationHidingOrHidden()) return;
        mNotificationInfoBuilder.setNotificationLargeIcon(mCurrentMediaImage);
        mNotificationInfoBuilder.setMediaSessionImage(mPageMediaImage);
        showNotification();
    }

    private @Nullable Bitmap getCachedNotificationImage() {
        if (mPageMediaImage != null) return mPageMediaImage;
        if (mFavicon != null) return mFavicon;
        return null;
    }

    @EnsuresNonNullIf(
            value = {"mNotificationInfoBuilder", "mMediaSessionObserver"},
            result = false)
    private boolean isNotificationHidingOrHidden() {
        if (mNotificationInfoBuilder == null) {
            return true;
        }
        assert mMediaSessionObserver != null;
        return false;
    }

    private @Nullable MediaSession getMediaSession(WebContents contents) {
        return (sOverriddenMediaSession != null)
                ? sOverriddenMediaSession
                : MediaSession.fromWebContents(contents);
    }
}
