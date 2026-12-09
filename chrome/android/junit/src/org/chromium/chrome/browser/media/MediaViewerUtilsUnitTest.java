// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.media;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.when;
import static org.mockito.Mockito.withSettings;

import android.content.ComponentName;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.Intent;
import android.content.RestrictionsManager;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Bundle;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RuntimeEnvironment;

import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.SysUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider.CustomTabsUiType;
import org.chromium.chrome.browser.customtabs.CustomTabIntentDataProvider;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.download.MediaViewerIntentHelper;
import org.chromium.chrome.browser.flags.ChromeFeatureList;

import java.util.Collections;
import java.util.HashMap;
import java.util.Map;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;
import java.util.concurrent.locks.LockSupport;

/** Unit tests for {@link MediaViewerUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class MediaViewerUtilsUnitTest {
    private static final String AUDIO_LAUNCHER_CLASS =
            "org.chromium.chrome.browser.media.AudioLauncherActivity";
    private static final long TIMEOUT_MS = 5000L;

    private final Map<ComponentName, Integer> mComponentStates =
            Collections.synchronizedMap(new HashMap<>());
    private volatile @Nullable Runnable mOnGetMediaState;
    private volatile @Nullable Runnable mOnHasRestrictionsProvider;
    private volatile boolean mHasRestrictionsProvider;

    private ComponentName mMediaComponent;
    private ComponentName mAudioComponent;
    private PackageManager mPackageManager;
    private RestrictionsManager mRestrictionsManager;

    private PackageManager createFakePackageManager() {
        PackageManager packageManager = mock(PackageManager.class, withSettings().stubOnly());
        when(packageManager.getComponentEnabledSetting(any()))
                .thenAnswer(
                        invocation -> {
                            ComponentName component = invocation.getArgument(0);
                            Runnable hook = mOnGetMediaState;
                            if (hook != null && mMediaComponent.equals(component)) hook.run();
                            return mComponentStates.getOrDefault(
                                    component, PackageManager.COMPONENT_ENABLED_STATE_DEFAULT);
                        });
        doAnswer(
                        invocation -> {
                            mComponentStates.put(
                                    invocation.getArgument(0), invocation.getArgument(1));
                            return null;
                        })
                .when(packageManager)
                .setComponentEnabledSetting(any(), anyInt(), anyInt());
        return packageManager;
    }

    private RestrictionsManager createFakeRestrictionsManager() {
        RestrictionsManager restrictionsManager =
                mock(RestrictionsManager.class, withSettings().stubOnly());
        when(restrictionsManager.hasRestrictionsProvider())
                .thenAnswer(
                        invocation -> {
                            boolean result = mHasRestrictionsProvider;
                            Runnable hook = mOnHasRestrictionsProvider;
                            if (hook != null) hook.run();
                            return result;
                        });
        when(restrictionsManager.getApplicationRestrictions()).thenReturn(Bundle.EMPTY);
        return restrictionsManager;
    }

    private static void joinQuietly(Thread thread) {
        if (thread.getState() == Thread.State.NEW) return;
        try {
            thread.join(TIMEOUT_MS);
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
        }
    }

    @Before
    public void setUp() {
        SysUtils.setIsLowEndDeviceForTesting(false);
        Context baseContext = RuntimeEnvironment.getApplication();
        mMediaComponent = new ComponentName(baseContext, MediaLauncherActivity.class);
        mAudioComponent = new ComponentName(baseContext, AUDIO_LAUNCHER_CLASS);
        mComponentStates.clear();
        mComponentStates.put(mMediaComponent, PackageManager.COMPONENT_ENABLED_STATE_DISABLED);
        mComponentStates.put(mAudioComponent, PackageManager.COMPONENT_ENABLED_STATE_DISABLED);
        mOnGetMediaState = null;
        mOnHasRestrictionsProvider = null;
        mHasRestrictionsProvider = false;
        mPackageManager = createFakePackageManager();
        mRestrictionsManager = createFakeRestrictionsManager();

        Context testContext =
                new ContextWrapper(baseContext) {
                    @Override
                    public PackageManager getPackageManager() {
                        return mPackageManager;
                    }

                    @Override
                    public Object getSystemService(String name) {
                        if (Context.RESTRICTIONS_SERVICE.equals(name)) {
                            return mRestrictionsManager;
                        }
                        return super.getSystemService(name);
                    }

                    @Override
                    public Context getApplicationContext() {
                        return this;
                    }
                };
        ContextUtils.initApplicationContextForTests(testContext);
    }

    @Test
    public void testConcurrentUpdateDoesNotOverrideForceEnable() throws Exception {
        CountDownLatch enteredGetState = new CountDownLatch(1);
        CountDownLatch allowContinue = new CountDownLatch(1);
        AtomicReference<Throwable> workerError = new AtomicReference<>();

        Thread backgroundThread =
                new Thread(
                        () -> {
                            try {
                                MediaViewerUtils.synchronousUpdateMediaLauncherActivityEnabled();
                            } catch (Throwable t) {
                                workerError.compareAndSet(null, t);
                            }
                        });
        Thread forceEnableThread =
                new Thread(
                        () -> {
                            try {
                                MediaViewerUtils.forceEnableMediaLauncherActivityForTest();
                            } catch (Throwable t) {
                                workerError.compareAndSet(null, t);
                            }
                        });

        // Pause a background update after it has computed DISABLED, force-enable from another
        // thread, then let the update finish.
        mOnGetMediaState =
                () -> {
                    if (Thread.currentThread() != backgroundThread) return;
                    enteredGetState.countDown();
                    try {
                        if (!allowContinue.await(TIMEOUT_MS, TimeUnit.MILLISECONDS)) {
                            workerError.compareAndSet(
                                    null, new AssertionError("Timed out waiting to continue."));
                        }
                    } catch (InterruptedException e) {
                        Thread.currentThread().interrupt();
                        workerError.compareAndSet(null, e);
                    }
                };

        try {
            backgroundThread.start();
            assertTrue(
                    "Background update did not reach PackageManager.",
                    enteredGetState.await(TIMEOUT_MS, TimeUnit.MILLISECONDS));

            forceEnableThread.start();
            // With the lock, forceEnableThread blocks until the paused update finishes.
            // Without it, forceEnableThread finishes first and the asserts below fail.
            long deadlineNs = System.nanoTime() + TimeUnit.MILLISECONDS.toNanos(TIMEOUT_MS);
            Thread.State state = forceEnableThread.getState();
            while (state != Thread.State.BLOCKED
                    && state != Thread.State.TERMINATED
                    && System.nanoTime() < deadlineNs) {
                LockSupport.parkNanos(TimeUnit.MILLISECONDS.toNanos(1));
                state = forceEnableThread.getState();
            }
            assertTrue(
                    "forceEnable thread did not block or complete; state=" + state,
                    state == Thread.State.BLOCKED || state == Thread.State.TERMINATED);
        } finally {
            allowContinue.countDown();
            joinQuietly(backgroundThread);
            joinQuietly(forceEnableThread);
        }

        assertFalse("Background update thread did not finish.", backgroundThread.isAlive());
        assertFalse("forceEnable thread did not finish.", forceEnableThread.isAlive());
        assertNull("Unexpected worker exception.", workerError.get());

        assertEquals(
                PackageManager.COMPONENT_ENABLED_STATE_ENABLED,
                mPackageManager.getComponentEnabledSetting(mMediaComponent));
        assertEquals(
                PackageManager.COMPONENT_ENABLED_STATE_ENABLED,
                mPackageManager.getComponentEnabledSetting(mAudioComponent));
    }

    @Test
    public void testBackgroundUpdateRespectsForceEnable() {
        MediaViewerUtils.forceEnableMediaLauncherActivityForTest();
        // Drop the state written by forceEnable so only the background update can restore it.
        mComponentStates.put(mMediaComponent, PackageManager.COMPONENT_ENABLED_STATE_DISABLED);
        mComponentStates.put(mAudioComponent, PackageManager.COMPONENT_ENABLED_STATE_DISABLED);

        MediaViewerUtils.updateMediaLauncherActivityEnabled();
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(
                PackageManager.COMPONENT_ENABLED_STATE_ENABLED,
                mPackageManager.getComponentEnabledSetting(mMediaComponent));
        assertEquals(
                PackageManager.COMPONENT_ENABLED_STATE_ENABLED,
                mPackageManager.getComponentEnabledSetting(mAudioComponent));
    }

    @Test
    public void testForceEnableResetterDisablesComponents() {
        MediaViewerUtils.forceEnableMediaLauncherActivityForTest();

        // Also undoes the ContextUtils override from setUp(), so read only the local fakes after
        // this.
        try {
            ResettersForTesting.afterHooksDidExecute();
        } finally {
            ResettersForTesting.beforeHooksWillExecute();
        }

        assertEquals(
                PackageManager.COMPONENT_ENABLED_STATE_DISABLED,
                mPackageManager.getComponentEnabledSetting(mMediaComponent));
        assertEquals(
                PackageManager.COMPONENT_ENABLED_STATE_DISABLED,
                mPackageManager.getComponentEnabledSetting(mAudioComponent));
    }

    @Test
    public void testUpdateEvaluatesEnterpriseStateOnce() {
        AtomicInteger queryCount = new AtomicInteger();
        mHasRestrictionsProvider = true;
        mOnHasRestrictionsProvider =
                () -> {
                    queryCount.incrementAndGet();
                    mHasRestrictionsProvider = false;
                };

        MediaViewerUtils.synchronousUpdateMediaLauncherActivityEnabled();

        assertEquals(1, queryCount.get());
        assertEquals(
                PackageManager.COMPONENT_ENABLED_STATE_ENABLED,
                mPackageManager.getComponentEnabledSetting(mMediaComponent));
        assertEquals(
                PackageManager.COMPONENT_ENABLED_STATE_ENABLED,
                mPackageManager.getComponentEnabledSetting(mAudioComponent));
    }

    @Test
    public void testLowEndDeviceEnablesMediaButNotAudio() {
        SysUtils.setIsLowEndDeviceForTesting(true);
        mPackageManager.setComponentEnabledSetting(
                mAudioComponent,
                PackageManager.COMPONENT_ENABLED_STATE_ENABLED,
                PackageManager.DONT_KILL_APP);

        MediaViewerUtils.synchronousUpdateMediaLauncherActivityEnabled();

        assertEquals(
                PackageManager.COMPONENT_ENABLED_STATE_ENABLED,
                mPackageManager.getComponentEnabledSetting(mMediaComponent));
        assertEquals(
                PackageManager.COMPONENT_ENABLED_STATE_DISABLED,
                mPackageManager.getComponentEnabledSetting(mAudioComponent));
    }

    @Test
    public void testEnterpriseManagedEnablesMediaAndAudio() {
        mHasRestrictionsProvider = true;

        MediaViewerUtils.synchronousUpdateMediaLauncherActivityEnabled();

        assertEquals(
                PackageManager.COMPONENT_ENABLED_STATE_ENABLED,
                mPackageManager.getComponentEnabledSetting(mMediaComponent));
        assertEquals(
                PackageManager.COMPONENT_ENABLED_STATE_ENABLED,
                mPackageManager.getComponentEnabledSetting(mAudioComponent));
    }

    @Test
    public void testRegularDeviceDisablesMediaAndAudio() {
        mPackageManager.setComponentEnabledSetting(
                mMediaComponent,
                PackageManager.COMPONENT_ENABLED_STATE_ENABLED,
                PackageManager.DONT_KILL_APP);
        mPackageManager.setComponentEnabledSetting(
                mAudioComponent,
                PackageManager.COMPONENT_ENABLED_STATE_ENABLED,
                PackageManager.DONT_KILL_APP);

        MediaViewerUtils.synchronousUpdateMediaLauncherActivityEnabled();

        assertEquals(
                PackageManager.COMPONENT_ENABLED_STATE_DISABLED,
                mPackageManager.getComponentEnabledSetting(mMediaComponent));
        assertEquals(
                PackageManager.COMPONENT_ENABLED_STATE_DISABLED,
                mPackageManager.getComponentEnabledSetting(mAudioComponent));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.OPEN_DOWNLOAD_IN_NEW_TAB)
    public void testMediaViewerIntentHelperServiceImpl_BuildsMediaViewerCustomTabIntent() {
        ContextUtils.initApplicationContextForTests(RuntimeEnvironment.getApplication());
        DeviceInfo.setIsDesktopForTesting(false);
        MediaViewerIntentHelper helper =
                ServiceLoaderUtil.maybeCreate(MediaViewerIntentHelper.class);
        assertNotNull(helper);
        assertTrue(helper instanceof MediaViewerUtils.MediaViewerIntentHelperImpl);

        Uri displayUri = Uri.parse("file:///storage/emulated/0/photo.png");
        Uri contentUri = Uri.parse("content://media/external/images/media/1");
        Intent intent =
                helper.getMediaViewerIntent(
                        displayUri,
                        contentUri,
                        "image/png",
                        /* allowExternalAppHandlers= */ false,
                        /* allowShareAction= */ false,
                        /* isIncognito= */ false,
                        RuntimeEnvironment.getApplication());

        assertNotNull(intent);
        assertEquals(ChromeLauncherActivity.class.getName(), intent.getComponent().getClassName());
        assertEquals(contentUri, intent.getData());
        assertEquals(
                CustomTabsUiType.MEDIA_VIEWER,
                intent.getIntExtra(
                        CustomTabIntentDataProvider.EXTRA_UI_TYPE, CustomTabsUiType.DEFAULT));
        assertEquals(
                displayUri.toString(),
                intent.getStringExtra(CustomTabIntentDataProvider.EXTRA_MEDIA_VIEWER_URL));
    }
}
