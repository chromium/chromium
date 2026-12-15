// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.readaloud;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.modules.readaloud.PlaybackListener.State.PAUSED;
import static org.chromium.chrome.modules.readaloud.PlaybackListener.State.PLAYBACK_CREATION;
import static org.chromium.chrome.modules.readaloud.PlaybackListener.State.PLAYING;
import static org.chromium.chrome.modules.readaloud.PlaybackListener.State.STOPPED;

import android.app.Activity;
import android.content.Intent;
import android.os.Handler;
import android.os.Looper;
import android.util.LruCache;
import android.view.WindowManager;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import com.google.common.collect.ImmutableList;
import com.google.common.collect.ImmutableMap;
import com.google.common.hash.Hashing;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.Callback;
import org.chromium.base.CallbackController;
import org.chromium.base.Log;
import org.chromium.base.ObserverList;
import org.chromium.base.Promise;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.TraceEvent;
import org.chromium.base.UserData;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneShotCallback;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.Contract;
import org.chromium.build.annotations.EnsuresNonNullIf;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.actor.ui.ActorUiTabController;
import org.chromium.chrome.browser.browser_controls.BottomControlsStacker;
import org.chromium.chrome.browser.device.DeviceConditions;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.fullscreen.FullscreenOptions;
import org.chromium.chrome.browser.layouts.LayoutManager;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutStateProvider.LayoutStateObserver;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.OnUserLeaveHintObserver;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.readaloud.ReadAloudMetrics.ReasonForStoppingPlayback;
import org.chromium.chrome.browser.readaloud.exceptions.ReadAloudUnsupportedException;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.translate.TranslateBridge;
import org.chromium.chrome.browser.translate.TranslationObserver;
import org.chromium.chrome.browser.ui.side_ui.SideUiStateProvider;
import org.chromium.chrome.browser.user_education.UserEducationHelper;
import org.chromium.chrome.modules.readaloud.Feedback.FeedbackType;
import org.chromium.chrome.modules.readaloud.Feedback.NegativeFeedbackReason;
import org.chromium.chrome.modules.readaloud.Playback;
import org.chromium.chrome.modules.readaloud.PlaybackArgs;
import org.chromium.chrome.modules.readaloud.PlaybackArgs.PlaybackMode;
import org.chromium.chrome.modules.readaloud.PlaybackArgs.PlaybackModeSelectionEnablementStatus;
import org.chromium.chrome.modules.readaloud.PlaybackArgs.PlaybackVoice;
import org.chromium.chrome.modules.readaloud.PlaybackListener;
import org.chromium.chrome.modules.readaloud.Player;
import org.chromium.chrome.modules.readaloud.ReadAloudPlaybackHooks;
import org.chromium.chrome.modules.readaloud.ReadAloudPlaybackHooks.SendFeedbackCallback;
import org.chromium.chrome.modules.readaloud.ReadAloudPlaybackHooksFactory;
import org.chromium.chrome.modules.readaloud.contentjs.Extractor;
import org.chromium.chrome.modules.readaloud.contentjs.Highlighter;
import org.chromium.chrome.modules.readaloud.contentjs.Highlighter.Mode;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.content_public.browser.GlobalRenderFrameHostId;
import org.chromium.content_public.browser.WebContents;
import org.chromium.net.ConnectionType;
import org.chromium.net.NetworkChangeNotifier;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.url.GURL;

import java.time.Duration;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.function.Supplier;

/**
 * The main entrypoint component for Read Aloud feature. It's responsible for checking its
 * availability and triggering playback. Only instantiate after native is initialized.
 */
