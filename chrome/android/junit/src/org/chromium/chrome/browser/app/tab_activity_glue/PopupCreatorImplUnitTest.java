// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tab_activity_glue;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.nullable;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.doThrow;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.app.tab_activity_glue.PopupCreatorImpl.EXTRA_REQUESTED_WINDOW_FEATURES;

import android.app.Activity;
import android.app.ActivityOptions;
import android.app.InfeasibleActivityOptionsException;
import android.app.PendingIntent;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.res.Resources;
import android.graphics.Rect;
import android.os.Binder;
import android.os.Build;
import android.os.Bundle;
import android.os.IBinder;
import android.util.AndroidRuntimeException;
import android.view.Display;

import androidx.browser.customtabs.CustomTabsIntent;
import androidx.browser.customtabs.TrustedWebUtils;
import androidx.browser.trusted.TrustedWebActivityIntentBuilder;
import androidx.core.graphics.Insets;
import androidx.core.view.WindowInsetsCompat;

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
import org.robolectric.annotation.Config;

import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider.CustomTabsUiType;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider.IncognitoCctCallerId;
import org.chromium.chrome.browser.browserservices.intents.ColorProvider;
import org.chromium.chrome.browser.customtabs.CustomTabActivity;
import org.chromium.chrome.browser.customtabs.CustomTabIntentDataProvider;
import org.chromium.chrome.browser.customtabs.TestCustomTabActivity;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.media.AutoPictureInPictureTabHelper;
import org.chromium.chrome.browser.media.DocumentPictureInPictureActivity;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabBuilder;
import org.chromium.chrome.browser.util.AndroidTaskUtils;
import org.chromium.chrome.browser.util.PictureInPictureWindowOptions;
import org.chromium.chrome.browser.util.WindowFeatures;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.display.DisplayAndroid;
import org.chromium.ui.display.DisplayAndroidManager;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.url.GURL;
import org.chromium.url.Origin;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

/** Unit test for {@link PopupCreatorImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(sdk = Build.VERSION_CODES.CINNAMON_BUN)
public class PopupCreatorImplUnitTest {
    // Minimal fake so TWA/CCT opener regression tests can populate opener metadata without
    // triggering unused-stubbing failures when PopupCreatorImpl ignores it.
    private static class FakeBrowserServicesIntentDataProvider
            extends BrowserServicesIntentDataProvider {
        private final @ActivityType int mActivityType;
        private final String mClientPackageName;
        private final String mUrlToLoad;
        private final List<String> mTrustedWebActivityAdditionalOrigins;
        private final Intent mIntent;

        FakeBrowserServicesIntentDataProvider(
                @ActivityType int activityType,
                String clientPackageName,
                String urlToLoad,
                List<String> trustedWebActivityAdditionalOrigins,
                Intent intent) {
            mActivityType = activityType;
            mClientPackageName = clientPackageName;
            mUrlToLoad = urlToLoad;
            mTrustedWebActivityAdditionalOrigins = trustedWebActivityAdditionalOrigins;
            mIntent = intent;
        }

        @Override
        public @ActivityType int getActivityType() {
            return mActivityType;
        }

        @Override
        public String getClientPackageName() {
            return mClientPackageName;
        }

        @Override
        public String getUrlToLoad() {
            return mUrlToLoad;
        }

        @Override
        public List<String> getTrustedWebActivityAdditionalOrigins() {
            return mTrustedWebActivityAdditionalOrigins;
        }

        @Override
        public Intent getIntent() {
            return mIntent;
        }

        @Override
        public ColorProvider getColorProvider() {
            throw new UnsupportedOperationException();
        }
    }

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock Tab mTab;
    @Mock ActivityWindowAndroid mWindow;
    @Mock DisplayAndroid mDisplay;
    @Mock DisplayAndroid mExternalDisplay;
    @Mock DisplayAndroidManager mDisplayAndroidManager;
    @Mock ReparentingTask mReparentingTask;
    @Mock AndroidTaskUtils.MoveTaskDelegate mMoveTaskDelegate;
    @Mock Context mContext;
    @Mock Resources mResources;
    @Mock InsetObserver mInsetObserver;
    @Mock WindowInsetsCompat mWindowInsetsCompat;
    @Mock WebContents mWebContents;

    private static final int DISPLAY_ID = 73;
    private static final float DENSITY = 1.0f;
    private static final Rect BOUNDS = new Rect(0, 0, 1920, 1080);
    private static final Rect LOCAL_BOUNDS = new Rect(0, 0, 1920, 1080);

    private static final int EXTERNAL_DISPLAY_ID = 101;
    private static final float EXTERNAL_DISPLAY_DENSITY = 2.0f;
    private static final Rect EXTERNAL_DISPLAY_BOUNDS = new Rect(-290, -1250, 2210, 0);
    private static final Rect EXTERNAL_DISPLAY_LOCAL_BOUNDS = new Rect(0, 0, 5000, 2500);

    private static final Insets LAST_RAW_WINDOW_INSETS = Insets.of(12, 34, 56, 78);
    private static final int CUSTOM_TABS_CONTROL_CONTAINER_HEIGHT = 20;
    private static final int TOOLBAR_HAIRLINE_HEIGHT = 9;
    private static final int CUSTOM_TABS_POPUP_TITLE_BAR_MIN_HEIGHT = 62;
    private static final int CUSTOM_TABS_POPUP_TITLE_BAR_TEXT_HEIGHT = 75;
    private static final int SMALL_POPUP_TITLE_BAR_HEIGHT = 10;
    private static final Rect VIEWPORT_BOUNDS_PX = new Rect(100, 200, 400, 600);

    private TestCustomTabActivity mActivity;
    private PopupCreatorImpl mPopupCreator;

    @Before
    public void setup() {
        Profile profile = mock(Profile.class);
        Profile.setProfileFromWebContentsForTesting(profile);
        mActivity = Robolectric.buildActivity(TestCustomTabActivity.class).get();
        mPopupCreator = new PopupCreatorImpl();
        DisplayAndroidManager.setInstanceForTesting(mDisplayAndroidManager);
        DisplayAndroidManager.setIsDisplayTopologyAvailableForTesting(true);

        PopupCreatorImpl.setReparentingTaskForTesting(mReparentingTask);
        PopupCreatorImpl.setPredictPopupWindowBoundsForTesting(false);

        AndroidTaskUtils.setMoveTaskDelegateForTesting(mMoveTaskDelegate);
        AndroidTaskUtils.setCanRepositionSelfWindowsForTesting(true);
    }

    private void setupTab() {
        doReturn(mActivity).when(mTab).getContext();
        doReturn(mWindow).when(mTab).getWindowAndroid();
    }

    private void setupTabForReparenting() {
        setupTab();
        doReturn(true).when(mReparentingTask).begin(any(), any(), any(), nullable(Runnable.class));
    }

    private void setupDefaultDisplayBounds() {
        setupDefaultDisplayBounds(LOCAL_BOUNDS);
    }

    private void setupDefaultDisplayBounds(Rect localBounds) {
        doReturn(DISPLAY_ID).when(mDisplay).getDisplayId();
        doReturn(DENSITY).when(mDisplay).getDipScale();
        doReturn(BOUNDS).when(mDisplay).getBounds();
        doReturn(localBounds).when(mDisplay).getLocalBounds();
    }

    private void setupPopupBoundsPrediction(DisplayAndroid targetDisplay, boolean smallTitleBar) {
        PopupCreatorImpl.setPredictPopupWindowBoundsForTesting(true);
        doReturn(DENSITY).when(mDisplay).getDipScale();
        doReturn(mDisplay).when(mWindow).getDisplay();
        doReturn(mInsetObserver).when(mWindow).getInsetObserver();
        doReturn(mWindowInsetsCompat).when(mInsetObserver).getLastRawWindowInsets();
        doReturn(LAST_RAW_WINDOW_INSETS)
                .when(mWindowInsetsCompat)
                .getInsets(WindowInsetsCompat.Type.captionBar());
        if (targetDisplay == mExternalDisplay) {
            doReturn(EXTERNAL_DISPLAY_DENSITY).when(mExternalDisplay).getDipScale();
        }
        doReturn(mContext).when(targetDisplay).getWindowContext();
        doReturn(mResources).when(mContext).getResources();
        doReturn(CUSTOM_TABS_CONTROL_CONTAINER_HEIGHT)
                .when(mResources)
                .getDimensionPixelSize(R.dimen.custom_tabs_control_container_height);
        doReturn(TOOLBAR_HAIRLINE_HEIGHT)
                .when(mResources)
                .getDimensionPixelSize(R.dimen.toolbar_hairline_height);
        doReturn(
                        smallTitleBar
                                ? SMALL_POPUP_TITLE_BAR_HEIGHT
                                : CUSTOM_TABS_POPUP_TITLE_BAR_MIN_HEIGHT)
                .when(mResources)
                .getDimensionPixelSize(R.dimen.custom_tabs_popup_title_bar_min_height);
        doReturn(
                        smallTitleBar
                                ? SMALL_POPUP_TITLE_BAR_HEIGHT
                                : CUSTOM_TABS_POPUP_TITLE_BAR_TEXT_HEIGHT)
                .when(mResources)
                .getDimensionPixelSize(R.dimen.custom_tabs_popup_title_bar_text_height);
    }

    @Test
    public void testCreateNewPopupFromWebContents() {
        setupTabForReparenting();
        TabBuilder.setTabForTesting(mTab);

        final WindowFeatures windowFeatures = new WindowFeatures(12, 34, 56, null);
        Profile profile = mock(Profile.class);

        Bundle extras = new Bundle();
        extras.putInt("extra", 1);

        mPopupCreator.createNewPopupFromWebContents(
                mContext, profile, mWebContents, windowFeatures, extras);

        ArgumentCaptor<Intent> captor = ArgumentCaptor.forClass(Intent.class);
        ArgumentCaptor<Bundle> optionsCaptor = ArgumentCaptor.forClass(Bundle.class);
        verify(mReparentingTask).begin(any(), captor.capture(), optionsCaptor.capture(), any());
        Intent sentIntent = captor.getValue();
        Bundle sentOptions = optionsCaptor.getValue();

        assertEquals(
                "The intent sent to reparenting task is not targeted at CustomTabActivity.class",
                new ComponentName(ContextUtils.getApplicationContext(), CustomTabActivity.class),
                sentIntent.getComponent());
        assertEquals(
                "The intent sent to reparenting task doesn't specify POPUP CCT UI type",
                CustomTabsUiType.POPUP,
                sentIntent.getIntExtra(CustomTabIntentDataProvider.EXTRA_UI_TYPE, -1));
        assertEquals(
                "The intent sent to reparenting task doesn't specify FLAG_ACTIVITY_NEW_TASK",
                Intent.FLAG_ACTIVITY_NEW_TASK,
                sentIntent.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK);
        assertEquals(
                "The intent sent to reparenting task doesn't specify a correct Bundle of requested"
                        + " window features",
                windowFeatures,
                new WindowFeatures(sentIntent.getBundleExtra(EXTRA_REQUESTED_WINDOW_FEATURES)));
        assertEquals("The extra is not in intent", 1, sentIntent.getIntExtra("extra", 0));
        assertNotNull("Options bundle should be present", sentOptions);
    }

    @Test
    public void testIntentParams() {
        setupTabForReparenting();
        final WindowFeatures windowFeatures = new WindowFeatures(12, 34, 56, null);
        mPopupCreator.moveTabToNewPopup(mTab, windowFeatures);

        ArgumentCaptor<Intent> captor = ArgumentCaptor.forClass(Intent.class);
        verify(mReparentingTask).begin(any(), captor.capture(), any(), any());
        Intent sentIntent = captor.getValue();

        assertEquals(
                "The intent sent to reparenting task is not targeted at CustomTabActivity.class",
                new ComponentName(ContextUtils.getApplicationContext(), CustomTabActivity.class),
                sentIntent.getComponent());
        assertEquals(
                "The intent sent to reparenting task doesn't specify POPUP CCT UI type",
                CustomTabsUiType.POPUP,
                sentIntent.getIntExtra(CustomTabIntentDataProvider.EXTRA_UI_TYPE, -1));
        assertEquals(
                "The intent sent to reparenting task doesn't specify FLAG_ACTIVITY_NEW_TASK",
                Intent.FLAG_ACTIVITY_NEW_TASK,
                sentIntent.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK);
        assertEquals(
                "The intent sent to reparenting task doesn't specify a correct Bundle of requested"
                        + " window features",
                windowFeatures,
                new WindowFeatures(sentIntent.getBundleExtra(EXTRA_REQUESTED_WINDOW_FEATURES)));
    }

    @Test
    public void testIntentParams_incognitoOpener() {
        setupTabForReparenting();
        final WindowFeatures windowFeatures = new WindowFeatures(12, 34, 56, null);
        doReturn(true).when(mTab).isOffTheRecord();
        mPopupCreator.moveTabToNewPopup(mTab, windowFeatures);

        final ArgumentCaptor<Intent> captor = ArgumentCaptor.forClass(Intent.class);
        verify(mReparentingTask).begin(any(), captor.capture(), any(), any());
        final Intent sentIntent = captor.getValue();

        assertEquals(
                "The intent sent to reparenting task is not targeted at CustomTabActivity.class",
                new ComponentName(ContextUtils.getApplicationContext(), CustomTabActivity.class),
                sentIntent.getComponent());
        assertEquals(
                "The intent sent to reparenting task doesn't specify POPUP CCT UI type",
                CustomTabsUiType.POPUP,
                sentIntent.getIntExtra(CustomTabIntentDataProvider.EXTRA_UI_TYPE, -1));
        assertEquals(
                "The intent sent to reparenting task doesn't specify FLAG_ACTIVITY_NEW_TASK",
                Intent.FLAG_ACTIVITY_NEW_TASK,
                sentIntent.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK);
        assertEquals(
                "The intent sent to reparenting task doesn't specify a correct Bundle of requested"
                        + " window features",
                windowFeatures,
                new WindowFeatures(sentIntent.getBundleExtra(EXTRA_REQUESTED_WINDOW_FEATURES)));
        assertEquals(
                "The intent sent to reparenting task doesn't specify Incognito CCT Caller ID",
                IncognitoCctCallerId.CONTEXTUAL_POPUP,
                sentIntent.getIntExtra(IntentHandler.EXTRA_INCOGNITO_CCT_CALLER_ID, -1));
    }

    @Test
    public void testIntentParams_twaOpener_doesNotForwardTwaExtras() {
        setupTabForReparenting();
        List<String> origins = Arrays.asList("https://trusted.example.com");

        Intent sourceIntent = new Intent();
        IBinder session = new Binder();
        IntentUtils.safePutBinderExtra(sourceIntent, CustomTabsIntent.EXTRA_SESSION, session);
        PendingIntent sessionId = mock(PendingIntent.class);
        sourceIntent.putExtra(CustomTabsIntent.EXTRA_SESSION_ID, sessionId);
        sourceIntent.putExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, true);
        sourceIntent.putExtra("untrusted_extra", "malicious_payload");
        mActivity.setIntentDataProvider(
                new FakeBrowserServicesIntentDataProvider(
                        ActivityType.TRUSTED_WEB_ACTIVITY,
                        "org.chromium.test.twa",
                        "https://example.com/twa",
                        origins,
                        sourceIntent));

        final WindowFeatures windowFeatures = new WindowFeatures(12, 34, 56, null);
        mPopupCreator.moveTabToNewPopup(mTab, windowFeatures);

        final ArgumentCaptor<Intent> captor = ArgumentCaptor.forClass(Intent.class);
        verify(mReparentingTask).begin(any(), captor.capture(), any(), any());
        final Intent sentIntent = captor.getValue();

        assertEquals(
                "The intent sent to reparenting task is not targeted at CustomTabActivity.class",
                new ComponentName(ContextUtils.getApplicationContext(), CustomTabActivity.class),
                sentIntent.getComponent());
        assertEquals(
                "The intent sent to reparenting task doesn't specify POPUP CCT UI type",
                CustomTabsUiType.POPUP,
                sentIntent.getIntExtra(CustomTabIntentDataProvider.EXTRA_UI_TYPE, -1));
        assertFalse(
                "EXTRA_LAUNCH_AS_TRUSTED_WEB_ACTIVITY must not be forwarded",
                sentIntent.hasExtra(TrustedWebUtils.EXTRA_LAUNCH_AS_TRUSTED_WEB_ACTIVITY));
        assertNull("Data URI must not be set from opener urlToLoad", sentIntent.getData());
        assertFalse(
                "Session binder must not be forwarded",
                sentIntent.hasExtra(CustomTabsIntent.EXTRA_SESSION));
        assertFalse(
                "Session ID must not be forwarded",
                sentIntent.hasExtra(CustomTabsIntent.EXTRA_SESSION_ID));
        assertFalse(
                "Calling activity package must not be forwarded",
                sentIntent.hasExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE));
        assertFalse(
                "Additional trusted origins must not be forwarded",
                sentIntent.hasExtra(
                        TrustedWebActivityIntentBuilder.EXTRA_ADDITIONAL_TRUSTED_ORIGINS));
        assertFalse(
                "EXTRA_OPEN_NEW_INCOGNITO_TAB must not be forwarded",
                sentIntent.hasExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB));
        assertFalse(
                "untrusted_extra must not be forwarded", sentIntent.hasExtra("untrusted_extra"));
        assertTrue(
                "Intent must be trusted from Chrome",
                IntentUtils.isTrustedIntentFromSelf(sentIntent));
    }

    @Test
    public void testIntentParams_twaOpener_invalidSessionId() {
        setupTabForReparenting();
        Intent sourceIntent = new Intent();
        sourceIntent.putExtra(CustomTabsIntent.EXTRA_SESSION_ID, new Intent("malicious_action"));
        mActivity.setIntentDataProvider(
                new FakeBrowserServicesIntentDataProvider(
                        ActivityType.TRUSTED_WEB_ACTIVITY,
                        "org.chromium.test.twa",
                        "https://example.com/twa",
                        /* trustedWebActivityAdditionalOrigins= */ null,
                        sourceIntent));

        final WindowFeatures windowFeatures = new WindowFeatures(12, 34, 56, null);
        mPopupCreator.moveTabToNewPopup(mTab, windowFeatures);

        final ArgumentCaptor<Intent> captor = ArgumentCaptor.forClass(Intent.class);
        verify(mReparentingTask).begin(any(), captor.capture(), any(), any());
        final Intent sentIntent = captor.getValue();

        assertFalse(
                "Invalid EXTRA_SESSION_ID must not be forwarded",
                sentIntent.hasExtra(CustomTabsIntent.EXTRA_SESSION_ID));
    }

    @Test
    public void testIntentParams_standardCctOpener() {
        setupTabForReparenting();
        List<String> origins = Arrays.asList("https://trusted.example.com");

        Intent sourceIntent = new Intent();
        IBinder session = new Binder();
        IntentUtils.safePutBinderExtra(sourceIntent, CustomTabsIntent.EXTRA_SESSION, session);
        PendingIntent sessionId = mock(PendingIntent.class);
        sourceIntent.putExtra(CustomTabsIntent.EXTRA_SESSION_ID, sessionId);
        mActivity.setIntentDataProvider(
                new FakeBrowserServicesIntentDataProvider(
                        ActivityType.CUSTOM_TAB,
                        "org.chromium.test.cct",
                        "https://example.com/cct",
                        origins,
                        sourceIntent));

        final WindowFeatures windowFeatures = new WindowFeatures(12, 34, 56, null);
        mPopupCreator.moveTabToNewPopup(mTab, windowFeatures);

        final ArgumentCaptor<Intent> captor = ArgumentCaptor.forClass(Intent.class);
        verify(mReparentingTask).begin(any(), captor.capture(), any(), any());
        final Intent sentIntent = captor.getValue();

        assertEquals(
                new ComponentName(ContextUtils.getApplicationContext(), CustomTabActivity.class),
                sentIntent.getComponent());
        assertEquals(
                CustomTabsUiType.POPUP,
                sentIntent.getIntExtra(CustomTabIntentDataProvider.EXTRA_UI_TYPE, -1));
        assertFalse(
                "EXTRA_LAUNCH_AS_TRUSTED_WEB_ACTIVITY must not be set for standard CCT",
                sentIntent.hasExtra(TrustedWebUtils.EXTRA_LAUNCH_AS_TRUSTED_WEB_ACTIVITY));
        assertNull("Data URI must not be set for standard CCT popup", sentIntent.getData());
        assertFalse(sentIntent.hasExtra(CustomTabsIntent.EXTRA_SESSION));
        assertFalse(sentIntent.hasExtra(CustomTabsIntent.EXTRA_SESSION_ID));
        assertFalse(sentIntent.hasExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE));
        assertFalse(
                sentIntent.hasExtra(
                        TrustedWebActivityIntentBuilder.EXTRA_ADDITIONAL_TRUSTED_ORIGINS));
    }

    @Test
    public void testMoveTabToNewPopup_isolatedOtrProfile_returnsFalse() {
        final WindowFeatures windowFeatures = new WindowFeatures(12, 34, 56, null);
        Profile isolatedProfile = mock(Profile.class);
        doReturn(true).when(isolatedProfile).isOffTheRecord();
        doReturn(false).when(isolatedProfile).isPrimaryOtrProfile();
        doReturn(isolatedProfile).when(mTab).getProfile();

        assertFalse(
                "moveTabToNewPopup should return false for isolated OTR profiles",
                mPopupCreator.moveTabToNewPopup(mTab, windowFeatures));
        verify(mReparentingTask, never()).begin(any(), any(), any(), any());
    }

    @Test
    public void testCreateNewPopupFromWebContents_isolatedOtrProfile_returnsFalse() {
        final WindowFeatures windowFeatures = new WindowFeatures(12, 34, 56, null);
        Profile isolatedProfile = mock(Profile.class);
        doReturn(true).when(isolatedProfile).isOffTheRecord();
        doReturn(false).when(isolatedProfile).isPrimaryOtrProfile();

        assertFalse(
                "createNewPopupFromWebContents should return false for isolated OTR profiles",
                mPopupCreator.createNewPopupFromWebContents(
                        mContext, isolatedProfile, mWebContents, windowFeatures, null));
        verify(mWebContents).destroy();
    }

    private ActivityOptions getActivityOptionsPassedToReparentingTask() {
        ArgumentCaptor<Bundle> captor = ArgumentCaptor.forClass(Bundle.class);
        verify(mReparentingTask).begin(any(), any(), captor.capture(), nullable(Runnable.class));
        Bundle aoBundle = captor.getValue();
        return new ActivityOptions(aoBundle);
    }

    @Test
    public void testActivityOptionsWhenWindowFeaturesDegenerated() {
        setupTabForReparenting();
        WindowFeatures windowFeatures = new WindowFeatures(null, null, null, 100);

        mPopupCreator.moveTabToNewPopup(mTab, windowFeatures);
        ActivityOptions activityOptions = getActivityOptionsPassedToReparentingTask();

        assertEquals(
                "The launch display ID specified in ActivityOptions should be invalid",
                Display.INVALID_DISPLAY,
                activityOptions.getLaunchDisplayId());
        assertNull(
                "The launch bounds specified in ActivityOptions should be null",
                activityOptions.getLaunchBounds());
        assertTrue(activityOptions.isMovableTaskRequired());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.BAKLAVA)
    public void testActivityOptionsWhenWindowFeaturesDegenerated_belowCinnamonBun() {
        AndroidTaskUtils.setCanRepositionSelfWindowsForTesting(false);
        WindowFeatures windowFeatures = new WindowFeatures(null, null, null, 100);
        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.MultiWindowMode.PopupLaunch.Outcome.FromTab",
                                PopupCreatorImpl.PopupLaunchOutcome.FALLBACK_TO_TAB)
                        .build();

        assertFalse(
                "moveTabToNewPopup should fall back to a tab below Cinnamon Bun",
                mPopupCreator.moveTabToNewPopup(mTab, windowFeatures));
        verify(mReparentingTask, never()).begin(any(), any(), any(), any());
        watcher.assertExpected();
    }

    @Test
    public void testRequestedBoundsAreClampedToDisplayBounds() {
        setupTabForReparenting();
        final Rect displayLocalBounds = new Rect(0, 0, 600, 800);
        setupDefaultDisplayBounds(displayLocalBounds);
        final WindowFeatures windowFeatures =
                new WindowFeatures(-100, -100, 1000, 1000); // left, top, width, height
        final Rect windowBounds = new Rect(-100, -100, 900, 900); // left, top, right, bottom

        doReturn(mDisplay).when(mDisplayAndroidManager).getDisplayMatching(windowBounds);

        mPopupCreator.moveTabToNewPopup(mTab, windowFeatures);
        Rect launchBounds = getActivityOptionsPassedToReparentingTask().getLaunchBounds();

        assertTrue(
                "The launch bounds specified in ActivityOptions do not fit inside display",
                displayLocalBounds.contains(launchBounds));
    }

    @Test
    public void testPredictPopupWindowBounds_E2EUiMode() {
        setupPopupBoundsPrediction(mDisplay, /* smallTitleBar= */ false);

        // The popup header is taller than the caption bar, so it replaces the top inset.
        final int deltaWidthPx = LAST_RAW_WINDOW_INSETS.left + LAST_RAW_WINDOW_INSETS.right;
        final int deltaHeightPx =
                CUSTOM_TABS_POPUP_TITLE_BAR_TEXT_HEIGHT
                        + CUSTOM_TABS_CONTROL_CONTAINER_HEIGHT
                        + TOOLBAR_HAIRLINE_HEIGHT
                        + LAST_RAW_WINDOW_INSETS.bottom;
        assertEquals(
                "The predicted window bounds are invalid",
                growViewportBounds(deltaWidthPx, deltaHeightPx),
                PopupCreatorImpl.predictPopupWindowBounds(mWindow, mDisplay, VIEWPORT_BOUNDS_PX));
    }

    @Test
    public void testPredictPopupWindowBoundsCrossDisplays_E2EUiMode() {
        setupPopupBoundsPrediction(mExternalDisplay, /* smallTitleBar= */ false);

        // Insets are scaled by the density ratio between displays; resources are not.
        final int deltaWidthPx =
                scaleToExternalDisplay(LAST_RAW_WINDOW_INSETS.left + LAST_RAW_WINDOW_INSETS.right);
        final int deltaHeightPx =
                CUSTOM_TABS_POPUP_TITLE_BAR_TEXT_HEIGHT
                        + CUSTOM_TABS_CONTROL_CONTAINER_HEIGHT
                        + TOOLBAR_HAIRLINE_HEIGHT
                        + scaleToExternalDisplay(LAST_RAW_WINDOW_INSETS.bottom);
        assertEquals(
                "The predicted window bounds are invalid",
                growViewportBounds(deltaWidthPx, deltaHeightPx),
                PopupCreatorImpl.predictPopupWindowBounds(
                        mWindow, mExternalDisplay, VIEWPORT_BOUNDS_PX));
    }

    /**
     * In this test case the minimal height of popup header is smaller than the top inset. The popup
     * header height should match the top inset height.
     */
    @Test
    public void testPredictPopupWindowBounds_E2EUiMode_smallHeader() {
        setupPopupBoundsPrediction(mDisplay, /* smallTitleBar= */ true);

        final int deltaWidthPx = LAST_RAW_WINDOW_INSETS.left + LAST_RAW_WINDOW_INSETS.right;
        final int deltaHeightPx =
                LAST_RAW_WINDOW_INSETS.top
                        + CUSTOM_TABS_CONTROL_CONTAINER_HEIGHT
                        + TOOLBAR_HAIRLINE_HEIGHT
                        + LAST_RAW_WINDOW_INSETS.bottom;
        assertEquals(
                "The predicted window bounds are invalid",
                growViewportBounds(deltaWidthPx, deltaHeightPx),
                PopupCreatorImpl.predictPopupWindowBounds(mWindow, mDisplay, VIEWPORT_BOUNDS_PX));
    }

    /**
     * In this test case the minimal height of popup header is smaller than the top inset. The popup
     * header height should match the top inset height.
     */
    @Test
    public void testPredictPopupWindowBoundsCrossDisplays_E2EUiMode_smallHeader() {
        setupPopupBoundsPrediction(mExternalDisplay, /* smallTitleBar= */ true);

        // Insets are scaled by the density ratio between displays; resources are not.
        final int deltaWidthPx =
                scaleToExternalDisplay(LAST_RAW_WINDOW_INSETS.left + LAST_RAW_WINDOW_INSETS.right);
        final int deltaHeightPx =
                scaleToExternalDisplay(LAST_RAW_WINDOW_INSETS.top)
                        + CUSTOM_TABS_CONTROL_CONTAINER_HEIGHT
                        + TOOLBAR_HAIRLINE_HEIGHT
                        + scaleToExternalDisplay(LAST_RAW_WINDOW_INSETS.bottom);
        assertEquals(
                "The predicted window bounds are invalid",
                growViewportBounds(deltaWidthPx, deltaHeightPx),
                PopupCreatorImpl.predictPopupWindowBounds(
                        mWindow, mExternalDisplay, VIEWPORT_BOUNDS_PX));
    }

    /** Returns {@link #VIEWPORT_BOUNDS_PX} grown to the right and bottom by the given deltas. */
    private static Rect growViewportBounds(int deltaWidthPx, int deltaHeightPx) {
        return new Rect(
                VIEWPORT_BOUNDS_PX.left,
                VIEWPORT_BOUNDS_PX.top,
                VIEWPORT_BOUNDS_PX.right + deltaWidthPx,
                VIEWPORT_BOUNDS_PX.bottom + deltaHeightPx);
    }

    /** Scales pixels on the default display to pixels on the external display. */
    private static int scaleToExternalDisplay(int px) {
        return Math.round(px * EXTERNAL_DISPLAY_DENSITY / DENSITY);
    }

    @Test
    public void testPopupOnExternalDisplay_E2EUiMode() {
        setupTabForReparenting();
        setupPopupBoundsPrediction(mExternalDisplay, /* smallTitleBar= */ false);
        doReturn(EXTERNAL_DISPLAY_ID).when(mExternalDisplay).getDisplayId();
        doReturn(EXTERNAL_DISPLAY_BOUNDS).when(mExternalDisplay).getBounds();
        doReturn(EXTERNAL_DISPLAY_LOCAL_BOUNDS).when(mExternalDisplay).getLocalBounds();

        final WindowFeatures windowFeatures =
                new WindowFeatures(-390, -1350, 300, 400); // left, top, width, height
        final Rect windowBounds = new Rect(-390, -1350, -90, -950); // left, top, right, bottom

        doReturn(mExternalDisplay).when(mDisplayAndroidManager).getDisplayMatching(windowBounds);

        mPopupCreator.moveTabToNewPopup(mTab, windowFeatures);

        final ActivityOptions activityOptions = getActivityOptionsPassedToReparentingTask();

        final Rect targetBounds =
                new Rect(
                        0,
                        0,
                        (300 + 12 + 56) * 2,
                        (400 + 78) * 2 + 75 + 20 + 9); // left, top, right, bottom
        assertEquals(
                "The launch display ID specified in ActivityOptions is incorrect",
                EXTERNAL_DISPLAY_ID,
                activityOptions.getLaunchDisplayId());
        assertEquals(
                "The launch bounds specified in ActivityOptions is incorrect",
                targetBounds,
                activityOptions.getLaunchBounds());
    }

    @Test
    public void testPopupWithoutPosition_usesOpenerDisplay() {
        setupOpenerOnExternalDisplay();

        mPopupCreator.moveTabToNewPopup(mTab, new WindowFeatures(null, null, 300, 400));

        assertLaunchedOnExternalDisplay(new Rect(0, 0, 600, 800));
        verify(mDisplayAndroidManager, never()).getDisplayMatching(any());
    }

    @Test
    public void testPopupWithoutPosition_largerThanOpenerDisplay() {
        setupOpenerOnExternalDisplay();

        mPopupCreator.moveTabToNewPopup(mTab, new WindowFeatures(null, null, 3000, 400));

        assertLaunchedOnExternalDisplay(new Rect(0, 0, EXTERNAL_DISPLAY_LOCAL_BOUNDS.width(), 800));
    }

    @Test
    public void testPopupWithOnlyLeft_usesOpenerDisplayTop() {
        setupOpenerOnExternalDisplay();
        doReturn(EXTERNAL_DISPLAY_BOUNDS).when(mExternalDisplay).getBounds();
        // The missing top is the top of the opener's display in global coordinates.
        doReturn(mExternalDisplay)
                .when(mDisplayAndroidManager)
                .getDisplayMatching(new Rect(-200, -1250, 100, -850));

        mPopupCreator.moveTabToNewPopup(mTab, new WindowFeatures(-200, null, 300, 400));

        assertLaunchedOnExternalDisplay(new Rect(180, 0, 780, 800));
    }

    @Test
    public void testPopupWithPosition_topologyUnavailable_usesOpenerDisplay() {
        DisplayAndroidManager.setIsDisplayTopologyAvailableForTesting(false);
        setupOpenerOnExternalDisplay();

        mPopupCreator.moveTabToNewPopup(mTab, new WindowFeatures(100, 100, 300, 400));

        assertLaunchedOnExternalDisplay(new Rect(200, 200, 800, 1000));
        verify(mDisplayAndroidManager, never()).getDisplayMatching(any());
    }

    private void setupOpenerOnExternalDisplay() {
        setupTabForReparenting();
        doReturn(mExternalDisplay).when(mWindow).getDisplay();
        doReturn(EXTERNAL_DISPLAY_ID).when(mExternalDisplay).getDisplayId();
        doReturn(EXTERNAL_DISPLAY_DENSITY).when(mExternalDisplay).getDipScale();
        doReturn(EXTERNAL_DISPLAY_LOCAL_BOUNDS).when(mExternalDisplay).getLocalBounds();
    }

    private void assertLaunchedOnExternalDisplay(Rect expectedLaunchBounds) {
        final ActivityOptions activityOptions = getActivityOptionsPassedToReparentingTask();
        assertEquals(
                "The launch display ID specified in ActivityOptions is incorrect",
                EXTERNAL_DISPLAY_ID,
                activityOptions.getLaunchDisplayId());
        assertEquals(
                "The launch bounds specified in ActivityOptions are incorrect",
                expectedLaunchBounds,
                activityOptions.getLaunchBounds());
    }

    @Test
    public void testMoveWebContentsToNewDocPipWindow_startsActivity() {
        ContextUtils.initApplicationContextForTests(mContext);
        final PictureInPictureWindowOptions windowOptions = new PictureInPictureWindowOptions();

        mPopupCreator.moveWebContentsToNewDocumentPictureInPictureWindow(
                null, mWebContents, windowOptions);

        ArgumentCaptor<Bundle> optionsCaptor = ArgumentCaptor.forClass(Bundle.class);
        verify(mContext).startActivity(any(), optionsCaptor.capture());
        assertTrue(new ActivityOptions(optionsCaptor.getValue()).isMovableTaskRequired());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.BAKLAVA)
    public void testMoveWebContentsToNewDocPipWindow_belowCinnamonBun() {
        ContextUtils.initApplicationContextForTests(mContext);
        final PictureInPictureWindowOptions windowOptions = new PictureInPictureWindowOptions();

        assertFalse(
                "moveWebContentsToNewDocumentPictureInPictureWindow should have returned false",
                mPopupCreator.moveWebContentsToNewDocumentPictureInPictureWindow(
                        null, mWebContents, windowOptions));
        verify(mContext, never()).startActivity(any(), any());
    }

    @Test
    public void testMoveWebContentsToNewDocPipWindow_appliesCachedBounds() {
        ContextUtils.initApplicationContextForTests(mContext);
        final PictureInPictureWindowOptions windowOptions =
                new PictureInPictureWindowOptions(new Rect(0, 0, 100, 100), false);

        WebContents opener = mock(WebContents.class);
        when(mWebContents.getDocumentPictureInPictureOpener()).thenReturn(opener);

        AutoPictureInPictureTabHelper helper = mock(AutoPictureInPictureTabHelper.class);
        Rect cachedBounds = new Rect(0, 0, 200, 200);
        when(helper.getCachedWindowBounds(any())).thenReturn(cachedBounds);
        when(opener.getOrSetUserData(eq(AutoPictureInPictureTabHelper.USER_DATA_KEY), any()))
                .thenReturn(helper);

        mPopupCreator.moveWebContentsToNewDocumentPictureInPictureWindow(
                null, mWebContents, windowOptions);

        ArgumentCaptor<Intent> captor = ArgumentCaptor.forClass(Intent.class);
        verify(mContext).startActivity(captor.capture(), any());
        Intent sentIntent = captor.getValue();

        Bundle optionsBundle =
                sentIntent.getBundleExtra(DocumentPictureInPictureActivity.WINDOW_OPTIONS_KEY);
        PictureInPictureWindowOptions options = new PictureInPictureWindowOptions(optionsBundle);

        assertEquals("Cached bounds should be applied", cachedBounds, options.windowBounds);
    }

    @Test
    public void testMoveWebContentsToNewDocPipWindow_setsInitialOpenerOriginForTupleOrigin() {
        ContextUtils.initApplicationContextForTests(mContext);
        final PictureInPictureWindowOptions windowOptions = new PictureInPictureWindowOptions();

        WebContents opener = mock(WebContents.class);
        RenderFrameHost openerFrame = mock(RenderFrameHost.class);
        Origin origin = Origin.create(new GURL("https://example.com"));
        when(mWebContents.getDocumentPictureInPictureOpener()).thenReturn(opener);
        when(opener.getMainFrame()).thenReturn(openerFrame);
        when(openerFrame.getLastCommittedOrigin()).thenReturn(origin);

        mPopupCreator.moveWebContentsToNewDocumentPictureInPictureWindow(
                null, mWebContents, windowOptions);

        ArgumentCaptor<Intent> captor = ArgumentCaptor.forClass(Intent.class);
        verify(mContext).startActivity(captor.capture(), any());
        Intent sentIntent = captor.getValue();

        assertEquals(
                origin.toString(),
                sentIntent.getStringExtra(
                        DocumentPictureInPictureActivity.INITIAL_OPENER_ORIGIN_KEY));
    }

    @Test
    public void testMoveWebContentsToNewDocPipWindow_omitsInitialOpenerOriginForOpaqueOrigin() {
        ContextUtils.initApplicationContextForTests(mContext);
        final PictureInPictureWindowOptions windowOptions = new PictureInPictureWindowOptions();

        WebContents opener = mock(WebContents.class);
        RenderFrameHost openerFrame = mock(RenderFrameHost.class);
        Origin opaqueOrigin = Origin.createOpaqueOrigin();
        when(mWebContents.getDocumentPictureInPictureOpener()).thenReturn(opener);
        when(opener.getMainFrame()).thenReturn(openerFrame);
        when(openerFrame.getLastCommittedOrigin()).thenReturn(opaqueOrigin);

        mPopupCreator.moveWebContentsToNewDocumentPictureInPictureWindow(
                null, mWebContents, windowOptions);

        ArgumentCaptor<Intent> captor = ArgumentCaptor.forClass(Intent.class);
        verify(mContext).startActivity(captor.capture(), any());
        Intent sentIntent = captor.getValue();

        assertEquals(
                "",
                sentIntent.getStringExtra(
                        DocumentPictureInPictureActivity.INITIAL_OPENER_ORIGIN_KEY));
    }

    @Test
    public void testMoveWebContentsToNewDocPipWindow_fallsBackToLastCommittedUrl() {
        ContextUtils.initApplicationContextForTests(mContext);
        final PictureInPictureWindowOptions windowOptions = new PictureInPictureWindowOptions();

        WebContents opener = mock(WebContents.class);
        GURL url = new GURL("https://example.com");
        when(mWebContents.getDocumentPictureInPictureOpener()).thenReturn(opener);
        when(opener.getMainFrame()).thenReturn(null);
        when(opener.getLastCommittedUrl()).thenReturn(url);

        mPopupCreator.moveWebContentsToNewDocumentPictureInPictureWindow(
                null, mWebContents, windowOptions);

        ArgumentCaptor<Intent> captor = ArgumentCaptor.forClass(Intent.class);
        verify(mContext).startActivity(captor.capture(), any());
        Intent sentIntent = captor.getValue();

        assertEquals(
                Origin.create(url).toString(),
                sentIntent.getStringExtra(
                        DocumentPictureInPictureActivity.INITIAL_OPENER_ORIGIN_KEY));
    }

    @Test
    public void testMoveWebContentsToNewDocPipWindow_nullOpenerUrlDoesNotSetExtra() {
        ContextUtils.initApplicationContextForTests(mContext);
        final PictureInPictureWindowOptions windowOptions = new PictureInPictureWindowOptions();

        WebContents opener = mock(WebContents.class);
        when(mWebContents.getDocumentPictureInPictureOpener()).thenReturn(opener);
        when(opener.getMainFrame()).thenReturn(null);
        when(opener.getLastCommittedUrl()).thenReturn(null);

        mPopupCreator.moveWebContentsToNewDocumentPictureInPictureWindow(
                null, mWebContents, windowOptions);

        ArgumentCaptor<Intent> captor = ArgumentCaptor.forClass(Intent.class);
        verify(mContext).startActivity(captor.capture(), any());
        Intent sentIntent = captor.getValue();

        assertEquals(
                "",
                sentIntent.getStringExtra(
                        DocumentPictureInPictureActivity.INITIAL_OPENER_ORIGIN_KEY));
    }

    @Test
    public void testTryStartActivity_success() {
        final Intent intent = new Intent();
        final Bundle ao = new Bundle();

        assertTrue(
                "tryStartActivity should have returned true due to success",
                mPopupCreator.tryStartActivity(mContext, intent, ao));
        verify(mContext).startActivity(intent, ao);
    }

    @Test
    public void testTryStartActivity_securityException() {
        final Intent intent = new Intent();
        final Bundle ao = new Bundle();
        doThrow(new SecurityException()).when(mContext).startActivity(any(), any());

        assertFalse(
                "tryStartActivity should have returned false due to an exception being thrown",
                mPopupCreator.tryStartActivity(mContext, intent, ao));
        verify(mContext, times(1)).startActivity(any(), any());
    }

    @Test
    public void testTryStartActivity_infeasibleActivityOptionsException() {
        final Intent intent = new Intent();
        final Bundle ao = new Bundle();
        final InfeasibleActivityOptionsException e = mock(InfeasibleActivityOptionsException.class);
        doThrow(e).when(mContext).startActivity(intent, ao);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.MultiWindowMode.PopupLaunch.Outcome.NewPopup")
                        .expectNoRecords(
                                "Android.MultiWindowMode.PopupLaunch.Outcome.FromWebContents")
                        .expectNoRecords("Android.MultiWindowMode.PopupLaunch.Outcome.FromTab")
                        .build();

        assertFalse(
                "tryStartActivity should have returned false due to an exception being thrown",
                mPopupCreator.tryStartActivity(mContext, intent, ao));
        verify(mContext).startActivity(intent, ao);
        watcher.assertExpected();
    }

    @Test
    public void testTryStartActivity_genericArtException() {
        final Intent intent = new Intent();
        final Bundle ao = new Bundle();
        final AndroidRuntimeException e = new AndroidRuntimeException("Test message");
        doThrow(e).when(mContext).startActivity(intent, ao);

        final AndroidRuntimeException thrown =
                assertThrows(
                        AndroidRuntimeException.class,
                        () -> mPopupCreator.tryStartActivity(mContext, intent, ao));
        assertEquals(e, thrown);
        verify(mContext).startActivity(intent, ao);
    }

    @Test
    public void testTryStartActivity_genericRuntimeException() {
        final Intent intent = new Intent();
        final Bundle ao = new Bundle();
        final RuntimeException e = new RuntimeException("Test message");
        doThrow(e).when(mContext).startActivity(intent, ao);

        final RuntimeException thrown =
                assertThrows(
                        RuntimeException.class,
                        () -> mPopupCreator.tryStartActivity(mContext, intent, ao));
        assertEquals(e, thrown);
        verify(mContext).startActivity(intent, ao);
    }

    /**
     * This ensures that the {@link android.app.Context#startActivity} call that starts a pop-up
     * window is performed on an {@link android.app.Activity} object. See crbug.com/482253723 for
     * more context.
     */
    @Test
    public void testNewActivityHasCorrectSource() {
        setupTabForReparenting();
        final WindowFeatures windowFeatures = new WindowFeatures(12, 34, 56, null);
        mPopupCreator.moveTabToNewPopup(mTab, windowFeatures);

        ArgumentCaptor<Context> captor = ArgumentCaptor.forClass(Context.class);
        verify(mReparentingTask).begin(captor.capture(), any(), any(), any());
        final Context sentContext = captor.getValue();

        assertTrue(
                "The Context passed to ReparentingTask#begin should be an Activity",
                sentContext instanceof Activity);
    }

    @Test
    public void testDocPip_rejectsNonPrimaryOtrProfile() {
        Profile profile = mock(Profile.class);
        doReturn(true).when(profile).isOffTheRecord();
        doReturn(false).when(profile).isPrimaryOtrProfile();
        Profile.setProfileFromWebContentsForTesting(profile);
        assertFalse(
                mPopupCreator.moveWebContentsToNewDocumentPictureInPictureWindow(
                        null, mWebContents, new PictureInPictureWindowOptions()));
        verify(mWebContents, never()).getDocumentPictureInPictureOpener();
    }

    @Test
    public void testGetPopupLaunchMode_newPopup_noPermission_launchesNonMovableTask() {
        setupDefaultDisplayBounds();
        AndroidTaskUtils.setCanRepositionSelfWindowsForTesting(false);
        final WindowFeatures windowFeatures = new WindowFeatures(100, 200, 300, 400);
        final Rect windowBounds = new Rect(100, 200, 400, 600);
        doReturn(mDisplay).when(mDisplayAndroidManager).getDisplayMatching(windowBounds);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.MultiWindowMode.PopupLaunch.Outcome.NewPopup",
                                PopupCreatorImpl.PopupLaunchOutcome
                                        .NON_MOVABLE_TASK_LAUNCHED_NO_PERMISSION)
                        .build();

        assertTrue(mPopupCreator.createNewPopup(mContext, false, windowFeatures, null));
        watcher.assertExpected();
    }

    @Test
    public void testGetPopupLaunchMode_testHook_launchesNonMovableTask() {
        setupTabForReparenting();
        setupDefaultDisplayBounds();
        AndroidTaskUtils.setCanRepositionSelfWindowsForTesting(true);
        PopupCreatorImpl.setSetMovableTaskRequiredForPopupsForTesting(false);

        final WindowFeatures windowFeatures = new WindowFeatures(100, 200, 300, 400);
        final Rect windowBounds = new Rect(100, 200, 400, 600);
        doReturn(mDisplay).when(mDisplayAndroidManager).getDisplayMatching(windowBounds);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.MultiWindowMode.PopupLaunch.Outcome.FromTab")
                        .build();

        assertTrue(mPopupCreator.moveTabToNewPopup(mTab, windowFeatures));

        ArgumentCaptor<Bundle> captor = ArgumentCaptor.forClass(Bundle.class);
        verify(mReparentingTask).begin(any(), any(), captor.capture(), nullable(Runnable.class));
        ActivityOptions options = new ActivityOptions(captor.getValue());
        assertFalse(
                "Test hook should force a non-movable task launch",
                options.isMovableTaskRequired());
        watcher.assertExpected();
    }

    @Test
    public void testNewPopupInfeasible_retriesWithoutMovableTask() {
        setupDefaultDisplayBounds();
        AndroidTaskUtils.setCanRepositionSelfWindowsForTesting(true);
        final WindowFeatures windowFeatures = new WindowFeatures(100, 200, 300, 400);
        final Rect windowBounds = new Rect(100, 200, 400, 600);
        doReturn(mDisplay).when(mDisplayAndroidManager).getDisplayMatching(windowBounds);

        final InfeasibleActivityOptionsException infeasible =
                mock(InfeasibleActivityOptionsException.class);
        // First startActivity throws Infeasible, second call (retry) succeeds.
        final List<Boolean> movablePerAttempt = new ArrayList<>();
        doAnswer(
                        inv -> {
                            Bundle options = inv.getArgument(1);
                            movablePerAttempt.add(
                                    new ActivityOptions(options).isMovableTaskRequired());
                            if (movablePerAttempt.size() == 1) throw infeasible;
                            return null;
                        })
                .when(mContext)
                .startActivity(any(), any());

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.MultiWindowMode.PopupLaunch.Outcome.NewPopup",
                                PopupCreatorImpl.PopupLaunchOutcome
                                        .NON_MOVABLE_TASK_LAUNCHED_AFTER_INFEASIBLE)
                        .build();

        assertTrue(mPopupCreator.createNewPopup(mContext, false, windowFeatures, null));
        verify(mContext, times(2)).startActivity(any(), any());
        watcher.assertExpected();
        assertEquals(
                "First attempt should require a movable task, the retry should not",
                Arrays.asList(true, false),
                movablePerAttempt);
    }

    @Test
    public void testFromWebContentsInfeasible_retriesWithoutMovableTask() {
        startFromReparentingTask();
        TabBuilder.setTabForTesting(mTab);
        doThrow(mock(InfeasibleActivityOptionsException.class))
                .doNothing()
                .when(mContext)
                .startActivity(any(), any());

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.MultiWindowMode.PopupLaunch.Outcome.FromWebContents",
                                PopupCreatorImpl.PopupLaunchOutcome
                                        .NON_MOVABLE_TASK_LAUNCHED_AFTER_INFEASIBLE)
                        .build();

        assertTrue(
                mPopupCreator.createNewPopupFromWebContents(
                        mContext, mock(Profile.class), mWebContents, null, null));
        verify(mContext, times(2)).startActivity(any(), any());
        watcher.assertExpected();
    }

    @Test
    public void testWindowOpenInfeasible_fallsBackToTab_noRetry() {
        setupDefaultDisplayBounds();
        startFromReparentingTask();
        doThrow(mock(InfeasibleActivityOptionsException.class))
                .when(mContext)
                .startActivity(any(), any());
        final WindowFeatures windowFeatures = new WindowFeatures(100, 200, 300, 400);
        doReturn(mDisplay)
                .when(mDisplayAndroidManager)
                .getDisplayMatching(new Rect(100, 200, 400, 600));

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.MultiWindowMode.PopupLaunch.Outcome.FromTab",
                                PopupCreatorImpl.PopupLaunchOutcome.FAILED_INFEASIBLE_OPTIONS)
                        .build();

        assertFalse(mPopupCreator.moveTabToNewPopup(mTab, windowFeatures));
        verify(mContext, times(1)).startActivity(any(), any());
        watcher.assertExpected();
    }

    @Test
    public void testNewPopupInfeasible_retryThrowsUnexpected_propagates() {
        setupDefaultDisplayBounds();
        final WindowFeatures windowFeatures = new WindowFeatures(100, 200, 300, 400);
        doReturn(mDisplay)
                .when(mDisplayAndroidManager)
                .getDisplayMatching(new Rect(100, 200, 400, 600));
        doThrow(mock(InfeasibleActivityOptionsException.class))
                .doThrow(new IllegalStateException("unexpected"))
                .when(mContext)
                .startActivity(any(), any());

        assertThrows(
                IllegalStateException.class,
                () -> mPopupCreator.createNewPopup(mContext, false, windowFeatures, null));
        verify(mContext, times(2)).startActivity(any(), any());
    }

    @Test
    public void testDocPip_ignoresPopupTestHook() {
        ContextUtils.initApplicationContextForTests(mContext);
        PopupCreatorImpl.setSetMovableTaskRequiredForPopupsForTesting(false);

        mPopupCreator.moveWebContentsToNewDocumentPictureInPictureWindow(
                null, mWebContents, new PictureInPictureWindowOptions());

        ArgumentCaptor<Bundle> optionsCaptor = ArgumentCaptor.forClass(Bundle.class);
        verify(mContext).startActivity(any(), optionsCaptor.capture());
        assertTrue(
                "Doc PiP must stay movable regardless of the popup test hook",
                new ActivityOptions(optionsCaptor.getValue()).isMovableTaskRequired());
    }

    /** Makes the mocked ReparentingTask#begin start the intent via tryStartActivity. */
    private void startFromReparentingTask() {
        setupTab();
        doAnswer(
                        inv ->
                                mPopupCreator.tryStartActivity(
                                        mContext, inv.getArgument(1), inv.getArgument(2)))
                .when(mReparentingTask)
                .begin(any(), any(), any(), nullable(Runnable.class));
    }
}