@NullMarked
public class ReadAloudController
        implements Player.Observer,
                Player.Delegate,
                PlaybackListener,
                NetworkChangeNotifier.ConnectionTypeObserver,
                ApplicationStatus.ActivityStateListener,
                ApplicationStatus.ApplicationStateListener,
                InsetObserver.WindowInsetObserver,
                OnUserLeaveHintObserver {
    private static final String TAG = "ReadAloudController";
    private static final Class<RestoreState> USER_DATA_KEY = RestoreState.class;
    // There may be multiple ReadAloudController instances created by different Chrome activities
    // (like CCT). They are kept here so they can signal each other to release playback.
    private static final HashSet<ReadAloudController> sInstances = new HashSet<>();

    private final Activity mActivity;
    private final MonotonicObservableSupplier<Profile> mProfileSupplier;
    private final OneshotSupplier<LayoutStateProvider> mLayoutStateProviderSupplier;
    private LayoutStateProvider.@Nullable LayoutStateObserver mLayoutStateObserver;

    private final ObserverList<Runnable> mReadabilityUpdateObserverList = new ObserverList<>();
    private static final int MAX_URL_ENTRIES = 300;
    private static final LruCache<Integer, ReadabilityInfo> sReadabilityInfoMap =
            new LruCache<>(MAX_URL_ENTRIES);
    private final HashSet<Integer> mPendingRequests = new HashSet<>();
    private final TabModel mTabModel;
    private final TabModel mIncognitoTabModel;
    @Nullable private Player mPlayerCoordinator;
    private final MonotonicObservableSupplier<LayoutManager> mLayoutManagerSupplier;
    private final UserEducationHelper mUserEducationHelper;
    private final @Nullable OneshotSupplier<SideUiStateProvider> mSideUiStateProviderSupplier;

    @Nullable private TabModelTabObserver mTabObserver;
    @Nullable private TabModelTabObserver mIncognitoTabObserver;

    private boolean mPausedForIncognito;

    /** The fullscreen state of the browser. */
    private final FullscreenManager mFullscreenManager;

    private final FullscreenManager.Observer mFullscreenObserver;

    private final BottomSheetController mBottomSheetController;
    private final BottomSheetObserver mBottomSheetObserver;
    private final BottomControlsStacker mBottomControlsStacker;
    private final ActivityLifecycleDispatcher mActivityLifecycleDispatcher;
    @Nullable private ReadAloudReadabilityHooks mReadabilityHooks;

    @Nullable private ReadAloudPlaybackHooks mPlaybackHooks;
    @Nullable private Highlighter mHighlighter;
    private Highlighter.@Nullable Config mHighlighterConfig;
    private @Nullable Extractor mExtractor;

    // Information tied to a playback. When playback is reset it should be set to null together
    //  with mActivePlaybackTabSupplier's value and mGlobalRenderFrameId
    @Nullable private Playback mPlayback;
    private final SettableNullableObservableSupplier<Tab> mActivePlaybackTabSupplier =
            ObservableSuppliers.createNullable();
    @Nullable private GURL mCurrentlyPlayingGurl;
    @Nullable private GlobalRenderFrameHostId mGlobalRenderFrameId;
    // Current tab playback data, or null if there is no playback.
    @Nullable private PlaybackData mCurrentPlaybackData;
    private long mDateModified;
    private int mPlaybackRequestGeneration;
    private int mVoicePreviewRequestGeneration;

    // Playback for voice previews
    @Nullable private Playback mVoicePreviewPlayback;

    private boolean mOnUserLeaveHint;
    private boolean mRestoringPlayer;
    private boolean mIsDestroyed;
    private boolean mIsScreenOnAndUnlocked = true;
    private boolean mKeepScreenOnFlagIsSet;
    private boolean mIsFullscreen;
    private boolean mHasBottomSheetThatActsAsBrowserControls;
    private boolean mHasKeyboardInsets;
    private boolean mIsInTabSwitcher;
    @Nullable private CallbackController mCallbackController;
    private final ReadAloudNativeBridge mNativeBridge = new ReadAloudNativeBridge();

    @Nullable private List<String> mUrls;
    private int mCurrentUrlIndex;
    private @Entrypoint int mEntrypoint;

    private final SendFeedbackCallback mSendFeedbackCallback =
            new SendFeedbackCallback() {
                @Override
                public void onSuccess() {}

                @Override
                public void onFailure(Throwable t) {
                    // Expected when playback stopped, the per-playback cap was
                    // reached or feedback is disallowed by policy.
                    Log.w(TAG, "Feedback was not sent.", t);
                }
            };

    /**
     * ReadAloud entrypoint defined in readaloud/enums.xml.
     *
     * <p>Do not reorder or remove items, only add new items before NUM_ENTRIES.
     */
    @IntDef({
        Entrypoint.OVERFLOW_MENU,
        Entrypoint.MAGIC_TOOLBAR,
        Entrypoint.RESTORED_PLAYBACK,
        Entrypoint.FEED_PLAYBACK
    })
    public @interface Entrypoint {
        int OVERFLOW_MENU = 0;
        int MAGIC_TOOLBAR = 1;
        int RESTORED_PLAYBACK = 2;
        int FEED_PLAYBACK = 3;

        // Be sure to also update enums.xml when updating these values.
        int NUM_ENTRIES = 4;
    }

    /** Clock to use so we can mock time in tests. */
    public interface Clock {
        long currentTimeMillis();
    }

    private static Clock sClock = System::currentTimeMillis;
    private static final long HOUR_TO_MS = Duration.ofHours(1).toMillis();

    static void setClockForTesting(Clock clock) {
        var oldValue = sClock;
        sClock = clock;
        ResettersForTesting.register(() -> sClock = oldValue);
  }

  @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
  static class ReadabilityInfo {
        private final Map<PlaybackArgs.PlaybackMode, ReadAloudReadabilityHooks.ReadabilityResult>
                mReadabilityInfoPerMode;
      private final long mResponseTimestamp;

        /**
         * Constructor.
         *
         * @param readabilityInfoPerMode Readability info per mode.
         * @param responseTimestamp Timestamp when readability request responded.
         */
        ReadabilityInfo(
                Map<PlaybackArgs.PlaybackMode, ReadAloudReadabilityHooks.ReadabilityResult>
                        readabilityInfoPerMode,
                long responseTimestamp) {
          mReadabilityInfoPerMode = readabilityInfoPerMode;
          mResponseTimestamp = responseTimestamp;
      }

      static ReadabilityInfo entirelyUnsupported(long responseTimestamp) {
            return new ReadabilityInfo(
                    ImmutableMap.of(
                            PlaybackArgs.PlaybackMode.CLASSIC,
                            new ReadAloudReadabilityHooks.ReadabilityResult(false, false),
                            PlaybackArgs.PlaybackMode.OVERVIEW,
                            new ReadAloudReadabilityHooks.ReadabilityResult(false, false)),
                    responseTimestamp);
      }

        static ReadabilityInfo forTimepoints(boolean timepointsSupported, long responseTimestamp) {
            return new ReadabilityInfo(
                    ImmutableMap.of(
                            PlaybackArgs.PlaybackMode.CLASSIC,
                            new ReadAloudReadabilityHooks.ReadabilityResult(
                                    true, timepointsSupported),
                            PlaybackArgs.PlaybackMode.OVERVIEW,
                            new ReadAloudReadabilityHooks.ReadabilityResult(
                                    true, timepointsSupported)),
                    responseTimestamp);
      }

        /** Returns a copy of this info with Overview marked unsupported; Classic is unchanged. */
        ReadabilityInfo withOverviewUnsupported() {
            return new ReadabilityInfo(
                    ImmutableMap.of(
                            PlaybackArgs.PlaybackMode.CLASSIC,
                            getReadabilityResultForMode(PlaybackArgs.PlaybackMode.CLASSIC),
                            PlaybackArgs.PlaybackMode.OVERVIEW,
                            new ReadAloudReadabilityHooks.ReadabilityResult(
                                    /* readable= */ false, /* supportsHighlighting= */ false)),
                    mResponseTimestamp);
        }

      boolean isReadable() {
            // For audio overviews, we don't account for the language in the
            // readability phase (we will check it during playback).
            return isReadable(PlaybackArgs.PlaybackMode.CLASSIC)
                    || (isAudioOverviewsAllowed()
                            && isReadable(PlaybackArgs.PlaybackMode.OVERVIEW));
      }

      boolean isReadable(String tabLanguage) {
        // A better version of readability that accounts for the page language.
          return isReadable(PlaybackArgs.PlaybackMode.CLASSIC)
                  || (isAudioOverviewsAllowed()
                      && isReadable(PlaybackArgs.PlaybackMode.OVERVIEW)
                      && isLanguageSupportedForOverview(tabLanguage));
      }

      boolean isReadable(PlaybackArgs.PlaybackMode mode) {
        return getReadabilityResultForMode(mode).readable;
      }

      long getResponseTime() {
            return mResponseTimestamp;
        }

        boolean getTimepointsSupported(PlaybackArgs.PlaybackMode mode) {
            return getReadabilityResultForMode(mode).supportsHighlighting;
        }

        private ReadAloudReadabilityHooks.ReadabilityResult getReadabilityResultForMode(
                PlaybackArgs.PlaybackMode mode) {
            if (mode == PlaybackMode.UNSPECIFIED) {
                mode = PlaybackMode.CLASSIC;
            }
            return mReadabilityInfoPerMode.getOrDefault(
                    mode,
                    new ReadAloudReadabilityHooks.ReadabilityResult(
                            /* readable= */ false, /* supportsHighlighting= */ false));
      }
  }

    // Information about a tab playback necessary for resuming later. Does not
    // include language or voice which should come from current tab state or
    // settings respectively.
    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public static class RestoreState implements UserData {
        // Tab to play.
        private final Tab mTab;
        // Paragraph index to resume from.
        private final int mParagraphIndex;
        // Optional - position within the paragraph to resume from.
        private final long mOffsetNanos;
        // True if audio should start playing immediately when this state is restored.
        private final boolean mPlaying;
        // Value of dateModified tag or 0
        private final long mDateModified;
        // URL of the page when the state was saved. Used to avoid playing a different page if
        // the tab navigates before the state is restored.
        private final GURL mSavedUrl;
        // Word to resume from if the saved playback was a NativePlayback. Always null for legacy.
        private final NativePlayback.@Nullable WordPosition mNativeWordPosition;

        /**
         * Constructor.
         *
         * @param controller Controller the state is captured from. Not retained.
         * @param tab Tab to play.
         * @param data Current PlaybackData which may be null if playback hasn't started yet.
         */
        RestoreState(
                ReadAloudController controller,
                Tab tab,
                @Nullable PlaybackData data,
                long dateModified) {
            this(controller, tab, data, /* shouldPlayOverride= */ null, dateModified);
        }

        /**
         * Constructor.
         *
         * @param controller Controller the state is captured from. Not retained.
         * @param tab Tab to play.
         * @param data Current PlaybackData which may be null if playback hasn't started yet.
         */
        RestoreState(
                ReadAloudController controller,
                Tab tab,
                @Nullable PlaybackData data,
                @Nullable Boolean shouldPlayOverride,
                long dateModified) {
            assert !GURL.isEmptyOrInvalid(tab.getUrl());
            mTab = tab;
            mSavedUrl = tab.getUrl();
            mDateModified = dateModified;
            if (data == null) {
                mParagraphIndex = 0;
                mOffsetNanos = 0L;
            } else {
                mParagraphIndex = data.paragraphIndex();
                mOffsetNanos = data.positionInParagraphNanos();
            }

            if (shouldPlayOverride != null) {
                mPlaying = shouldPlayOverride;
            } else {
                mPlaying = data == null ? true : data.state() != PAUSED && data.state() != STOPPED;
            }

            if (controller.mPlayback instanceof NativePlayback nativePlayback) {
                mNativeWordPosition = nativePlayback.getCurrentWordPosition();
            } else {
                mNativeWordPosition = null;
            }
        }

        Tab getTab() {
            return mTab;
        }

        GURL getSavedUrl() {
            return mSavedUrl;
        }

        /** Apply the saved playback state to {@code controller}. */
        void restore(ReadAloudController controller) {
            restore(
                    controller,
                    /* restorePlaybackPosition= */ true,
                    /* isRestoringPlayer= */ false);
        }

        void restore(
                ReadAloudController controller,
                boolean restorePlaybackPosition,
                boolean isRestoringPlayer) {
            if (GURL.isEmptyOrInvalid(mTab.getUrl())) {
                ReadAloudMetrics.recordEmptyURLPlayback(
                        Entrypoint.RESTORED_PLAYBACK, Entrypoint.NUM_ENTRIES);
                assert false;
                return;
            }
            controller.maybeInitializePlaybackHooks();
            controller
                    .createTabPlayback(
                            mTab,
                            mSavedUrl,
                            mDateModified,
                            Entrypoint.RESTORED_PLAYBACK,
                            isRestoringPlayer)
                    .then(
                            playback -> {
                                if (controller.mPlayback != playback) return;
                                assumeNonNull(controller.mPlayerCoordinator);
                                if (mPlaying) {
                                    controller.mPlayerCoordinator.playbackReady(
                                            playback, getInitialPlaybackState(playback));
                                    playback.play();
                                } else {
                                    controller.mPlayerCoordinator.playbackReady(playback, PAUSED);
                                }

                                // Native only: mNativeWordPosition is always null for legacy.
                                // The seek is queued before the text: distillation is async,
                                // and the utility holds seeks received before the text.
                                if (restorePlaybackPosition
                                        && mNativeWordPosition != null
                                        && playback instanceof NativePlayback nativePlayback) {
                                    nativePlayback.resumeFromWord(mNativeWordPosition);
                                }
                                if (restorePlaybackPosition
                                        && !(playback instanceof NativePlayback)
                                        && (mParagraphIndex != 0 || mOffsetNanos != 0)) {
                                    playback.seekToParagraph(
                                            mParagraphIndex, /* offsetNanos= */ mOffsetNanos);
                                }
                            },
                            exception -> {
                                assumeNonNull(exception);
                                Log.d(
                                        TAG,
                                        "Failed to restore playback state: %s",
                                        exception.getMessage());
                            });
        }
    }

    // State of playback that was interrupted by a voice preview and should be
    // restored when closing the voice menu.
    @Nullable private RestoreState mStateToRestoreOnVoiceMenuClose;
    // State of playback that was interrupted by backgrounding Chrome.
    @Nullable private RestoreState mStateToRestoreOnBringingToForeground;

    // Whether or not to highlight the page. Change will only have effect if
    // isHighlightingSupported() returns true.
    private final SettableNonNullObservableSupplier<Boolean> mHighlightingEnabled =
            ObservableSuppliers.createNonNull(false);

    // Whether or not to show the playback mode selector.
    private final SettableNonNullObservableSupplier<PlaybackModeSelectionEnablementStatus>
            mPlaybackModeSelectionEnabled =
                    ObservableSuppliers.createNonNull(
                            PlaybackModeSelectionEnablementStatus.FEATURE_DISABLED);

    // Voices populated by the native C++ ReadAloudService, keyed by language code.
    private final Map<String, List<PlaybackVoice>> mNativeVoiceCatalog = new HashMap<>();
    // Voices to show in voice selection menu.
    private final SettableMonotonicObservableSupplier<List<PlaybackVoice>> mCurrentLanguageVoices =
            ObservableSuppliers.createMonotonic();
    // Selected voice ID.
    private final SettableMonotonicObservableSupplier<String> mSelectedVoiceId =
            ObservableSuppliers.createMonotonic();

    private final SettableNonNullObservableSupplier<FeedbackType> mFeedbackType =
            ObservableSuppliers.createNonNull(FeedbackType.NONE);
    private final ActivityWindowAndroid mActivityWindowAndroid;

    /**
     * Wrapper for TranslationObserver that keeps track of the tab it is observing and the pointer
     * to the underlying native observer so that callers don't need to manage them.
     */
    private static class TranslationObserverImpl implements TranslationObserver {
        private @Nullable Tab mTab;
        private long mHandle;
        private @Nullable WebContents mWebContents;

        void observeTab(Tab tab) {
            stopObservingTab(mTab);

            // A tab's WebContents can change and we'll only find out later, so keep track of the
            // WebContents we registered the observer on.
            WebContents webContents = tab.getWebContents();
            if (webContents == null || webContents.isDestroyed()) {
                return;
            }

            mWebContents = webContents;
            mHandle = TranslateBridge.addTranslationObserver(mWebContents, this);
            mTab = tab;
        }

        // If `tab` isn't null, only stop observing if it matches the tab being observed.
        void stopObservingTab(@Nullable Tab tab) {
            if (tab != null && mTab != tab) {
                return;
            }

            if (mWebContents != null && !mWebContents.isDestroyed() && mHandle != 0L) {
                TranslateBridge.removeTranslationObserver(mWebContents, mHandle);
            }

            mTab = null;
            mHandle = 0L;
            mWebContents = null;
        }
    }

    private final TranslationObserverImpl mPlayingTabTranslationObserver =
            new TranslationObserverImpl() {
                @Override
                public void onIsPageTranslatedChanged(WebContents webContents) {
                    Tab activeTab = mActivePlaybackTabSupplier.get();
                    if (activeTab != null) {
                        maybeStopPlayback(
                                activeTab, ReasonForStoppingPlayback.TRANSLATION_STATE_CHANGE);
                    }
                }

                @Override
                public void onPageTranslated(
                        String sourceLanguage, String translatedLanguage, int errorCode) {
                    Tab activeTab = mActivePlaybackTabSupplier.get();
                    if (activeTab != null && errorCode == 0) {
                        maybeStopPlayback(
                                activeTab, ReasonForStoppingPlayback.TRANSLATION_STATE_CHANGE);
                    }
                }
            };

    private final TranslationObserverImpl mCurrentTabTranslationObserver =
            new TranslationObserverImpl() {
                @Override
                public void onIsPageTranslatedChanged(WebContents webContents) {
                    notifyReadabilityMayHaveChanged();
                }

                @Override
                public void onPageTranslated(
                        String sourceLanguage, String translatedLanguage, int errorCode) {
                    notifyReadabilityMayHaveChanged();
                }
            };

    /**
     * Kicks of readability check on a page load iff: the url is valid, no previous result is
     * available/pending and if a request has to be sent, the necessary conditions are satisfied.
     */
    private final ReadAloudReadabilityHooks.ReadabilityPerModeCallback mReadabilityPerModeCallback =
            new ReadAloudReadabilityHooks.ReadabilityPerModeCallback() {
                @Override
                public void onSuccess(
                        String url,
                        Map<PlaybackArgs.PlaybackMode, ReadAloudReadabilityHooks.ReadabilityResult>
                                readabilityPerMode) {
                    if (url.isEmpty() || url == null) {
                        assert false;
                        return;
                    }
                    ReadabilityInfo readabilityInfo =
                            new ReadabilityInfo(readabilityPerMode, sClock.currentTimeMillis());
                    boolean isReadable = readabilityInfo.isReadable();

                    Log.d(TAG, "onSuccess called for %s", url);
                    ReadAloudMetrics.recordIsPageReadable(isReadable);
                    ReadAloudMetrics.recordServerReadabilityResult(isReadable);
                    ReadAloudMetrics.recordIsPageReadabilitySuccessful(true);

                    // If destroy() was already called, stop now. Recording metrics should be okay.
                    if (mIsDestroyed) return;

                    int urlHash = urlToHash(url);
                    sReadabilityInfoMap.put(urlHash, readabilityInfo);
                    mPendingRequests.remove(urlHash);
                    notifyReadabilityMayHaveChanged();
                }

                @Override
                public void onFailure(String url, Throwable t) {
                    Log.d(TAG, "onFailure called for %s because %s", url, t);
                    ReadAloudMetrics.recordIsPageReadabilitySuccessful(false);
                    mPendingRequests.remove(urlToHash(url));
                }
            };

    private final PlaybackListener mVoicePreviewPlaybackListener =
            new PlaybackListener() {
                @Override
                public void onPlaybackDataChanged(PlaybackData data) {
                    if (data.state() == PlaybackListener.State.STOPPED) {
                        destroyVoicePreview();
                    }
                }
            };

    private final Callback<Boolean> mHighlightingEnabledObserver =
            this::onHighlightingEnabledChanged;

    public ReadAloudController(
            Activity activity,
            MonotonicObservableSupplier<Profile> profileSupplier,
            TabModel tabModel,
            TabModel incognitoTabModel,
            BottomSheetController bottomSheetController,
            BottomControlsStacker bottomControlsStacker,
            MonotonicObservableSupplier<LayoutManager> layoutManagerSupplier,
            ActivityWindowAndroid activityWindowAndroid,
            ActivityLifecycleDispatcher activityLifecycleDispatcher,
            OneshotSupplier<LayoutStateProvider> layoutStateProviderSupplier,
            FullscreenManager fullscreenManager,
            @Nullable OneshotSupplier<SideUiStateProvider> sideUiStateProviderSupplier) {
        sInstances.add(this);
        mCallbackController = new CallbackController();
        mActivity = activity;
        mProfileSupplier = profileSupplier;
        mSideUiStateProviderSupplier = sideUiStateProviderSupplier;
        new OneShotCallback<>(mProfileSupplier, this::onProfileAvailable);
        mTabModel = tabModel;
        mIncognitoTabModel = incognitoTabModel;
        mBottomSheetController = bottomSheetController;
        mBottomControlsStacker = bottomControlsStacker;
        mLayoutManagerSupplier = layoutManagerSupplier;
        ApplicationStatus.registerApplicationStateListener(this);
        ApplicationStatus.registerStateListenerForActivity(this, mActivity);
        mActivityWindowAndroid = activityWindowAndroid;
        mActivityLifecycleDispatcher = activityLifecycleDispatcher;
        mActivityLifecycleDispatcher.register(this);
        mUserEducationHelper =
                new UserEducationHelper(
                        activity,
                        (Supplier<@Nullable Profile>) mProfileSupplier,
                        new Handler(Looper.getMainLooper()));
        new TapToSeekSelectionManager(this, mActivePlaybackTabSupplier);
        if (NetworkChangeNotifier.isInitialized()) {
            NetworkChangeNotifier.addConnectionTypeObserver(this);
        }
        mLayoutStateProviderSupplier = layoutStateProviderSupplier;
        mLayoutStateProviderSupplier.onAvailable(
                mCallbackController.makeCancelable(this::addLayoutStateObserver));
        mFullscreenManager = fullscreenManager;
        mFullscreenObserver =
                new FullscreenManager.Observer() {
                    @Override
                    public void onEnterFullscreen(Tab tab, FullscreenOptions options) {
                        mIsFullscreen = true;
                        maybeHidePlayer();
                    }

                    @Override
                    public void onExitFullscreen(Tab tab) {
                        mIsFullscreen = false;
                        maybeShowPlayer();
                    }
                };

        mFullscreenManager.addObserver(mFullscreenObserver);

        mBottomSheetObserver =
                new BottomSheetObserver() {
                    @Override
                    public void onSheetContentChanged(@Nullable BottomSheetContent newContent) {
                        if (newContent == null) {
                            mHasBottomSheetThatActsAsBrowserControls = false;
                            maybeShowPlayer();
                        } else if (newContent.actsAsBrowserControls()) {
                            mHasBottomSheetThatActsAsBrowserControls = true;
                            pause();
                            maybeHidePlayer();
                        } else {
                            mHasBottomSheetThatActsAsBrowserControls = false;
                        }
                    }
                };
        mBottomSheetController.addObserver(mBottomSheetObserver);
    }

    private void addLayoutStateObserver(LayoutStateProvider layoutStateProvider) {
        mLayoutStateObserver =
                new LayoutStateObserver() {

                    @Override
                    public void onStartedShowing(@LayoutType int layoutType) {
                        if (layoutType == LayoutType.HUB) {
                            mIsInTabSwitcher = true;
                            maybeHidePlayer();
                        }
                    }

                    @Override
                    public void onFinishedHiding(@LayoutType int layoutType) {
                        if (layoutType == LayoutType.HUB) {
                            mIsInTabSwitcher = false;
                            maybeShowPlayer();
                        }
                    }
                };
        layoutStateProvider.addObserver(mLayoutStateObserver);
    }

    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public void onProfileAvailable(Profile profile) {
        TraceEvent.begin("ReadAloudController#onProfileAvailable");
        // Initialize native C++ ReadAloudService binding when native Read Aloud is enabled.
        if (ReadAloudFeatures.isNativeEnabled()) {
            mNativeBridge.initialize(profile, this);
            mNativeBridge.initVoices();
        }
        ReadAloudReadabilityHooksFactory factory =
                ServiceLoaderUtil.maybeCreate(ReadAloudReadabilityHooksFactory.class);
        if (factory != null) {
            mReadabilityHooks = factory.create(mActivity.getApplicationContext(), profile);
        } else {
            mReadabilityHooks =
                    new ReadAloudReadabilityHooksUpstreamImpl(
                            mActivity.getApplicationContext(), profile);
        }
        if (mReadabilityHooks.isEnabled()) {
            boolean isAllowed = ReadAloudFeatures.isAllowed(profile);
            ReadAloudMetrics.recordIsUserEligible(isAllowed);
            if (!isAllowed) {
                ReadAloudMetrics.recordIneligibilityReason(
                        ReadAloudFeatures.getIneligibilityReason());
            }
            boolean highlightingEnabled = ReadAloudPrefs.isHighlightingEnabled(getPrefService());
            mHighlightingEnabled.set(highlightingEnabled);
            mHighlightingEnabled.addSyncObserverAndCallIfNonNull(mHighlightingEnabledObserver);
            ReadAloudMetrics.recordHighlightingEnabledOnStartup(highlightingEnabled);
            mTabObserver =
                    new TabModelTabObserver(mTabModel) {
                        @Override
                        public void onLoadStarted(Tab tab, boolean toDifferentDocument) {
                            if (tab != null && toDifferentDocument) {
                                maybeHandleTabReload(tab, tab.getUrl());
                                maybeStopPlayback(
                                        tab,
                                        ReasonForStoppingPlayback.NAVIGATION_WITHIN_PLAYING_TAB);
                            }
                        }

                        @Override
                        public void onUrlUpdated(Tab tab) {
                            Tab currentlyPlayingTab = mActivePlaybackTabSupplier.get();
                            if (currentlyPlayingTab != null
                                    && currentlyPlayingTab.getId() == tab.getId()
                                    && mCurrentlyPlayingGurl != null
                                    && !mCurrentlyPlayingGurl.equals(tab.getUrl())) {
                                maybeStopPlayback(
                                        tab,
                                        ReasonForStoppingPlayback.NAVIGATION_WITHIN_PLAYING_TAB);
                            }
                        }

                        @Override
                        public void onActivityAttachmentChanged(
                                Tab tab, @Nullable WindowAndroid window) {
                            super.onActivityAttachmentChanged(tab, window);
                            Tab activeTab = mActivePlaybackTabSupplier.get();
                            if (activeTab != null && activeTab.getId() == tab.getId()) {
                                Log.d(TAG, "Saving state");
                                RestoreState state =
                                        new RestoreState(
                                                ReadAloudController.this,
                                                activeTab,
                                                mCurrentPlaybackData,
                                                mDateModified);
                                tab.getUserDataHost().setUserData(USER_DATA_KEY, state);
                            }
                            maybeStopPlayback(
                                    tab, ReasonForStoppingPlayback.ACTIVITY_ATTACHEMENT_CHANGED);
                            mCurrentTabTranslationObserver.stopObservingTab(tab);
                        }

                        @Override
                        public void didFirstVisuallyNonEmptyPaint(Tab tab) {
                            if (tab != null && !GURL.isEmptyOrInvalid(tab.getUrl())) {
                                PostTask.postDelayedTask(
                                        TaskTraits.UI_DEFAULT,
                                        () -> maybeCheckReadability(tab),
                                        ReadAloudFeatures.getReadabilityDelayMsAfterPageLoad());
                            }
                        }

                        @Override
                        public void onTabSelected(Tab tab) {
                            mCurrentTabTranslationObserver.stopObservingTab(null);

                            // This method is called when a tab is manually selected by user or
                            // other reason, for example opening a new tab.
                            // For redirects, it will be called multiple times - for the original
                            // url and then the destination url. Because of that we should not use
                            // this method to trigger readability.
                            super.onTabSelected(tab);
                            if (tab != null
                                    && !tab.isDestroyed()
                                    && !GURL.isEmptyOrInvalid(tab.getUrl())) {
                                if (mPausedForIncognito) {
                                    mPausedForIncognito = false;
                                    if (mPlayback != null) {
                                        assumeNonNull(mPlayerCoordinator);
                                        mPlayerCoordinator.restorePlayers();
                                    }
                                }
                                RestoreState restored =
                                        tab.getUserDataHost().getUserData(USER_DATA_KEY);
                                if (restored != null) {
                                    Log.d(
                                            TAG,
                                            "Restore state: swapping tab from the old activity with"
                                                    + " this one");
                                    restored.restore(
                                            ReadAloudController.this,
                                            /* restorePlaybackPosition= */ true,
                                            /* isRestoringPlayer= */ true);
                                    tab.getUserDataHost().removeUserData(USER_DATA_KEY);
                                }
                                maybeAddTranslationObserver(tab);
                            }
                        }

                        @Override
                        public void willCloseTabs(
                                List<Tab> tabs, boolean isAllTabs, boolean allowUndo) {
                            for (Tab tab : tabs) {
                                maybeStopPlayback(tab, ReasonForStoppingPlayback.TAB_CLOSED);
                                // Make sure our translation observers are removed before tab's
                                // WebContents is destroyed.
                                removeTranslationObservers(tab);
                            }
                        }

                        @Override
                        public void onDestroyed(Tab tab) {
                            // Make sure our translation observers are removed before tab's
                            // WebContents is destroyed.
                            removeTranslationObservers(tab);
                        }

                        @Override
                        public void onContentChanged(Tab tab) {
                            // Required to register the observer on navigation and reload, since it
                            // isn't safe to do in onPageLoadStarted().
                            mCurrentTabTranslationObserver.stopObservingTab(tab);
                            maybeAddTranslationObserver(tab);

                            if (tab == mActivePlaybackTabSupplier.get()) {
                                mPlayingTabTranslationObserver.stopObservingTab(tab);
                            }
                        }

                        private void maybeAddTranslationObserver(Tab tab) {
                            if (isURLReadAloudSupported(tab.getUrl())) {
                                mCurrentTabTranslationObserver.observeTab(tab);
                            }
                        }
                    };

            mIncognitoTabObserver =
                    new TabModelTabObserver(mIncognitoTabModel) {
                        @Override
                        protected void onTabSelected(Tab tab) {
                            super.onTabSelected(tab);
                            if (tab == null || !tab.isIncognito()) {
                                return;
                            }

                            if (mPlayback != null && !mPausedForIncognito) {
                                mPlayback.pause();
                                assumeNonNull(mPlayerCoordinator).hidePlayers();
                                mPausedForIncognito = true;
                            }
                        }
                    };

            InsetObserver insetObserver = mActivityWindowAndroid.getInsetObserver();
            if (insetObserver != null) {
                insetObserver.addObserver(this);
            }
        }
        TraceEvent.end("ReadAloudController#onProfileAvailable");
    }

    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public void maybeCheckReadability(Tab tab) {
        if (!isAvailable()) {
            return;
        }
        if (!ReadAloudFeatures.isNativeEnabled() && mReadabilityHooks == null) {
            return;
        }
        if (mProfileSupplier.get() == null || !mProfileSupplier.get().isNativeInitialized()) {
            return;
        }
        if (tab.isShowingErrorPage()) {
            return;
        }
        GURL url = tab.getUrl();
        if (!isURLReadAloudSupported(url)) {
            ReadAloudMetrics.recordIsPageReadable(false);
            return;
        }
        String urlSpec = stripUserData(url).getSpec();
        int urlSpecHash = urlToHash(urlSpec);
        if (mPendingRequests.contains(urlSpecHash)) {
            return;
        }
        ReadabilityInfo info = getReadabilityInfoIfUnexpired(urlSpecHash);
        if (info != null) {
            ReadAloudMetrics.recordIsPageReadable(info.isReadable());
            return;
        }
        if (ReadAloudFeatures.isNativeEnabled()) {
            if (mNativeBridge.isInitialized()) {
                mPendingRequests.add(urlSpecHash);
                mNativeBridge.checkReadability(url);
            }
        } else if (mReadabilityHooks != null) {
            mPendingRequests.add(urlSpecHash);
            mReadabilityHooks.isPageReadable(urlSpec, mReadabilityPerModeCallback);
        }
    }

    @Nullable
    private ReadabilityInfo getReadabilityInfoIfUnexpired(int sanitizedUrlHash) {
        ReadabilityInfo info = sReadabilityInfoMap.get(sanitizedUrlHash);
        if (info != null) {
            Long retrievalDate = info.getResponseTime();
            if (retrievalDate != null && sClock.currentTimeMillis() - retrievalDate <= HOUR_TO_MS) {
                return info;
            }
            sReadabilityInfoMap.remove(sanitizedUrlHash);
            notifyReadabilityMayHaveChanged();
        }
        return null;
    }

    /**
     * Checks if URL is supported by Read Aloud before sending a readability request. Read Aloud
     * won't be supported on the following URLs:
     *
     * <ul>
     *   <li>pages without an HTTP(S) scheme
     *   <li>myaccount.google.com and myactivity.google.com
     *   <li>www.google.com/...
     *   <li>Based on standards.google/processes/domains/domain-guidelines-by-use-case,
     *       www.google.com/... is reserved for Search features and content.
     * </ul>
     */
    public boolean isURLReadAloudSupported(GURL url) {
        return !GURL.isEmptyOrInvalid(url)
                && (url.getScheme().equals(UrlConstants.HTTP_SCHEME)
                        || url.getScheme().equals(UrlConstants.HTTPS_SCHEME))
                && !url.getSpec().startsWith(UrlConstants.GOOGLE_ACCOUNT_HOME_URL)
                && !url.getSpec().startsWith(UrlConstants.MY_ACTIVITY_HOME_URL)
                && !url.getSpec().startsWith(UrlConstants.GOOGLE_URL);
    }

    /**
     * Checks if Read Aloud is supported which is true iff: user is not in the incognito mode and
     * user opted into "Make searches and browsing better".
     */
    public boolean isAvailable() {
        return ReadAloudFeatures.isAllowed(assertNonNull(mProfileSupplier.get()));
    }

    private boolean isTabUnavailableForReadAloud(@Nullable Tab tab) {
      // If we don't have a valid Profile, playback won't work.
        // TODO(crbug.com/41491180): Remove when valid profile is guaranteed.
      return tab == null
                || GURL.isEmptyOrInvalid(tab.getUrl())
                || tab.getWebContents() == null
                || mProfileSupplier.get() == null
                || !mProfileSupplier.get().isNativeInitialized()
                || DeviceConditions.getCurrentNetConnectionType(mActivity.getApplicationContext())
                        == ConnectionType.CONNECTION_NONE
                // TODO(crbug.com/363326024): Remove once feature is supported for PDF.
                || (tab.isNativePage() && assumeNonNull(tab.getNativePage()).isPdf());
    }

    @Nullable
    @VisibleForTesting(otherwise = VisibleForTesting.PRIVATE)
    ReadabilityInfo getReadabilityInfoForTab(@Nullable Tab tab) {
        if (isTabUnavailableForReadAloud(tab) || !isAvailable()) {
            return null;
        }
        int sanitizedUrlHash = urlToHash(stripUserData(assumeNonNull(tab).getUrl()).getSpec());
        return getReadabilityInfoIfUnexpired(sanitizedUrlHash);
    }

    /** Returns true if the web contents within current Tab is readable. */
    @Contract("null -> false")
    public boolean isReadable(@Nullable Tab tab) {
        if (isTabUnavailableForReadAloud(tab)) {
            return false;
        }
        Tab nonNullTab = assumeNonNull(tab);
        if (ReadAloudFeatures.isNativeEnabled()) {
            ReadabilityInfo info = getReadabilityInfoForTab(nonNullTab);
            if (info == null || !info.isReadable()) {
                return false;
            }
            // Hide entry points for languages with no available voices.
            List<PlaybackVoice> voices =
                    getVoicesForLanguage(getLanguageForNewPlayback(nonNullTab));
            return voices != null && !voices.isEmpty();
        }
        TabLanguageStatus tabLanguageStatus = isTabLanguageSupported(nonNullTab);
        if (tabLanguageStatus.mSupported) {
            ReadabilityInfo info = getReadabilityInfoForTab(nonNullTab);
            if (info != null) {
                if (ReadAloudFeatures.shouldConsiderLanguageInOverviewReadability()) {
                    return info.isReadable(tabLanguageStatus.mLanguage);
                }
                return info.isReadable();
            }
        }
        return false;
    }

    /**
     * Returns which mode would be played if the user chooses to listen to this page, or UNSPECIFIED
     * if unsupported.
     */
    public PlaybackMode getModeToPlay(@Nullable Tab tab) {
        // If we don't have a valid Profile, playback won't work.
        // TODO(crbug.com/41491180): Remove when valid profile is guaranteed.
        if (isTabUnavailableForReadAloud(tab)) {
            return PlaybackMode.UNSPECIFIED;
        }

        Tab nonNullTab = assumeNonNull(tab);
        if (ReadAloudFeatures.isNativeEnabled()) {
            return isReadable(nonNullTab) ? PlaybackMode.CLASSIC : PlaybackMode.UNSPECIFIED;
        }

        TabLanguageStatus tabLanguageStatus = isTabLanguageSupported(nonNullTab);
        if (tabLanguageStatus.mSupported) {
            ReadabilityInfo info = getReadabilityInfoForTab(nonNullTab);
            if (info != null
                    && (ReadAloudFeatures.shouldConsiderLanguageInOverviewReadability()
                            ? info.isReadable(tabLanguageStatus.mLanguage)
                            : info.isReadable())) {
                List<PlaybackMode> playbackModes =
                        getPlaybackModesForNewPlayback(info, tabLanguageStatus.mLanguage);
                return playbackModes.size() > 0 ? playbackModes.get(0) : PlaybackMode.UNSPECIFIED;
            }
        }
        return PlaybackMode.UNSPECIFIED;
    }

    /**
     * Add a runnable to be called when new readability information is available for any page.
     * Listeners can then call isReadable() to check a tab's readability.
     *
     * @param runnable Runnable called when a readability check succeeds or when a page is
     *     translated.
     */
    public void addReadabilityUpdateListener(Runnable runnable) {
        mReadabilityUpdateObserverList.addObserver(runnable);
    }

    /**
     * Remove a runnable previously registered with addReadabilityUpdateListener. No effect if
     * runnable was not added.
     *
     * @param runnable Runnable to remove.
     */
    public void removeReadabilityUpdateListener(Runnable runnable) {
        mReadabilityUpdateObserverList.removeObserver(runnable);
    }

    /** Returns true if the tab's current language is supported by the available voices. */
    private TabLanguageStatus isTabLanguageSupported(Tab tab) {
        if (mReadabilityHooks == null) {
            return new TabLanguageStatus("und", false);
        }

        String playbackLanguage = getLanguageForNewPlayback(tab);
        return new TabLanguageStatus(playbackLanguage, mReadabilityHooks.getCompatibleLanguages().contains(playbackLanguage));
    }

    /**
     * Returns true if playback is being restored for a previously playing tab. True from
     * onTabSelected() until the mini player is fully shown.
     */
    public boolean isRestoringPlayer() {
        return mRestoringPlayer;
    }

    /**
     * Play the overview for a list of urls, creating and showing the player if it isn't already
     * showing.
     */
    public void playOverviewForUrls(List<String> urls, @Entrypoint int entrypoint) {
        if (urls == null || urls.isEmpty()) return;

        maybeInitializePlaybackHooks();

        mUrls = urls;
        mCurrentUrlIndex = 0;
        mEntrypoint = entrypoint;
        playOverviewForCurrentUrl();
    }

    private void playOverviewForCurrentUrl() {
        assert mUrls != null;
        final String url = mUrls.get(mCurrentUrlIndex);
        createOverviewPlaybackForUrl(new GURL(url), 0, mEntrypoint)
                .then(
                        playback -> {
                            if (mPlayback != playback) return;
                            assumeNonNull(mPlayerCoordinator)
                                    .playbackReady(playback, getInitialPlaybackState(playback));
                            playback.play();
                            ReadAloudMetrics.recordPlaybackStarted();
                        },
                        exception -> {
                            Log.d(TAG, "playTab failed: %s", assumeNonNull(exception).getMessage());
                        });
    }

    /**
     * Play the tab, creating and showing the player if it isn't already showing. No effect if tab's
     * URL is the same as the URL that is already playing.
     *
     * @param tab Tab to play.
     */
    public void playTab(Tab tab, @Entrypoint int entrypoint) {
        // Pin the requested URL now. Startup is asynchronous and the tab may navigate before
        // playback is created, in which case playback must not start on the new page.
        final GURL requestedUrl = tab.getUrl();
        Callback<Boolean> playTabImplCallback =
                (confirmed) -> {
                    if (confirmed) {
                        playTabImpl(tab, requestedUrl, entrypoint);
                    }
                };
        if (mCallbackController != null) {
            playTabImplCallback = mCallbackController.makeCancelable(playTabImplCallback);
        }

        ActorUiTabController controller = ActorUiTabController.from(tab);
        if (controller == null
                || !controller.showTaskAbortConfirmationDialog(playTabImplCallback)) {
            playTabImplCallback.onResult(true);
        }
    }

    private void playTabImpl(Tab tab, GURL requestedUrl, @Entrypoint int entrypoint) {
        if (!isReadable(tab)) {
            ReadAloudMetrics.recordPlaybackWithoutReadabilityCheck(
                    entrypoint, Entrypoint.NUM_ENTRIES);
            if (GURL.isEmptyOrInvalid(tab.getUrl())) {
                ReadAloudMetrics.recordEmptyURLPlayback(entrypoint, Entrypoint.NUM_ENTRIES);
            }
        }

        // Should rarely ever happen since the profile has to be established for a readability check
        // to show the entrypoint.
        if (mProfileSupplier.get() == null) {
            return;
        }

        if (ReadAloudFeatures.isNativeEnabled() && !ReadAloudPrefs.isOptedIn(getPrefService())) {
            ModalDialogManager modalDialogManager = mActivityWindowAndroid.getModalDialogManager();
            if (modalDialogManager != null) {
                showOptInDialog(tab, requestedUrl, entrypoint, modalDialogManager);
            }
            return;
        }

        playTabAfterOptIn(tab, requestedUrl, entrypoint);
    }

    private void showOptInDialog(
            Tab tab,
            GURL requestedUrl,
            @Entrypoint int entrypoint,
            ModalDialogManager modalDialogManager) {
        maybeInitializePlaybackHooks();
        Player playerCoordinator = assumeNonNull(mPlayerCoordinator);
        playerCoordinator.showOptInDialog(
                modalDialogManager,
                (accepted) -> {
                    if (mIsDestroyed) {
                        return;
                    }
                    if (accepted) {
                        ReadAloudPrefs.setOptedIn(getPrefService(), true);
                        if (tab.isDestroyed()
                                || tab.isClosing()
                                || GURL.isEmptyOrInvalid(tab.getUrl())) {
                            playerCoordinator.dismissPlayers();
                            return;
                        }
                        playTabAfterOptIn(tab, requestedUrl, entrypoint);
                    }
                });
    }

    private void playTabAfterOptIn(Tab tab, GURL requestedUrl, @Entrypoint int entrypoint) {
        // There may be a saved playback state if another ReadAloudController instance interrupted
        // this one. Restore it if the entrypoint is showing on the same tab and page, otherwise
        // clear state (e.g. the tab navigated while in the background) and start a new playback.
        if (mStateToRestoreOnBringingToForeground != null) {
            if (mStateToRestoreOnBringingToForeground.getTab() == tab
                    && isSamePage(
                            mStateToRestoreOnBringingToForeground.getSavedUrl(), requestedUrl)) {
                restoreStateOnForeground();
                return;
            } else {
                mStateToRestoreOnBringingToForeground = null;
            }
        }

        extractDateModified(tab)
                .then(
                        timestamp -> {
                            ReadAloudMetrics.recordHasDateModified(true);
                            playTabWithDateModified(tab, requestedUrl, timestamp, entrypoint);
                        },
                        exception -> {
                            ReadAloudMetrics.recordHasDateModified(false);
                            playTabWithDateModified(tab, requestedUrl, 0L, entrypoint);
                        });
    }

    private void playTabWithDateModified(
            Tab tab, GURL requestedUrl, long dateModified, @Entrypoint int entrypoint) {
        createTabPlayback(
                        tab, requestedUrl, dateModified, entrypoint, /* isRestoringPlayer= */ false)
                .then(
                        playback -> {
                            if (mPlayback != playback) return;
                            mDateModified = dateModified;
                            assumeNonNull(mPlayerCoordinator)
                                    .playbackReady(playback, getInitialPlaybackState(playback));
                            playback.play();
                            ReadAloudMetrics.recordPlaybackStarted();
                        },
                        exception -> {
                            Log.d(TAG, "playTab failed: %s", assumeNonNull(exception).getMessage());
                        });
    }

    private static @PlaybackListener.State int getInitialPlaybackState(Playback playback) {
        // Native starts asynchronously; keep loading screen until ready.
        return playback instanceof NativePlayback ? PLAYBACK_CREATION : PLAYING;
    }

    private Promise<Long> extractDateModified(Tab tab) {
        assert !GURL.isEmptyOrInvalid(tab.getUrl());
        maybeInitializePlaybackHooks();
        if (mExtractor == null) {
            mExtractor = assumeNonNull(mPlaybackHooks).createExtractor();
        }
        return mExtractor.getDateModified(tab);
    }

    private void maybeInitializePlaybackHooks() {
        if (mPlaybackHooks == null) {
            ReadAloudPlaybackHooksFactory factory =
                    ServiceLoaderUtil.maybeCreate(ReadAloudPlaybackHooksFactory.class);
            if (factory != null) {
                mPlaybackHooks = factory.getForProfile(assertNonNull(mProfileSupplier.get()));
            } else {
                // If no downstream factory exists, use an empty instantiation
                // of the interface using defaults.
                mPlaybackHooks = new ReadAloudPlaybackHooks() {};
            }
            mPlayerCoordinator = mPlaybackHooks.createPlayer(/* delegate= */ this);
            mPlayerCoordinator.addObserver(this);
        }
    }

    private Promise<Playback> createOverviewPlaybackForUrl(
            GURL url, long dateModified, @Entrypoint int entrypoint) {
        assert !GURL.isEmptyOrInvalid(url);

        resetCurrentPlayback(ReasonForStoppingPlayback.NEW_PLAYBACK_REQUEST);
        final int requestGeneration = mPlaybackRequestGeneration;

        if (!assumeNonNull(mPlaybackHooks).voicesInitialized()) {
            mPlaybackHooks.initVoices();
        }

        final String sanitizedUrl = url.getSpec();
        final List<PlaybackMode> playbackModes = new ArrayList<>();
        playbackModes.add(PlaybackMode.OVERVIEW);

        // Notify player UI that playback is happening soon and show UI in case there's an error
        // coming.
        assumeNonNull(mPlayerCoordinator).playTabRequested(playbackModes.get(0));

        PlaybackArgs args =
                new PlaybackArgs(
                        sanitizedUrl,
                        /* isUrl= */ true,
                        /* language= */ null,
                        mPlaybackHooks.getPlaybackVoiceList(
                                ReadAloudPrefs.getVoices(getPrefService())),
                        /* dateModifiedMsSinceEpoch= */ dateModified,
                        /* playbackModes= */ playbackModes);
        Log.d(TAG, "Creating playback with args: %s", args);

        Promise<Playback> promise = createPlayback(args);
        promise.then(
                playback -> {
                    if (requestGeneration != mPlaybackRequestGeneration) {
                        releaseDroppedPlayback(playback);
                        return;
                    }
                    Playback.Metadata metadata = assumeNonNull(playback.getMetadata());
                    mFeedbackType.set(FeedbackType.NONE);
                    updateVoiceMenu(getLanguage(metadata.languageCode()));
                    mPlayback = playback;
                    mPlayback.addListener(ReadAloudController.this);
                },
                exception -> {
                    if (requestGeneration != mPlaybackRequestGeneration) {
                        return;
                    }
                    String message = assumeNonNull(assumeNonNull(exception).getMessage());
                    Log.e(TAG, message);
                    if (exception instanceof ReadAloudUnsupportedException) {
                        Log.e(TAG, "Attempting to play a non readable website");
                    }
                    onCreatePlaybackFailed(entrypoint);
                });
        return promise;
    }

    private Promise<Playback> createTabPlayback(
            Tab tab,
            GURL requestedUrl,
            long dateModified,
            @Entrypoint int entrypoint,
            boolean isRestoringPlayer) {
        assert !GURL.isEmptyOrInvalid(requestedUrl);
        // The tab may have navigated during asynchronous startup or while playback was paused
        // (e.g. during a voice preview). Don't play a page other than the one requested. This must
        // happen before any existing playback is stopped or the active tab is changed. Unlike the
        // exact-match checks elsewhere, fragment-only changes are same-document navigations of the
        // same page, so they don't count as navigating away.
        if (!isSamePage(requestedUrl, tab.getUrl())) {
            Log.d(TAG, "Tab navigated away from the requested page");
            // Don't touch the player if another playback is still active: it still owns the UI.
            if (mPlayback == null && mActivePlaybackTabSupplier.get() == null) {
                assumeNonNull(mPlayerCoordinator).dismissPlayers();
            }
            var promise = new Promise<Playback>();
            promise.reject(new Exception("Tab navigated away from the requested page"));
            return promise;
        }
        // only start a new playback if different URL or no active playback for that url
        if (mActivePlaybackTabSupplier.get() != null
                && tab.getUrl().equals(mActivePlaybackTabSupplier.get().getUrl())) {
            var promise = new Promise<Playback>();
            promise.reject(new Exception("Tab already playing"));
            return promise;
        }

        // If there is a background playback from another instance, stop it.
        stopExternalBackgroundPlayback(/* shouldSave= */ true);
        // Stop ongoing playback in this activity.
        resetCurrentPlayback(ReasonForStoppingPlayback.NEW_PLAYBACK_REQUEST);
        final int requestGeneration = mPlaybackRequestGeneration;
        mRestoringPlayer = isRestoringPlayer;
        mActivePlaybackTabSupplier.set(tab);
        mPlayingTabTranslationObserver.observeTab(tab);
        mCurrentlyPlayingGurl = tab.getUrl();

        if (!ReadAloudFeatures.isNativeEnabled()
                && !assumeNonNull(mPlaybackHooks).voicesInitialized()) {
            mPlaybackHooks.initVoices();
        }

        final String sanitizedUrl = stripUserData(tab.getUrl()).getSpec();
        final int sanitizedUrlHash = urlToHash(sanitizedUrl);
        ReadabilityInfo readabilityInfo = getReadabilityInfoIfUnexpired(sanitizedUrlHash);
        final String playbackLanguage = getLanguageForNewPlayback(tab);

        List<PlaybackMode> playbackModes =
                getPlaybackModesForNewPlayback(readabilityInfo, playbackLanguage);

        // Notify player UI that playback is happening soon and show UI in case there's an error
        // coming.
        assumeNonNull(mPlayerCoordinator).playTabRequested(playbackModes.get(0));

        boolean isTranslated = isTranslated(tab);
        var voices = getVoicesForLanguage(playbackLanguage);
        // Entry points are hidden for unsupported languages, but playback can still be requested
        // through other paths (e.g. restoring playback), so fail gracefully here.
        if (voices == null || voices.isEmpty()) {
            onCreatePlaybackFailed(entrypoint);
            var promise = new Promise<Playback>();
            promise.reject(new Exception("Unsupported language"));
            return promise;
        }

        PlaybackArgs args =
                new PlaybackArgs(
                        sanitizedUrl,
                        /* isUrl= */ true,
                        isTranslated
                                ? playbackLanguage
                                : null,
                        ReadAloudFeatures.isNativeEnabled()
                                ? voices
                                : assumeNonNull(mPlaybackHooks)
                                        .getPlaybackVoiceList(
                                                ReadAloudPrefs.getVoices(getPrefService())),
                        /* dateModifiedMsSinceEpoch= */ dateModified,
                        /* playbackModes= */ playbackModes);
        Log.d(TAG, "Creating playback with args: %s", args);

        Promise<Playback> promise = createPlayback(args);
        promise.then(
                playback -> {
                    // Playback was stopped, superseded by another request, or the controller was
                    // destroyed while the request was pending.
                    if (requestGeneration != mPlaybackRequestGeneration) {
                        releaseDroppedPlayback(playback);
                        return;
                    }
                    ReadAloudMetrics.recordIsTabPlaybackCreationSuccessful(true);
                    ReadAloudMetrics.recordTabCreationSuccess(entrypoint, Entrypoint.NUM_ENTRIES);
                    Playback.Metadata metadata = assumeNonNull(playback.getMetadata());
                    mFeedbackType.set(FeedbackType.NONE);
                    // Native playback has no paragraphs yet: they arrive later via
                    // onTextChunked(), which sets up the highlighter. Setting it up here would
                    // lock it to empty metadata, since initialization is one-shot per tab.
                    if (!(playback instanceof NativePlayback)) {
                        maybeSetUpHighlighter(metadata);
                    }
                    updatePlaybackModeSelectionEnabled(
                            readabilityInfo, playbackLanguage, playback, playbackModes);
                    updateVoiceMenu(
                            isTranslated ? playbackLanguage : getLanguage(metadata.languageCode()));
                    mPlayback = playback;
                    mPlayback.addListener(ReadAloudController.this);
                    if (ReadAloudFeatures.isNativeEnabled()
                            && mPlayback instanceof NativePlayback nativePlayback) {
                        nativePlayback.initializeSession();
                    }
                },
                exception -> {
                    if (requestGeneration != mPlaybackRequestGeneration) {
                        return;
                    }
                    String message = assumeNonNull(assumeNonNull(exception).getMessage());
                    Log.e(TAG, message);
                    if (exception instanceof ReadAloudUnsupportedException) {
                        Log.e(TAG, "Attempting to play a non readable website");
                        sReadabilityInfoMap.put(
                                sanitizedUrlHash,
                                ReadabilityInfo.entirelyUnsupported(sClock.currentTimeMillis()));
                        notifyReadabilityMayHaveChanged();
                    }

                    onCreatePlaybackFailed(entrypoint);
                });
        return promise;
    }

    private void onCreatePlaybackFailed(@Entrypoint int entrypoint) {
        mRestoringPlayer = false;
        ReadAloudMetrics.recordIsTabPlaybackCreationSuccessful(false);
        ReadAloudMetrics.recordTabCreationFailure(entrypoint, Entrypoint.NUM_ENTRIES);
        assumeNonNull(mPlayerCoordinator).playbackFailed();
    }

    /**
     * Whether or not timepoints are supported for the tab's content. Timepoints are needed for word
     * highlighting.
     */
    public boolean timepointsSupported(Tab tab, PlaybackMode playbackMode) {
        if (!GURL.isEmptyOrInvalid(tab.getUrl())) {
            int urlHash = urlToHash(stripUserData(tab.getUrl()).getSpec());
            if (sReadabilityInfoMap.get(urlHash) == null) {
                return false;
            }
            return sReadabilityInfoMap.get(urlHash).getTimepointsSupported(playbackMode);
        }
        return false;
    }

    private static void releaseDroppedPlayback(Playback playback) {
        // NativePlayback shares mNativeBridge and has not called initializeSession() yet; calling
        // release() would invoke mNativeBridge.stop() and tear down active native state (such as
        // a voice preview).
        if (!(playback instanceof NativePlayback)) {
            playback.release();
        }
    }

    private void resetCurrentPlayback(@ReasonForStoppingPlayback int reason) {
        ++mPlaybackRequestGeneration;
        ++mVoicePreviewRequestGeneration;
        mRestoringPlayer = false;
        // TODO(b/303294007): Investigate exception sometimes thrown by release().
        if (mPlayback != null) {
            maybeClearHighlights();
            mPlayback.removeListener(this);
            mPlayback.release();
            mPlayback = null;
            assumeNonNull(mPlayerCoordinator).recordPlaybackDuration();
            ReadAloudMetrics.recordReasonForStoppingPlayback(reason);
            if (mKeepScreenOnFlagIsSet) {
                mActivity.getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            }
        }
        mKeepScreenOnFlagIsSet = false;
        mPlayingTabTranslationObserver.stopObservingTab(null);
        mActivePlaybackTabSupplier.set(null);
        mCurrentlyPlayingGurl = null;
        mGlobalRenderFrameId = null;
        mCurrentPlaybackData = null;
        mPausedForIncognito = false;
        mDateModified = 0L;
    }

    /** Cleanup: unregister listeners. */
    public void destroy() {
        // This check is only needed for tests in which destroy can be called twice
        if (mCallbackController != null) {
            mCallbackController.destroy();
            mCallbackController = null;
        }
        if (mVoicePreviewPlayback != null) {
            destroyVoicePreview();
        }
        // Unregister controller delegate from C++ service and reset native pointer.
        mNativeBridge.destroy();
        sInstances.remove(this);
        mIsDestroyed = true;

        // Stop playback and hide players.
        if (mPlayerCoordinator != null) {
            mPlayerCoordinator.destroy();
        }

        if (mTabObserver != null) {
            mTabObserver.destroy();
        }

        if (mLayoutStateProviderSupplier.get() != null && mLayoutStateObserver != null) {
            mLayoutStateProviderSupplier.get().removeObserver(mLayoutStateObserver);
        }
        mBottomSheetController.removeObserver(mBottomSheetObserver);
        removeTranslationObservers(null);

        mHighlightingEnabled.removeObserver(mHighlightingEnabledObserver);
        ApplicationStatus.unregisterApplicationStateListener(this);
        ApplicationStatus.unregisterActivityStateListener(this);
        resetCurrentPlayback(ReasonForStoppingPlayback.APP_DESTROYED);
        mStateToRestoreOnBringingToForeground = null;
        InsetObserver insetObserver = mActivityWindowAndroid.getInsetObserver();
        if (insetObserver != null) {
            insetObserver.removeObserver(this);
        }
        mActivityLifecycleDispatcher.unregister(this);
        mReadabilityUpdateObserverList.clear();
        if (NetworkChangeNotifier.isInitialized()) {
            NetworkChangeNotifier.removeConnectionTypeObserver(this);
        }
    }

    private void maybeSetUpHighlighter(Playback.Metadata metadata) {
        boolean highlightingSupported = isHighlightingSupported(metadata.playbackMode());
        ReadAloudMetrics.recordHighlightingSupported(highlightingSupported);
        if (highlightingSupported) {
            if (mHighlighter == null) {
                mHighlighter = assumeNonNull(mPlaybackHooks).createHighlighter();
            }
            mHighlighterConfig = new Highlighter.Config(mActivity);
            mHighlighterConfig.setMode(Mode.TEXT_HIGHLIGHTING_MODE_WORD);
            Tab activePlaybackTab = assumeNonNull(mActivePlaybackTabSupplier.get());
            mHighlighter.initializeJs(activePlaybackTab, metadata, mHighlighterConfig);
            assert (activePlaybackTab.getWebContents() != null
                    && activePlaybackTab.getWebContents().getMainFrame() != null);
            if (activePlaybackTab.getWebContents() != null
                    && activePlaybackTab.getWebContents().getMainFrame() != null) {
                mGlobalRenderFrameId =
                        activePlaybackTab
                                .getWebContents()
                                .getMainFrame()
                                .getGlobalRenderFrameHostId();
            }
        }
    }

    /** Update the page highlighting setting. */
    private void onHighlightingEnabledChanged(boolean enabled) {
        ReadAloudPrefs.setHighlightingEnabled(getPrefService(), enabled);
        if (!enabled) {
            // clear highlighting
            maybeClearHighlights();
        }
    }

    private void maybeClearHighlights() {
        if (mHighlighter != null
                && mGlobalRenderFrameId != null
                && mActivePlaybackTabSupplier.get() != null) {
            mHighlighter.clearHighlights(mGlobalRenderFrameId, mActivePlaybackTabSupplier.get());
        }
    }

    private void maybeHighlightText(PhraseTiming phraseTiming) {
        if (mHighlightingEnabled.get()
                && mHighlighter != null
                && mGlobalRenderFrameId != null
                && mActivePlaybackTabSupplier.get() != null) {
            mHighlighter.highlightText(
                    mGlobalRenderFrameId, mActivePlaybackTabSupplier.get(), phraseTiming);
        }
    }

    /**
     * Dismiss the player UI if present and stop and release playback if playing.
     *
     * @param tab if specified, a playback will be stopped if it was triggered for this tab; if null
     *     any active playback will be stopped.
     * @param reason reason why the active playback is being stopped
     */
    public void maybeStopPlayback(
            @Nullable Tab tab, @ReasonForStoppingPlayback int reasonPlaybackStopped) {
        Tab activeTab = mActivePlaybackTabSupplier.get();
        if (activeTab == null && mPlayerCoordinator != null) {
            // in case there's an error and UI is drawn
            mPlayerCoordinator.dismissPlayers();
            if (tab == null) {
                resetCurrentPlayback(reasonPlaybackStopped);
            }
        } else if (activeTab != null && (tab == null || activeTab.getId() == tab.getId())) {
            assumeNonNull(mPlayerCoordinator).dismissPlayers();
            resetCurrentPlayback(reasonPlaybackStopped);
        }
    }

    /** Pause audio if playing. */
    public void pause() {
        if (mPlayback != null
                && mCurrentPlaybackData != null
                && mCurrentPlaybackData.state() == PLAYING) {
            mPlayback.pause();
        }
    }

    private void maybeHandleTabReload(Tab tab, GURL newUrl) {
        assert tab.getUrl().getSpec().equals(newUrl.getSpec());
        if (mHighlighter != null && !GURL.isEmptyOrInvalid(tab.getUrl())) {
            mHighlighter.handleTabReloaded(tab);
        }
    }

    private GURL stripUserData(GURL in) {
        if (GURL.isEmptyOrInvalid(in)
                || (in.getUsername().isEmpty() && in.getPassword().isEmpty())) {
            return in;
        }
        return in.replaceComponents(
                /* username= */ null,
                /* clearUsername= */ true,
                /* password= */ null,
                /* clearPassword= */ true);
    }

    /** Whether {@code a} and {@code b} are the same page, ignoring same-document fragments. */
    private static boolean isSamePage(GURL a, GURL b) {
        if (GURL.isEmptyOrInvalid(a) || GURL.isEmptyOrInvalid(b)) {
            return false;
        }
        return a.equalsIgnoringRef(b);
    }

    private static boolean isLanguageSupportedForOverview(String language) {
        return ReadAloudFeatures.getSupportedLanguagesForOverview().contains(language);
    }

    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    List<PlaybackMode> getPlaybackModesForNewPlayback(@Nullable ReadabilityInfo readabilityInfo, String webPageLanguage) {
      if (!isAudioOverviewsAllowed()) {
          // AO feature is disabled, return CLASSIC.
          return ImmutableList.of(PlaybackMode.CLASSIC);
      }
      if (!isLanguageSupportedForOverview(webPageLanguage)) {
        // Language unsupported for AO.
        return ImmutableList.of(PlaybackMode.CLASSIC);
      }
      if (readabilityInfo == null) {
        // Unexpected, but just to make sure (also simplifies the next conditions).
        return ImmutableList.of(PlaybackMode.CLASSIC);
      }
      ImmutableList.Builder<PlaybackMode> modes = ImmutableList.builder();
      PlaybackMode preferredPlaybackMode = ReadAloudPrefs.getPlaybackMode(getPrefService());
      if (preferredPlaybackMode == PlaybackMode.OVERVIEW || preferredPlaybackMode == PlaybackMode.UNSPECIFIED) {
        // Preferred mode is either AO or unset (in which case we default to AO).
        if (readabilityInfo.isReadable(PlaybackMode.OVERVIEW)) {
            // Preferred mode is OVERVIEW and AO is supported.
            modes.add(PlaybackMode.OVERVIEW);
            if (readabilityInfo.isReadable(PlaybackMode.CLASSIC)) {
              modes.add(PlaybackMode.CLASSIC);
            }
            return modes.build();
        }
        // Preferred mode is OVERVIEW but is unsupported. Fallback to CLASSIC.
        return ImmutableList.of(PlaybackMode.CLASSIC);
      }
      // Preferred mode is CLASSIC.
      if (readabilityInfo.isReadable(PlaybackMode.CLASSIC)) {
          // Preferred mode is CLASSIC and supported.
          modes.add(PlaybackMode.CLASSIC);
          if (readabilityInfo.isReadable(PlaybackMode.OVERVIEW)) {
            modes.add(PlaybackMode.OVERVIEW);
          }
          return modes.build();
        }
      return ImmutableList.of(PlaybackMode.OVERVIEW);
    }

    @VisibleForTesting
    String getLanguageForNewPlayback(Tab tab) {
        WebContents webContents = tab.getWebContents();
        String language =
                webContents == null ? null : TranslateBridge.getCurrentLanguage(webContents);
        if (isLanguageUndetermined(language)) {
            language = getHtmlLanguageFallback(webContents);
        }
        if (isLanguageUndetermined(language)) {
            language = Locale.getDefault().getLanguage();
        }

        if (language == null) {
            language = "en";
        }

        // If language string is a locale like "en-US", strip the "-US" part.
        return getLanguage(language);
    }

    private static boolean isLanguageUndetermined(@Nullable String language) {
        return language == null || language.isEmpty() || language.equals("und");
    }

    private @Nullable String getHtmlLanguageFallback(@Nullable WebContents webContents) {
        if (!ReadAloudFeatures.isNativeEnabled() || webContents == null) {
            return null;
        }
        String htmlLanguage = TranslateBridge.getHtmlLanguage(webContents);
        if (htmlLanguage == null) {
            return null;
        }
        String normalizedHtmlLang = htmlLanguage.trim().toLowerCase(Locale.ROOT).replace('_', '-');
        String baseHtmlLang = getLanguage(normalizedHtmlLang);
        // Skip "en*" HTML tags: if html_lang is English and Translate returned "und",
        // the ML model confidently detected a non-English language on an English
        // template.
        if (baseHtmlLang.isEmpty() || baseHtmlLang.equals("und") || baseHtmlLang.equals("en")) {
            return null;
        }
        return baseHtmlLang;
    }

    /** A utility function doing null checks. */
    boolean isTranslated(Tab tab) {
        return tab.getWebContents() == null
                ? false
                : TranslateBridge.isPageTranslated(tab.getWebContents());
    }

    /** If language string includes locale, strip it and map to ReadAloud language code. */
    private String getLanguage(String language) {
        int dashIndex = language.indexOf('-');
        if (dashIndex != -1) {
            language = language.substring(0, dashIndex);
        }
        // TODO(crbug.com/573188805): Update readaloud_voices.textproto to match the modern ISO 639
        // language code standard and remove this mapping.
        // Map ISO 639 language codes returned by TranslateBridge to the codes expected by
        // ReadAloud.
        return switch (language) {
            case "he" -> "iw";
            default -> language;
        };
    }

    private static boolean isAudioOverviewsAllowed() {
      return ReadAloudFeatures.isAudioOverviewsAllowed();
    }

    private void updatePlaybackModeSelectionEnabled(
            @Nullable ReadabilityInfo readabilityInfo, String language, Playback playback, List<PlaybackMode> supportedPlaybackModes) {
        if (!isAudioOverviewsAllowed()) {
            mPlaybackModeSelectionEnabled.set(
                    PlaybackModeSelectionEnablementStatus.FEATURE_DISABLED);
            return;
        }
        // We allow playback mode selection only if both modes are supported.
        if (readabilityInfo == null) {
            mPlaybackModeSelectionEnabled.set(
                    PlaybackModeSelectionEnablementStatus.MODE_SELECTION_DISABLED_UNKNOWN_REASON);
            return;
        }

        // This means that the actual playback mode used was the last one in the supported modes list.
        // It happens in one of the following cases:
        // 1. Only one mode was supported during readability.
        // 2. More than one mode was supported during readability, but a fallback occurred during playback (e.g. because of a readability FP).
        // In the latter case, if the selected mode is the last one in the list, we don't offer the button.
        PlaybackMode actualPlaybackMode = assumeNonNull(playback.getMetadata()).playbackMode();
        int indexOfActualPlaybackMode = supportedPlaybackModes.indexOf(actualPlaybackMode);
        if (supportedPlaybackModes.size() > 0
            && indexOfActualPlaybackMode >= 0
            && indexOfActualPlaybackMode >= supportedPlaybackModes.size() - 1) {
            if (actualPlaybackMode == PlaybackMode.OVERVIEW) {
              mPlaybackModeSelectionEnabled.set(
                    PlaybackModeSelectionEnablementStatus.MODE_SELECTION_DISABLED_CLASSIC_UNAVAILABLE);
            } else {
              mPlaybackModeSelectionEnabled.set(
                    PlaybackModeSelectionEnablementStatus.MODE_SELECTION_DISABLED_AO_UNAVAILABLE);
            }

            return;
        }

        boolean classicSupported = readabilityInfo.isReadable(PlaybackMode.CLASSIC);
        boolean overviewSupported = readabilityInfo.isReadable(PlaybackMode.OVERVIEW);
        boolean isLanguageSupported = isLanguageSupportedForOverview(language);
        if (classicSupported && overviewSupported && isLanguageSupported) {
          mPlaybackModeSelectionEnabled.set(PlaybackModeSelectionEnablementStatus.MODE_SELECTION_ENABLED);
          return;
        }

        if (!overviewSupported || !isLanguageSupported) {
          mPlaybackModeSelectionEnabled.set(PlaybackModeSelectionEnablementStatus.MODE_SELECTION_DISABLED_AO_UNAVAILABLE);
          return;
        }

        mPlaybackModeSelectionEnabled.set(PlaybackModeSelectionEnablementStatus.MODE_SELECTION_DISABLED_CLASSIC_UNAVAILABLE);
    }

    private @Nullable List<PlaybackVoice> getVoicesForLanguage(String language) {
        return ReadAloudFeatures.isNativeEnabled()
                ? mNativeVoiceCatalog.get(language)
                : assumeNonNull(mPlaybackHooks).getVoicesFor(language);
    }

    private void updateVoiceMenu(@Nullable String language) {
        if (language == null) {
            return;
        }

        List<PlaybackVoice> voices = getVoicesForLanguage(language);
        if (voices == null || voices.isEmpty()) {
            return;
        }
        mCurrentLanguageVoices.set(voices);

        String selectedVoiceId = ReadAloudPrefs.getVoices(getPrefService()).get(language);
        if (selectedVoiceId == null) {
            selectedVoiceId = voices.get(0).getVoiceId();
        }
        mSelectedVoiceId.set(selectedVoiceId);
        if (ReadAloudFeatures.isNativeEnabled() && mNativeBridge.isInitialized()) {
            mNativeBridge.setLanguageCode(language);
            mNativeBridge.setVoice(selectedVoiceId);
        }
    }

    /**
     * Pause if the given intent is for processing text.
     *
     * @param intent Intent being sent by Chrome.
     */
    public void maybePauseForOutgoingIntent(@Nullable Intent intent) {
        if (intent != null && assumeNonNull(intent.getAction()).equals(Intent.ACTION_PROCESS_TEXT)) {
            pause();
        }
    }

    // Player.Delegate
    @Override
    public BottomSheetController getBottomSheetController() {
        return mBottomSheetController;
    }

    @Override
    public boolean isHighlightingSupported(PlaybackMode playbackMode) {
        Tab activeTab = mActivePlaybackTabSupplier.get();
        if (activeTab == null) {
            return false;
        }
        return timepointsSupported(activeTab, playbackMode) && !isTranslated(activeTab);
    }

    @Override
    public SettableNonNullObservableSupplier<Boolean> getHighlightingEnabledSupplier() {
        return mHighlightingEnabled;
    }

    @Override
    public void setHighlighterMode(@Highlighter.Mode int mode) {
        // Highlighter initialization is expensive, so only do it if necessary
        if (mHighlighter != null
                && mHighlighterConfig != null
                && mode != mHighlighterConfig.getMode()
                && mPlayback != null) {
            mHighlighterConfig.setMode(mode);
            Tab activeTab = mActivePlaybackTabSupplier.get();
            assert activeTab != null;
            mHighlighter.handleTabReloaded(activeTab);
            mHighlighter.initializeJs(
                    activeTab, assumeNonNull(mPlayback.getMetadata()), mHighlighterConfig);
        }
    }

    @Override
    public NonNullObservableSupplier<FeedbackType> getFeedbackTypeSupplier() {
        return mFeedbackType;
    }

    @Override
    public void moveToPrevious() {
        if (mUrls == null || mCurrentUrlIndex == 0) return;
        mCurrentUrlIndex--;
        playOverviewForCurrentUrl();
    }

    @Override
    public void moveToNext() {
        if (mUrls == null || mCurrentUrlIndex == mUrls.size() - 1) return;
        mCurrentUrlIndex++;
        playOverviewForCurrentUrl();
    }

    @Override
    public @Nullable OneshotSupplier<SideUiStateProvider> getSideUiStateProviderSupplier() {
        return mSideUiStateProviderSupplier;
    }

    @Override
    public void onPositiveFeedback() {
      if (mPlayback == null) {
        return;
      }
      mPlayback.sendFeedback(FeedbackType.POSITIVE, NegativeFeedbackReason.OTHER, mSendFeedbackCallback);
      mFeedbackType.set(FeedbackType.POSITIVE);
    }

    @Override
    public void onNegativeFeedback(NegativeFeedbackReason reason) {
      if (mPlayback == null) {
        return;
      }
      mPlayback.sendFeedback(FeedbackType.NEGATIVE, reason, mSendFeedbackCallback);
      mFeedbackType.set(FeedbackType.NEGATIVE);
    }

    @Override
    public MonotonicObservableSupplier<List<PlaybackVoice>> getCurrentLanguageVoicesSupplier() {
        return mCurrentLanguageVoices;
    }

    @Override
    public MonotonicObservableSupplier<String> getVoiceIdSupplier() {
        return mSelectedVoiceId;
    }

    @Override
    public NonNullObservableSupplier<PlaybackModeSelectionEnablementStatus>
            getPlaybackModeSelectionEnabled() {
        return mPlaybackModeSelectionEnabled;
    }

    @Override
    public void setPlaybackModeAndApplyToPlayback(PlaybackMode mode) {
        Profile profile = getProfile();
        assert profile != null;
        TrackerFactory.getTrackerForProfile(profile)
                .notifyEvent("read_aloud_playback_mode_clicked");
        ReadAloudPrefs.setPlaybackMode(getPrefService(), mode);

        Tab activeTab = mActivePlaybackTabSupplier.get();
        if (activeTab != null && mPlayback != null) {
            assert !GURL.isEmptyOrInvalid(activeTab.getUrl());
            RestoreState state =
                    new RestoreState(this, activeTab, mCurrentPlaybackData, mDateModified);
            resetCurrentPlayback(ReasonForStoppingPlayback.PLAYBACK_MODE_CHANGE);
            state.restore(
                    this, /* restorePlaybackPosition= */ false, /* isRestoringPlayer= */ false);
        }
    }

    @Override
    public void setVoiceOverrideAndApplyToPlayback(PlaybackVoice voice) {
        ReadAloudPrefs.setVoice(getPrefService(), voice.getLanguage(), voice.getVoiceId());
        mSelectedVoiceId.set(voice.getVoiceId());

        Tab activeTab = mActivePlaybackTabSupplier.get();
        if (activeTab != null && mPlayback != null) {
            assert !GURL.isEmptyOrInvalid(activeTab.getUrl());
            RestoreState state =
                    new RestoreState(this, activeTab, mCurrentPlaybackData, mDateModified);
            resetCurrentPlayback(ReasonForStoppingPlayback.VOICE_CHANGE);
            // This should re-request playback with the same playback state and paragraph
            // and the new voice.
            state.restore(this);
        }
    }

    @Override
    public Promise<Playback> previewVoice(PlaybackVoice voice) {
        // Only one playback possible at a time, so current playback must be stopped and
        // cleaned up. May be null if the most recent playback was a voice preview.
        Tab activeTab = mActivePlaybackTabSupplier.get();
        if (activeTab != null) {
            mStateToRestoreOnVoiceMenuClose =
                    new RestoreState(this, activeTab, mCurrentPlaybackData, mDateModified);
            resetCurrentPlayback(ReasonForStoppingPlayback.VOICE_PREVIEW);
        }

        if (mVoicePreviewPlayback != null) {
            destroyVoicePreview();
        }
        final int previewGeneration = ++mVoicePreviewRequestGeneration;

        // If there is a background playback from another instance, stop it. (The voice selection UI
        // should not be visible in this case, so it should not be possible to preview a voice, but
        // this ensures the preview still works anyway.)
        stopExternalBackgroundPlayback(/* shouldSave= */ false);

        Log.d(
                TAG,
                "Requested preview of voice %s from language %s",
                voice.getVoiceId(),
                voice.getLanguage());

        if (ReadAloudFeatures.isNativeEnabled() && mNativeBridge.isInitialized()) {
            return Promise.fulfilled(createNativeVoicePreviewPlayback(voice));
        }

        PlaybackArgs args =
                new PlaybackArgs(
                        mActivity.getString(R.string.readaloud_voice_preview_message),
                        /* isUrl= */ false,
                        voice.getLanguage(),
                        assumeNonNull(mPlaybackHooks).getPlaybackVoiceList(
                                Map.of(voice.getLanguage(), voice.getVoiceId())),
                        /* dateModifiedMsSinceEpoch= */ 0);
        Log.d(TAG, "Voice preview args: %s", args);

        Promise<Playback> result = new Promise<>();
        Promise<Playback> promise = createPlayback(args);
        promise.then(
                playback -> {
                    if (previewGeneration != mVoicePreviewRequestGeneration) {
                        releaseDroppedPlayback(playback);
                        return;
                    }
                    Log.d(TAG, "Voice preview playback created.");
                    mVoicePreviewPlayback = playback;
                    playback.addListener(mVoicePreviewPlaybackListener);
                    mVoicePreviewPlayback.play();
                    result.fulfill(playback);
                },
                exception -> {
                    if (previewGeneration != mVoicePreviewRequestGeneration) {
                        return;
                    }
                    Log.e(
                            TAG,
                            "Failed to create voice preview: %s",
                            assumeNonNull(exception).getMessage());
                    result.reject(exception);
                });
        return result;
    }

    @Override
    public void restorePlayback() {
        if (mStateToRestoreOnBringingToForeground != null
                && mStateToRestoreOnBringingToForeground.getTab()
                        == mTabModel.getCurrentTabSupplier().get()) {
            restoreStateOnForeground();
        }
    }

    private void destroyVoicePreview() {
        assumeNonNull(mVoicePreviewPlayback);
        mVoicePreviewPlayback.removeListener(mVoicePreviewPlaybackListener);
        mVoicePreviewPlayback.release();
        mVoicePreviewPlayback = null;
    }

    private Promise<Playback> createPlayback(PlaybackArgs args) {
        final var promise = new Promise<Playback>();
        if (mProfileSupplier.get() == null || !mProfileSupplier.get().isNativeInitialized()) {
            promise.reject(new Exception("missing profile"));
            return promise;
        }

        // If native C++ Read Aloud is enabled, instantiate a native playback session.
        // TODO(b/542260163): Support native Overview playback for standalone URLs.
        if (ReadAloudFeatures.isNativeEnabled() && mNativeBridge.isInitialized()) {
            promise.fulfill(createNativeArticlePlayback(args));
            return promise;
        }

        assumeNonNull(mPlaybackHooks)
                .createPlayback(
                        args,
                        new ReadAloudPlaybackHooks.CreatePlaybackCallback() {
                            @Override
                            public void onSuccess(Playback playback) {
                                if (playback == null) {
                                    promise.reject(new Exception("Playback is null"));
                                    return;
                                }

                                assumeNonNull(mReadabilityHooks);
                                // If we rely on the backend to detect page language, ensure it is
                                // supported
                                if (args.getLanguage() == null
                                        && !mReadabilityHooks
                                                .getCompatibleLanguages()
                                                .contains(
                                                        getLanguage(
                                                                assumeNonNull(
                                                                                playback
                                                                                        .getMetadata())
                                                                        .languageCode()))) {
                                    playback.release();
                                    promise.reject(new Exception("Unsupported language"));
                                    return;
                                }

                                promise.fulfill(playback);
                            }

                            @Override
                            public void onFailure(Throwable throwable) {
                                if (throwable instanceof Exception) {
                                    promise.reject((Exception) throwable);
                                } else {
                                    promise.reject(new Exception(throwable));
                                }
                            }
                        });
        return promise;
    }

    private Playback createNativeArticlePlayback(PlaybackArgs args) {
        PlaybackMode playbackMode =
                args.getPlaybackMode() != PlaybackMode.UNSPECIFIED
                        ? args.getPlaybackMode()
                        : PlaybackMode.CLASSIC;
        Tab activeTab = mActivePlaybackTabSupplier.get();
        WebContents webContents = activeTab != null ? activeTab.getWebContents() : null;
        // Resolve language from playback arguments, falling back to tab or default language.
        String language = args.getLanguage();
        if (language == null || language.isEmpty() || language.equals("und")) {
            language = activeTab != null ? getLanguageForNewPlayback(activeTab) : "en";
        }
        language = getLanguage(language);
        // Final safety check after locale stripping (e.g., if input was "und-US").
        if (language.isEmpty() || language.equals("und")) {
            language = "en";
        }
        return new NativePlayback(
                mNativeBridge, webContents, language, args.getSource(), playbackMode);
    }

    private Playback createNativeVoicePreviewPlayback(PlaybackVoice voice) {
        Playback playback =
                new NativeVoicePreviewPlayback(
                        mNativeBridge,
                        voice.getLanguage(),
                        voice.getVoiceId(),
                        getPreviewMessage(voice));
        mVoicePreviewPlayback = playback;
        playback.addListener(mVoicePreviewPlaybackListener);
        mVoicePreviewPlayback.play();
        return playback;
    }

    /**
     * Returns the voice preview text localized to the voice's language.
     *
     * <p>Falls back to the UI-language string if {@link VoicePreviewMessages} has no translation
     * for the voice's language.
     *
     * @param voice Voice being previewed.
     */
    private String getPreviewMessage(PlaybackVoice voice) {
        String message = VoicePreviewMessages.get(voice.getLanguage());
        return message != null
                ? message
                : mActivity.getString(R.string.readaloud_voice_preview_message);
    }

    @Override
    public ActivityLifecycleDispatcher getActivityLifecycleDispatcher() {
        return mActivityLifecycleDispatcher;
    }

    @Override
    public void navigateToPlayingTab() {
        Tab activeTab = mActivePlaybackTabSupplier.get();
        if (activeTab == null) {
            return;
        }
        if (mTabModel.indexOf(activeTab) != TabModel.INVALID_TAB_INDEX) {
            mTabModel.setIndex(mTabModel.indexOf(activeTab), TabSelectionType.FROM_USER);
        }
    }

    @Override
    public Activity getActivity() {
        return mActivity;
    }

    @Override
    public PrefService getPrefService() {
        return UserPrefs.get(assertNonNull(mProfileSupplier.get()));
    }

    @Override
    public BottomControlsStacker getBottomControlsStacker() {
        return mBottomControlsStacker;
    }

    @Override
    @Nullable
    public LayoutManager getLayoutManager() {
        return mLayoutManagerSupplier.get();
    }

    // Player.Observer
    @Override
    public void onRequestClosePlayers() {
        maybeStopPlayback(mActivePlaybackTabSupplier.get(), ReasonForStoppingPlayback.MANUAL_CLOSE);
    }

    @Override
    public void onVoiceMenuClosed() {
        ++mVoicePreviewRequestGeneration;
        if (mVoicePreviewPlayback != null) {
            destroyVoicePreview();
        }

        if (mStateToRestoreOnVoiceMenuClose != null) {
            mStateToRestoreOnVoiceMenuClose.restore(this);
            mStateToRestoreOnVoiceMenuClose = null;
        }
    }

    @Override
    public void onMiniPlayerShown() {
        mRestoringPlayer = false;
    }

    @Override
    @Nullable
    public Profile getProfile() {
        return mProfileSupplier.get();
    }

    @Override
    public UserEducationHelper getUserEducationHelper() {
        return mUserEducationHelper;
    }

    // InsetObserver.WindowInsetObserver
    @Override
    public void onKeyboardInsetChanged(int inset) {
        mHasKeyboardInsets = inset > 0;
        if (mHasKeyboardInsets) {
            maybeHidePlayer();
        } else {
            maybeShowPlayer();
        }
    }

    // NetworkChangeNotifier.ConnectionTypeObserver
    @Override
    public void onConnectionTypeChanged(int connectionType) {
        notifyReadabilityMayHaveChanged();
    }

    /** Returns true if the player should be suppressed. */
    private boolean isSuppressed() {
        return mIsFullscreen
                || mIsInTabSwitcher
                || mHasBottomSheetThatActsAsBrowserControls
                || mHasKeyboardInsets;
    }

    /**
     * Show mini player if there is an active playback add other suppression conditions are not met.
     */
    public void maybeShowPlayer() {
        if (mPlayback != null && !isSuppressed()) {
            assumeNonNull(mPlayerCoordinator).restorePlayers();
        }
    }

    /**
     * If there's an active playback, this method will hide the player (either the mini player or
     * the expanded player - whichever is showing) without stopping audio. To bring back the player
     * UI, call {@link #maybeShowPlayer() maybeShowPlayer}
     */
    public void maybeHidePlayer() {
        if (mPlayback != null) {
            assumeNonNull(mPlayerCoordinator).hidePlayers();
        }
    }

    // PlaybackListener methods
    @Override
    public void onPhraseChanged(PhraseTiming phraseTiming) {
        maybeHighlightText(phraseTiming);
    }

    @Override
    public void onPlaybackDataChanged(PlaybackData data) {
        if (data.state() == PLAYING) {
            if (!mKeepScreenOnFlagIsSet) {
                mActivity.getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                mKeepScreenOnFlagIsSet = true;
            }
        } else {
            if (mKeepScreenOnFlagIsSet) {
                mKeepScreenOnFlagIsSet = false;
                mActivity.getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            }
        }
        mCurrentPlaybackData = data;
    }

    @Override
    public void onApplicationStateChange(@ApplicationState int newState) {
        boolean isScreenOnAndUnlocked =
                DeviceConditions.isCurrentlyScreenOnAndUnlocked(mActivity.getApplicationContext());
        if (mPlayerCoordinator != null) {
            if (mIsScreenOnAndUnlocked != isScreenOnAndUnlocked) {
                mPlayerCoordinator.onScreenStatusChanged(
                        /* isScreenLocked= */ !isScreenOnAndUnlocked);
                mIsScreenOnAndUnlocked = isScreenOnAndUnlocked;
            }
            // Do nothing Chrome doesn't have to be in foreground to keep playback active.
            return;
        }

        // If background playback is disabled, stop any playback if user left Chrome while screen is
        // on and unlocked
        if (newState == ApplicationState.HAS_STOPPED_ACTIVITIES
                && (isScreenOnAndUnlocked || mOnUserLeaveHint)) {
            saveStateToRestoreOnForeground();
            resetCurrentPlayback(ReasonForStoppingPlayback.APP_BACKGROUNDED);
            mOnUserLeaveHint = false;
        }

        if (mPlayerCoordinator != null) {
            if (newState == ApplicationState.HAS_STOPPED_ACTIVITIES && !isScreenOnAndUnlocked) {
                mPlayerCoordinator.onScreenStatusChanged(/* isScreenLocked= */ true);
            } else if (newState == ApplicationState.HAS_RUNNING_ACTIVITIES
                    && isScreenOnAndUnlocked) {
                mPlayerCoordinator.onScreenStatusChanged(/* isScreenLocked= */ false);
            }
        }
    }

    @Override
    public void onActivityStateChange(Activity activity, @ActivityState int newState) {
        // Restore saved playback if resuming after app was backgrounded.
        if (newState == ActivityState.RESUMED
                && mStateToRestoreOnBringingToForeground != null
                && mProfileSupplier.get() != null) {

            boolean otherInstanceHasPlayback = false;
            for (ReadAloudController controller : sInstances) {
                if (controller != this && controller.mPlayback != null) {
                    otherInstanceHasPlayback = true;
                    break;
                }
            }

            // Only resume if another instance doesn't already have a playback.
            if (!otherInstanceHasPlayback) {
                restoreStateOnForeground();
                mOnUserLeaveHint = false;
            }
            // TODO(b/352563278): If another instance is playing, show the player in the "paused"
            // state and then restore if the play button is clicked.
        }
    }

    // OnUserLeaveHintObserver
    @Override
    public void onUserLeaveHint() {
        Log.d(TAG, "on user leave hint");
        mOnUserLeaveHint = true;
    }

    /** if the current focused tab has an active playback */
    @EnsuresNonNullIf("mPlayback")
    public boolean isPlayingCurrentTab() {
        Tab activeTab = mActivePlaybackTabSupplier.get();
        return mPlayback != null
                && activeTab != null
                && activeTab == mTabModel.getCurrentTabSupplier().get();
    }

    public NullableObservableSupplier<Tab> getActivePlaybackTabSupplier() {
        return mActivePlaybackTabSupplier;
    }

    /**
     * @param content Selected word and surrounding content
     * @param beginOffset index of where the selected word starts within the content
     * @param endOffset index of where the selected word ends within the content
     */
    public void tapToSeek(String content, int beginOffset, int endOffset) {
        if (isPlayingCurrentTab()) {
            long timeWhenTapToSeekRequested = sClock.currentTimeMillis();
            TapToSeekHandler.tapToSeek(
                    content,
                    beginOffset,
                    endOffset,
                    mPlayback,
                    assumeNonNull(mCurrentPlaybackData).state() == PLAYING);
            ReadAloudMetrics.recordTapToSeekTime(
                    sClock.currentTimeMillis() - timeWhenTapToSeekRequested);
        }
    }

    private void notifyReadabilityMayHaveChanged() {
        for (Runnable observer : mReadabilityUpdateObserverList) {
            observer.run();
        }
    }

    private void removeTranslationObservers(@Nullable Tab tab) {
        mPlayingTabTranslationObserver.stopObservingTab(tab);
        mCurrentTabTranslationObserver.stopObservingTab(tab);
    }

    private void saveStateToRestoreOnForeground() {
        Tab activeTab = mActivePlaybackTabSupplier.get();
        if (activeTab == null) return;

        mStateToRestoreOnBringingToForeground =
                new RestoreState(
                        this,
                        activeTab,
                        mCurrentPlaybackData,
                        /* shouldPlayOverride= */ false,
                        mDateModified);
    }

    private void restoreStateOnForeground() {
        assumeNonNull(mStateToRestoreOnBringingToForeground).restore(this);
        mStateToRestoreOnBringingToForeground = null;
    }

    private void stopExternalBackgroundPlayback(boolean shouldSave) {
        for (ReadAloudController controller : sInstances) {
            if (controller != this && controller.mPlayback != null) {
                controller.saveStateToRestoreOnForeground();
                if (shouldSave) {
                    assumeNonNull(mPlayerCoordinator).setPlayerRestorable(true);
                }
                controller.maybeStopPlayback(
                        null, ReasonForStoppingPlayback.EXTERNAL_PLAYBACK_REQUEST);
            }
        }
    }

    // Tests.
    public void setHighlighterForTests(Highlighter highighter) {
        mHighlighter = highighter;
    }

    public void setTimepointsSupportedForTest(String url, boolean supported) {
        sReadabilityInfoMap.put(urlToHash(url), ReadabilityInfo.forTimepoints(supported, 0L));
    }

    public void setStateToRestoreOnBringingToForegroundForTests(RestoreState restoreState) {
        mStateToRestoreOnBringingToForeground = restoreState;
    }

    @Nullable
    public TabModelTabObserver getTabModelTabObserverforTests() {
        return mTabObserver;
    }

    @Nullable
    public TabModelTabObserver getIncognitoTabModelTabObserverforTests() {
        return mIncognitoTabObserver;
    }

    public TranslationObserver getTranslationObserverForTest() {
        return mPlayingTabTranslationObserver;
    }

    public TranslationObserver getCurrentTabTranslationObserverForTest() {
        return mCurrentTabTranslationObserver;
    }

    public int getNumberOfUrlsForTest() {
        assert mUrls != null;
        return mUrls.size();
    }

    public int getCurrentUrlIndexForTest() {
        return mCurrentUrlIndex;
    }

    private int urlToHash(String url) {
        return Hashing.murmur3_32_fixed().hashUnencodedChars(url).asInt();
    }

    static void resetReadabilityCacheForTesting() {
        sReadabilityInfoMap.evictAll();
    }

    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public static void setReadabilityHooks(ReadAloudReadabilityHooks hooks) {
        ServiceLoaderUtil.setInstanceForTesting(
                ReadAloudReadabilityHooksFactory.class, (a, b) -> hooks);
    }

    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public static void setPlaybackHooks(ReadAloudPlaybackHooks hooks) {
        ServiceLoaderUtil.setInstanceForTesting(ReadAloudPlaybackHooksFactory.class, (a) -> hooks);
    }

    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public void setActivePlaybackTab(Tab tab) {
        mActivePlaybackTabSupplier.set(tab);
    }

    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public void setPlayback(@Nullable Playback playback) {
        mPlayback = playback;
    }

    private static class TabLanguageStatus {
        final String mLanguage;
        final boolean mSupported;

        TabLanguageStatus(String language, boolean supported) {
            this.mLanguage = language;
            this.mSupported = supported;
        }
    }

    // ============================================================================
    // Listener Callbacks (Invoked by ReadAloudNativeBridge)
    // ============================================================================

    // Called when the active article's metadata (title and publisher) is loaded.
    void onMetadataAvailable(String title, String publisher) {
        if (mPlayback instanceof NativePlayback nativePlayback) {
            nativePlayback.updateMetadata(title, publisher);
        }
    }

    // Called periodically to report the current playback progress and total duration.
    void onPlaybackProgressUpdated(long elapsedNanos, long durationNanos) {
        if (mPlayback instanceof NativePlayback nativePlayback) {
            nativePlayback.notifyPlaybackProgressUpdated(elapsedNanos, durationNanos);
        }
    }

    // Called when the audio playback state transitions (e.g., playing, paused, stopped).
    void onPlaybackStateChanged(int playbackState) {
        if (mPlayback instanceof NativePlayback nativePlayback) {
            nativePlayback.notifyPlaybackStateChanged(playbackState);
        }
    }

    // Called when the active article text is chunked into paragraphs by ReadAloudService.
    void onTextChunked(@Nullable String @Nullable [] chunks) {
        if (mPlayback instanceof NativePlayback nativePlayback) {
            nativePlayback.onTextChunked(chunks);
            Playback.Metadata metadata = mPlayback.getMetadata();
            if (nativePlayback.isHighlightingSupported()
                    && metadata != null
                    && mActivePlaybackTabSupplier.get() != null) {
                maybeSetUpHighlighter(metadata);
            }
        }
    }

    // Called when the list of available synthesis voices is loaded or changed.
    void onVoicesAvailable(
            String[] voiceIds,
            String[] voiceDisplayNames,
            String[] voiceLangs,
            String[] voiceRegions,
            int[] voicePitches,
            int[] voiceTones) {
        assert voiceIds.length == voiceDisplayNames.length
                && voiceIds.length == voiceLangs.length
                && voiceIds.length == voiceRegions.length
                && voiceIds.length == voicePitches.length
                && voiceIds.length == voiceTones.length;
        mNativeVoiceCatalog.clear();
        for (int i = 0; i < voiceIds.length; i++) {
            String lang = voiceLangs[i];
            mNativeVoiceCatalog
                    .computeIfAbsent(lang, k -> new ArrayList<>())
                    .add(
                            new PlaybackVoice(
                                    lang,
                                    voiceRegions[i],
                                    voiceIds[i],
                                    voiceDisplayNames[i],
                                    voicePitches[i],
                                    voiceTones[i]));
        }
        // Supported languages may have changed, so entry points need to re-check readability.
        notifyReadabilityMayHaveChanged();
    }

    // Called when the active word highlight boundary shifts in the text.
    void onWordHighlightUpdated(int absoluteStartIndex, int absoluteEndIndex) {
        if (mPlayback instanceof NativePlayback nativePlayback) {
            // Painted via onPhraseChanged() if highlighting is supported.
            nativePlayback.notifyWordHighlightUpdated(absoluteStartIndex, absoluteEndIndex);
        }
    }

    // Called to notify if synchronized word highlighting is supported for the current content.
    void onHighlightingSupported(boolean supported) {
        if (mPlayback instanceof NativePlayback nativePlayback) {
            nativePlayback.setHighlightingSupported(supported);
            if (!supported) {
                maybeClearHighlights();
            }
        }
    }

    // Called when playback switches to the on-device system TTS engine.
    void onFallbackEngaged() {
        // TODO: Update property to toggle fallback state.
        Log.d(TAG, "onFallbackEngaged");
    }

    // Called when an unrecoverable playback error occurs.
    void onPlaybackError(String errorMessage) {
        if (maybeFallBackToClassicPlayback()) {
            return;
        }
        resetCurrentPlayback(ReasonForStoppingPlayback.UNKNOWN_REASON);
        if (mPlayerCoordinator != null) {
            mPlayerCoordinator.playbackFailed();
        }
    }

    /** Returns true if the current playback is a native playback in Overview (AI) mode. */
    private boolean isNativeOverviewPlayback() {
        return mPlayback instanceof NativePlayback nativePlayback
                && nativePlayback.getMetadata().playbackMode() == PlaybackMode.OVERVIEW;
    }

    /**
     * If the failed playback was a native Overview playback and Classic is readable, marks Overview
     * as unsupported for the page and restarts playback in Classic, matching legacy Read Aloud.
     *
     * @return True if a Classic playback was started.
     */
    private boolean maybeFallBackToClassicPlayback() {
        // Only a failed native Overview playback falls back; other errors are shown as-is.
        if (!isNativeOverviewPlayback()) {
            return false;
        }

        Tab tab = mActivePlaybackTabSupplier.get();
        if (tab == null) {
            return false;
        }

        ReadabilityInfo info = getReadabilityInfoForTab(tab);
        if (info == null || !info.isReadable(PlaybackMode.CLASSIC)) {
            return false;
        }

        // Mark Overview as unsupported for this page so the restarted playback uses Classic.
        sReadabilityInfoMap.put(
                urlToHash(stripUserData(tab.getUrl()).getSpec()), info.withOverviewUnsupported());
        notifyReadabilityMayHaveChanged();

        // Restart with the same page dateModified as the failed request, so the Classic request
        // matches it without re-running extractDateModified() (an async page script).
        // resetCurrentPlayback() clears mDateModified, so read it first.
        long dateModified = mDateModified;
        resetCurrentPlayback(ReasonForStoppingPlayback.PLAYBACK_MODE_CHANGE);
        // The restart is synchronous, so there is no window for the tab to navigate away. A
        // navigation during playback is already handled by the tab observer.
        playTabWithDateModified(tab, tab.getUrl(), dateModified, Entrypoint.RESTORED_PLAYBACK);
        return true;
    }

    // Called when the playback state of a voice preview changes in settings.
    void onVoicePreviewPlaybackStateChanged(String voiceId, int playbackState) {
        if (mVoicePreviewPlayback instanceof NativeVoicePreviewPlayback previewPlayback) {
            // Only update the playback state if the voice ID is empty (global stop) or matches the
            // currently playing preview voice ID.
            if (voiceId.isEmpty() || voiceId.equals(previewPlayback.getVoiceId())) {
                previewPlayback.notifyPlaybackStateChanged(playbackState);
            }
        }
    }

    // Called with the result of an asynchronous page readability check.
    void onReadabilityResult(@Nullable GURL url, boolean isReadable) {
        Log.d(
                TAG,
                "onReadabilityResult: url = %s, isReadable = %b",
                url != null ? url.getSpec() : "null",
                isReadable);
        if (mIsDestroyed || url == null || GURL.isEmptyOrInvalid(url)) {
            return;
        }
        String urlSpec = stripUserData(url).getSpec();
        int urlHash = urlToHash(urlSpec);
        mPendingRequests.remove(urlHash);

        ReadabilityInfo info =
                isReadable
                        ? ReadabilityInfo.forTimepoints(true, sClock.currentTimeMillis())
                        : ReadabilityInfo.entirelyUnsupported(sClock.currentTimeMillis());
        sReadabilityInfoMap.put(urlHash, info);

        ReadAloudMetrics.recordIsPageReadable(isReadable);
        // TODO(crbug.com/552605982): Add dedicated UMA telemetry metrics for native ReadAloud page
        // readability.

        notifyReadabilityMayHaveChanged();
    }

    // Called immediately before the native service is destroyed.
    void onNativeDestroyed() {
        // TODO(b/542628333): Reset active NativePlayback session when NativePlayback is wired up.
    }
}
