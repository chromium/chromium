// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.glic;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.AdditionalMatchers.aryEq;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.Manifest;
import android.app.Activity;
import android.app.PictureInPictureParams;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.net.Uri;
import android.os.Bundle;
import android.provider.Settings;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.Spy;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.activity.GlicTaskSnackbarDelegate;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.settings.GlicNavigationUtils;
import org.chromium.chrome.browser.glic.settings.GlicSettings;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarButtonVariant;
import org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarPrefs;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager.SnackbarController;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager.SnackbarManageable;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.user_prefs.UserPrefsJni;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modaldialog.ModalDialogProperties.ButtonType;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.permissions.PermissionCallback;

import java.lang.ref.WeakReference;
import java.util.ArrayList;
import java.util.List;

/** Unit tests for {@link GlicHelper}. */
@RunWith(BaseRobolectricTestRunner.class)
public class GlicHelperUnitTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private SnackbarManageable mSnackbarManageableMock;
    @Mock private SnackbarManager mSnackbarManagerMock;
    @Mock private Profile mProfileMock;
    @Mock private Context mContextMock;
    @Mock private ActorKeyedService mActorServiceMock;
    @Mock private UserPrefs.Natives mUserPrefsJniMock;
    @Mock private WindowAndroid mWindowAndroidMock;
    @Mock private ModalDialogManager.Presenter mPresenterMock;

    @Spy private PrefService mPrefServiceMock = AdaptiveToolbarPrefs.createPrefServiceForTesting();

    private UserActionTester mUserActionTester;

    /** Activity that implements {@link SnackbarManageable}. */
    private static class SnackbarManageableActivity extends Activity implements SnackbarManageable {
        private SnackbarManager mSnackbarManager;

        @Override
        public SnackbarManager getSnackbarManager() {
            return mSnackbarManager;
        }
    }

    /** Activity whose resources come from a custom configuration context. */
    private static class ConfiguredResourcesActivity extends Activity {
        private Resources mOverrideResources;

        @Override
        public Resources getResources() {
            return mOverrideResources != null ? mOverrideResources : super.getResources();
        }
    }

    @Before
    public void setUp() {
        mUserActionTester = new UserActionTester();
        when(mSnackbarManageableMock.getSnackbarManager()).thenReturn(mSnackbarManagerMock);
        ActorKeyedServiceFactory.setForTesting(mActorServiceMock);
        UserPrefsJni.setInstanceForTesting(mUserPrefsJniMock);
        when(mProfileMock.getOriginalProfile()).thenReturn(mProfileMock);
        when(mProfileMock.getBaseName()).thenReturn(ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        when(mUserPrefsJniMock.get(mProfileMock)).thenReturn(mPrefServiceMock);
    }

    @After
    public void tearDown() {
        if (mUserActionTester != null) {
            mUserActionTester.tearDown();
        }
    }

    @Test
    public void testMaybeShowSnackbar_WithActiveTasks() {
        when(mProfileMock.isOffTheRecord()).thenReturn(false);
        when(mActorServiceMock.getActiveTasksCount()).thenReturn(1);

        GlicHelper.maybeShowGlicTaskInProgressSnackbar(
                mSnackbarManageableMock,
                mProfileMock,
                mContextMock,
                GlicHelper.Caller.SETTINGS_ACTIVITY);

        verify(mSnackbarManagerMock).showSnackbar(any(Snackbar.class));
    }

    @Test
    public void testMaybeShowSnackbar_NoActiveTasks() {
        when(mProfileMock.isOffTheRecord()).thenReturn(false);
        when(mActorServiceMock.getActiveTasksCount()).thenReturn(0);

        GlicHelper.maybeShowGlicTaskInProgressSnackbar(
                mSnackbarManageableMock,
                mProfileMock,
                mContextMock,
                GlicHelper.Caller.SETTINGS_ACTIVITY);

        verify(mSnackbarManagerMock, never()).showSnackbar(any(Snackbar.class));
    }

    @Test
    public void testMaybeShowSnackbar_OffTheRecord() {
        when(mProfileMock.isOffTheRecord()).thenReturn(true);
        // Even if there are active tasks, we shouldn't show snackbar for OTR profiles.
        when(mActorServiceMock.getActiveTasksCount()).thenReturn(1);

        GlicHelper.maybeShowGlicTaskInProgressSnackbar(
                mSnackbarManageableMock,
                mProfileMock,
                mContextMock,
                GlicHelper.Caller.SETTINGS_ACTIVITY);

        verify(mSnackbarManagerMock, never()).showSnackbar(any(Snackbar.class));
    }

    @Test
    public void testMaybeShowSnackbar_OncePerInstance() {
        when(mProfileMock.isOffTheRecord()).thenReturn(false);
        when(mActorServiceMock.getActiveTasksCount()).thenReturn(1);

        GlicHelper.maybeShowGlicTaskInProgressSnackbar(
                mSnackbarManageableMock,
                mProfileMock,
                mContextMock,
                GlicHelper.Caller.SETTINGS_ACTIVITY);
        GlicHelper.maybeShowGlicTaskInProgressSnackbar(
                mSnackbarManageableMock,
                mProfileMock,
                mContextMock,
                GlicHelper.Caller.SETTINGS_ACTIVITY);

        verify(mSnackbarManagerMock, times(1)).showSnackbar(any(Snackbar.class));
    }

    @Test
    public void testMaybeShowSnackbar_MultipleInstances() {
        when(mProfileMock.isOffTheRecord()).thenReturn(false);
        when(mActorServiceMock.getActiveTasksCount()).thenReturn(1);

        SnackbarManageable secondInstance = mock(SnackbarManageable.class);
        when(secondInstance.getSnackbarManager()).thenReturn(mSnackbarManagerMock);

        GlicHelper.maybeShowGlicTaskInProgressSnackbar(
                mSnackbarManageableMock,
                mProfileMock,
                mContextMock,
                GlicHelper.Caller.SETTINGS_ACTIVITY);
        GlicHelper.maybeShowGlicTaskInProgressSnackbar(
                secondInstance, mProfileMock, mContextMock, GlicHelper.Caller.SETTINGS_ACTIVITY);

        verify(mSnackbarManagerMock, times(2)).showSnackbar(any(Snackbar.class));
    }

    @Test
    public void testMaybeShowSnackbar_NewTabPageException() {
        when(mProfileMock.isOffTheRecord()).thenReturn(false);
        when(mActorServiceMock.getActiveTasksCount()).thenReturn(1);

        GlicHelper.maybeShowGlicTaskInProgressSnackbar(
                mSnackbarManageableMock,
                mProfileMock,
                mContextMock,
                GlicHelper.Caller.NEW_TAB_PAGE);
        GlicHelper.maybeShowGlicTaskInProgressSnackbar(
                mSnackbarManageableMock,
                mProfileMock,
                mContextMock,
                GlicHelper.Caller.NEW_TAB_PAGE);

        verify(mSnackbarManagerMock, times(2)).showSnackbar(any(Snackbar.class));
    }

    @Test
    public void testShowUnpinnedSnackbar() {
        // Arrange.
        when(mContextMock.getString(R.string.glic_button_unpinned)).thenReturn("Gemini unpinned");
        when(mContextMock.getString(R.string.undo)).thenReturn("Undo");

        // Act: Show unpinned snackbar.
        GlicHelper.showUnpinnedSnackbar(mSnackbarManagerMock, mContextMock, mProfileMock);

        // Verify.
        ArgumentCaptor<Snackbar> captor = ArgumentCaptor.forClass(Snackbar.class);
        verify(mSnackbarManagerMock).showSnackbar(captor.capture());
        Snackbar snackbar = captor.getValue();
        assertEquals(Snackbar.UMA_GLIC_UNPIN_UNDO, snackbar.getIdentifierForTesting());
        assertEquals("Gemini unpinned", snackbar.getTextForTesting());
        assertEquals("Undo", snackbar.getActionText());

        // Act: Trigger "Undo".
        SnackbarController controller = snackbar.getController();
        assertNotNull(controller);
        controller.onAction(null);

        // Verify.
        verify(mPrefServiceMock).setBoolean(GlicPrefNames.GLIC_PINNED_TO_TABSTRIP, true);
        assertEquals(
                1, mUserActionTester.getActionCount("Glic.Interaction.TabStripButton.UndoUnpin"));
    }

    @Test
    public void testShowMicDisabledSnackbar_PermissionAlreadyGranted() {
        when(mWindowAndroidMock.hasPermission(Manifest.permission.RECORD_AUDIO)).thenReturn(true);

        GlicHelper.showMicDisabledSnackbar(mWindowAndroidMock);

        verify(mSnackbarManagerMock, never()).showSnackbar(any(Snackbar.class));
    }

    @Test
    public void testShowMicDisabledSnackbar_NullActivity() {
        when(mWindowAndroidMock.hasPermission(Manifest.permission.RECORD_AUDIO)).thenReturn(false);
        when(mWindowAndroidMock.getActivity()).thenReturn(new WeakReference<>(null));

        GlicHelper.showMicDisabledSnackbar(mWindowAndroidMock);

        verify(mSnackbarManagerMock, never()).showSnackbar(any(Snackbar.class));
    }

    @Test
    public void testShowMicDisabledSnackbar_NonSnackbarManageableActivity() {
        when(mWindowAndroidMock.hasPermission(Manifest.permission.RECORD_AUDIO)).thenReturn(false);
        Activity nonManageableActivity = Robolectric.buildActivity(Activity.class).get();
        when(mWindowAndroidMock.getActivity())
                .thenReturn(new WeakReference<>(nonManageableActivity));

        GlicHelper.showMicDisabledSnackbar(mWindowAndroidMock);

        verify(mSnackbarManagerMock, never()).showSnackbar(any(Snackbar.class));
    }

    @Test
    public void testShowMicDisabledSnackbar_NullSnackbarManager() {
        when(mWindowAndroidMock.hasPermission(Manifest.permission.RECORD_AUDIO)).thenReturn(false);
        SnackbarManageableActivity activity =
                Robolectric.buildActivity(SnackbarManageableActivity.class).get();
        when(mWindowAndroidMock.getActivity()).thenReturn(new WeakReference<>(activity));

        GlicHelper.showMicDisabledSnackbar(mWindowAndroidMock);

        verify(mSnackbarManagerMock, never()).showSnackbar(any(Snackbar.class));
    }

    @Test
    public void testShowMicDisabledSnackbar_ActivityFinishing() {
        when(mWindowAndroidMock.hasPermission(Manifest.permission.RECORD_AUDIO)).thenReturn(false);
        SnackbarManageableActivity activity =
                Robolectric.buildActivity(SnackbarManageableActivity.class).get();
        activity.mSnackbarManager = mSnackbarManagerMock;
        activity.finish();
        when(mWindowAndroidMock.getActivity()).thenReturn(new WeakReference<>(activity));

        GlicHelper.showMicDisabledSnackbar(mWindowAndroidMock);

        verify(mSnackbarManagerMock, never()).showSnackbar(any());
    }

    @Test
    public void testShowMicDisabledSnackbar_Success() {
        // Arrange.
        SnackbarManageableActivity activity =
                Robolectric.buildActivity(SnackbarManageableActivity.class).get();
        activity.mSnackbarManager = mSnackbarManagerMock;
        when(mWindowAndroidMock.hasPermission(Manifest.permission.RECORD_AUDIO)).thenReturn(false);
        when(mWindowAndroidMock.getActivity()).thenReturn(new WeakReference<>(activity));

        String expectedText = activity.getString(R.string.glic_mic_disabled_snackbar);
        String expectedActionText = activity.getString(R.string.settings);
        ContextUtils.initApplicationContextForTests(mContextMock);
        when(mContextMock.getPackageName()).thenReturn("org.chromium.chrome");

        // Act: Show mic disabled snackbar.
        GlicHelper.showMicDisabledSnackbar(mWindowAndroidMock);

        // Verify.
        ArgumentCaptor<Snackbar> captor = ArgumentCaptor.forClass(Snackbar.class);
        verify(mSnackbarManagerMock).showSnackbar(captor.capture());
        Snackbar snackbar = captor.getValue();
        assertEquals(Snackbar.UMA_GLIC_MIC_DISABLED, snackbar.getIdentifierForTesting());
        assertEquals(expectedText, snackbar.getTextForTesting());
        assertEquals(expectedActionText, snackbar.getActionText());

        // Act: Trigger "Settings".
        SnackbarController controller = snackbar.getController();
        assertNotNull(controller);
        controller.onAction(null);

        // Verify.
        assertEquals(
                1,
                mUserActionTester.getActionCount(
                        "Glic.Interaction.MicDisabledSnackbar.SettingsClicked"));
        ArgumentCaptor<Intent> intentCaptor = ArgumentCaptor.forClass(Intent.class);
        verify(mContextMock).startActivity(intentCaptor.capture(), isNull());
        Intent intent = intentCaptor.getValue();
        assertEquals(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, intent.getAction());
        assertEquals(Uri.parse("package:org.chromium.chrome"), intent.getData());
        assertEquals(
                Intent.FLAG_ACTIVITY_NEW_TASK, intent.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK);
    }

    @Test
    public void testShowCameraDisabledSnackbar_OpensAppSettings() {
        SnackbarManageableActivity activity =
                Robolectric.buildActivity(SnackbarManageableActivity.class).get();
        activity.mSnackbarManager = mSnackbarManagerMock;
        when(mWindowAndroidMock.getActivity()).thenReturn(new WeakReference<>(activity));
        ContextUtils.initApplicationContextForTests(mContextMock);
        when(mContextMock.getPackageName()).thenReturn("org.chromium.chrome");

        GlicHelper.showCameraDisabledSnackbar(mWindowAndroidMock, /* openGlicSettings= */ false);

        ArgumentCaptor<Snackbar> captor = ArgumentCaptor.forClass(Snackbar.class);
        verify(mSnackbarManagerMock).showSnackbar(captor.capture());
        Snackbar snackbar = captor.getValue();
        assertEquals(Snackbar.UMA_GLIC_CAMERA_DISABLED, snackbar.getIdentifierForTesting());
        assertEquals(
                activity.getString(R.string.page_info_android_ar_camera_blocked),
                snackbar.getTextForTesting());
        assertEquals(
                activity.getString(R.string.glic_camera_disabled_snackbar_action),
                snackbar.getActionText());

        SnackbarController controller = snackbar.getController();
        assertNotNull(controller);
        controller.onAction(null);

        assertEquals(
                1,
                mUserActionTester.getActionCount(
                        "Glic.Interaction.CameraDisabledSnackbar.SettingsClicked"));
        ArgumentCaptor<Intent> intentCaptor = ArgumentCaptor.forClass(Intent.class);
        verify(mContextMock).startActivity(intentCaptor.capture(), isNull());
        Intent intent = intentCaptor.getValue();
        assertEquals(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, intent.getAction());
        assertEquals(Uri.parse("package:org.chromium.chrome"), intent.getData());
        assertEquals(
                Intent.FLAG_ACTIVITY_NEW_TASK, intent.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK);
    }

    @Test
    public void testShowCameraDisabledSnackbar_OpensGlicSettings() {
        SnackbarManageableActivity activity =
                Robolectric.buildActivity(SnackbarManageableActivity.class).get();
        activity.mSnackbarManager = mSnackbarManagerMock;
        when(mWindowAndroidMock.getActivity()).thenReturn(new WeakReference<>(activity));
        SettingsNavigation settingsNavigation = mock(SettingsNavigation.class);
        SettingsNavigationFactory.setInstanceForTesting(settingsNavigation);

        GlicHelper.showCameraDisabledSnackbar(mWindowAndroidMock, /* openGlicSettings= */ true);

        ArgumentCaptor<Snackbar> captor = ArgumentCaptor.forClass(Snackbar.class);
        verify(mSnackbarManagerMock).showSnackbar(captor.capture());
        Snackbar snackbar = captor.getValue();
        assertEquals(
                activity.getString(R.string.glic_camera_disabled_snackbar),
                snackbar.getTextForTesting());
        snackbar.getController().onAction(null);

        assertEquals(
                1,
                mUserActionTester.getActionCount(
                        "Glic.Interaction.CameraDisabledSnackbar.SettingsClicked"));
        ArgumentCaptor<Bundle> argsCaptor = ArgumentCaptor.forClass(Bundle.class);
        verify(settingsNavigation)
                .startSettings(eq(activity), eq(GlicSettings.class), argsCaptor.capture());
        assertEquals(
                GlicNavigationUtils.FIELD_CAMERA_PERMISSION,
                argsCaptor.getValue().getString(GlicNavigationUtils.EXTRA_HIGHLIGHT_FIELD));
    }

    @Test
    public void testRequestCameraOsPermission_Granted() {
        assertEquals(
                List.of(true),
                requestCameraOsPermissionWithResult(new int[] {PackageManager.PERMISSION_GRANTED}));
    }

    @Test
    public void testRequestCameraOsPermission_Denied() {
        assertEquals(
                List.of(false),
                requestCameraOsPermissionWithResult(new int[] {PackageManager.PERMISSION_DENIED}));
    }

    @Test
    public void testRequestCameraOsPermission_AlreadyGranted() {
        when(mWindowAndroidMock.hasPermission(Manifest.permission.CAMERA)).thenReturn(true);
        List<Boolean> results = new ArrayList<>();

        GlicHelper.requestCameraOsPermission(mWindowAndroidMock, results::add);

        assertEquals(List.of(true), results);
        verify(mWindowAndroidMock, never()).requestPermissions(any(), any());
    }

    @Test
    public void testRequestCameraOsPermission_ActivityAlreadyDestroyed() {
        ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).setup();
        controller.pause().stop().destroy();
        when(mWindowAndroidMock.hasPermission(Manifest.permission.CAMERA)).thenReturn(false);
        when(mWindowAndroidMock.getActivity()).thenReturn(new WeakReference<>(controller.get()));
        List<Boolean> results = new ArrayList<>();

        GlicHelper.requestCameraOsPermission(mWindowAndroidMock, results::add);

        assertEquals(List.of(false), results);
        verify(mWindowAndroidMock, never()).requestPermissions(any(), any());
    }

    @Test
    public void testRequestCameraOsPermission_ActivityFinishing() {
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        activity.finish();
        when(mWindowAndroidMock.hasPermission(Manifest.permission.CAMERA)).thenReturn(false);
        when(mWindowAndroidMock.getActivity()).thenReturn(new WeakReference<>(activity));
        List<Boolean> results = new ArrayList<>();

        GlicHelper.requestCameraOsPermission(mWindowAndroidMock, results::add);

        assertEquals(List.of(false), results);
        verify(mWindowAndroidMock, never()).requestPermissions(any(), any());
    }

    @Test
    public void testShowCameraDisabledSnackbar_ActivityFinishing() {
        SnackbarManageableActivity activity =
                Robolectric.buildActivity(SnackbarManageableActivity.class).get();
        activity.mSnackbarManager = mSnackbarManagerMock;
        activity.finish();
        when(mWindowAndroidMock.getActivity()).thenReturn(new WeakReference<>(activity));

        GlicHelper.showCameraDisabledSnackbar(mWindowAndroidMock, /* openGlicSettings= */ false);

        verify(mSnackbarManagerMock, never()).showSnackbar(any());
    }

    @Test
    public void testShowCameraPermissionDialog_NoActivity() {
        when(mWindowAndroidMock.getActivity()).thenReturn(new WeakReference<>(null));
        List<Integer> results = new ArrayList<>();

        GlicHelper.showCameraPermissionDialog(mWindowAndroidMock, results::add);

        assertEquals(List.of(CameraDialogResult.DISMISSED), results);
    }

    @Test
    public void testShowCameraPermissionDialog_NoModalDialogManager() {
        when(mWindowAndroidMock.getActivity())
                .thenReturn(
                        new WeakReference<>(
                                Robolectric.buildActivity(Activity.class).setup().get()));
        when(mWindowAndroidMock.getModalDialogManager()).thenReturn(null);
        List<Integer> results = new ArrayList<>();

        GlicHelper.showCameraPermissionDialog(mWindowAndroidMock, results::add);

        assertEquals(List.of(CameraDialogResult.DISMISSED), results);
    }

    @Test
    public void testShowCameraPermissionDialog_ActivityAlreadyDestroyed() {
        ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).setup();
        controller.pause().stop().destroy();
        when(mWindowAndroidMock.getActivity()).thenReturn(new WeakReference<>(controller.get()));
        ModalDialogManager modalDialogManager =
                new ModalDialogManager(mPresenterMock, ModalDialogType.APP);
        when(mWindowAndroidMock.getModalDialogManager()).thenReturn(modalDialogManager);
        List<Integer> results = new ArrayList<>();

        GlicHelper.showCameraPermissionDialog(mWindowAndroidMock, results::add);

        assertEquals(List.of(CameraDialogResult.DISMISSED), results);
        assertNull(modalDialogManager.getCurrentDialogForTest());
    }

    @Test
    public void testShowMicPermissionDialog_ActivityFinishing() {
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        activity.finish();
        when(mWindowAndroidMock.getActivity()).thenReturn(new WeakReference<>(activity));
        ModalDialogManager modalDialogManager =
                new ModalDialogManager(mPresenterMock, ModalDialogType.APP);
        when(mWindowAndroidMock.getModalDialogManager()).thenReturn(modalDialogManager);
        List<Boolean> results = new ArrayList<>();

        GlicHelper.showMicPermissionDialog(mWindowAndroidMock, results::add);

        assertEquals(List.of(false), results);
        assertNull(modalDialogManager.getCurrentDialogForTest());
    }

    @Test
    public void testShowMicPermissionDialog_ActivityAlreadyDestroyed() {
        ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).setup();
        controller.pause().stop().destroy();
        when(mWindowAndroidMock.getActivity()).thenReturn(new WeakReference<>(controller.get()));
        ModalDialogManager modalDialogManager =
                new ModalDialogManager(mPresenterMock, ModalDialogType.APP);
        when(mWindowAndroidMock.getModalDialogManager()).thenReturn(modalDialogManager);
        List<Boolean> results = new ArrayList<>();

        GlicHelper.showMicPermissionDialog(mWindowAndroidMock, results::add);

        assertEquals(List.of(false), results);
        assertNull(modalDialogManager.getCurrentDialogForTest());
    }

    private PropertyModel showCameraPermissionDialog(
            ModalDialogManager modalDialogManager, List<Integer> results) {
        TestActivity activity = Robolectric.buildActivity(TestActivity.class).setup().get();
        activity.setTheme(R.style.Theme_BrowserUI_DayNight);
        when(mWindowAndroidMock.getActivity()).thenReturn(new WeakReference<>(activity));
        when(mWindowAndroidMock.getModalDialogManager()).thenReturn(modalDialogManager);

        GlicHelper.showCameraPermissionDialog(mWindowAndroidMock, results::add);

        PropertyModel model = modalDialogManager.getCurrentDialogForTest();
        assertNotNull("The dialog should be showing.", model);
        assertTrue("No result before the dialog closes.", results.isEmpty());
        return model;
    }

    @Test
    public void testShowCameraPermissionDialog_Allow() {
        ModalDialogManager modalDialogManager =
                new ModalDialogManager(mPresenterMock, ModalDialogType.APP);
        List<Integer> results = new ArrayList<>();
        PropertyModel model = showCameraPermissionDialog(modalDialogManager, results);

        model.get(ModalDialogProperties.CONTROLLER).onClick(model, ButtonType.POSITIVE);

        assertEquals(List.of(CameraDialogResult.ALLOWED), results);
    }

    @Test
    public void testShowCameraPermissionDialog_DontAllow() {
        ModalDialogManager modalDialogManager =
                new ModalDialogManager(mPresenterMock, ModalDialogType.APP);
        List<Integer> results = new ArrayList<>();
        PropertyModel model = showCameraPermissionDialog(modalDialogManager, results);

        model.get(ModalDialogProperties.CONTROLLER).onClick(model, ButtonType.NEGATIVE);

        assertEquals(List.of(CameraDialogResult.DECLINED), results);
    }

    @Test
    public void testShowCameraPermissionDialog_BackOrTouchOutside() {
        ModalDialogManager modalDialogManager =
                new ModalDialogManager(mPresenterMock, ModalDialogType.APP);
        List<Integer> results = new ArrayList<>();
        PropertyModel model = showCameraPermissionDialog(modalDialogManager, results);

        modalDialogManager.dismissDialog(
                model, DialogDismissalCause.NAVIGATE_BACK_OR_TOUCH_OUTSIDE);

        assertEquals(List.of(CameraDialogResult.DISMISSED), results);
    }

    @Test
    public void testShowCameraPermissionDialog_SettingsLink() {
        ModalDialogManager modalDialogManager =
                new ModalDialogManager(mPresenterMock, ModalDialogType.APP);
        List<Integer> results = new ArrayList<>();
        PropertyModel model = showCameraPermissionDialog(modalDialogManager, results);

        // The settings link closes the dialog with ACTION_ON_CONTENT.
        modalDialogManager.dismissDialog(model, DialogDismissalCause.ACTION_ON_CONTENT);

        assertEquals(List.of(CameraDialogResult.DISMISSED), results);
    }

    private List<Boolean> requestCameraOsPermissionWithResult(int[] grantResults) {
        when(mWindowAndroidMock.hasPermission(Manifest.permission.CAMERA)).thenReturn(false);
        when(mWindowAndroidMock.getActivity())
                .thenReturn(
                        new WeakReference<>(
                                Robolectric.buildActivity(Activity.class).setup().get()));
        List<Boolean> results = new ArrayList<>();

        GlicHelper.requestCameraOsPermission(mWindowAndroidMock, results::add);

        ArgumentCaptor<PermissionCallback> callbackCaptor =
                ArgumentCaptor.forClass(PermissionCallback.class);
        verify(mWindowAndroidMock)
                .requestPermissions(
                        aryEq(new String[] {Manifest.permission.CAMERA}), callbackCaptor.capture());
        assertTrue(results.isEmpty());
        callbackCaptor
                .getValue()
                .onRequestPermissionsResult(
                        new String[] {Manifest.permission.CAMERA}, grantResults);
        return results;
    }

    @Test
    public void testRequestMicOsPermission_AlreadyGranted() {
        when(mWindowAndroidMock.hasPermission(Manifest.permission.RECORD_AUDIO)).thenReturn(true);
        List<Boolean> results = new ArrayList<>();

        GlicHelper.requestMicOsPermission(mWindowAndroidMock, results::add);

        assertEquals(List.of(true), results);
        verify(mWindowAndroidMock, never()).requestPermissions(any(), any());
    }

    @Test
    public void testRequestMicOsPermission_NoActivity() {
        when(mWindowAndroidMock.hasPermission(Manifest.permission.RECORD_AUDIO)).thenReturn(false);
        when(mWindowAndroidMock.getActivity()).thenReturn(new WeakReference<>(null));
        List<Boolean> results = new ArrayList<>();

        GlicHelper.requestMicOsPermission(mWindowAndroidMock, results::add);

        assertEquals(List.of(false), results);
        verify(mWindowAndroidMock, never()).requestPermissions(any(), any());
    }

    @Test
    public void testRequestMicOsPermission_Granted() {
        assertEquals(
                List.of(true),
                requestMicOsPermissionWithResult(new int[] {PackageManager.PERMISSION_GRANTED}));
    }

    @Test
    public void testRequestMicOsPermission_Denied() {
        assertEquals(
                List.of(false),
                requestMicOsPermissionWithResult(new int[] {PackageManager.PERMISSION_DENIED}));
    }

    @Test
    public void testRequestMicOsPermission_Cancelled() {
        assertEquals(List.of(false), requestMicOsPermissionWithResult(new int[0]));
    }

    @Test
    public void testRequestMicOsPermission_ActivityDestroyed() {
        ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).setup();
        when(mWindowAndroidMock.hasPermission(Manifest.permission.RECORD_AUDIO)).thenReturn(false);
        when(mWindowAndroidMock.getActivity()).thenReturn(new WeakReference<>(controller.get()));
        List<Boolean> results = new ArrayList<>();

        GlicHelper.requestMicOsPermission(mWindowAndroidMock, results::add);
        ArgumentCaptor<PermissionCallback> callbackCaptor =
                ArgumentCaptor.forClass(PermissionCallback.class);
        verify(mWindowAndroidMock).requestPermissions(any(), callbackCaptor.capture());
        assertTrue(results.isEmpty());

        controller.pause().stop().destroy();
        assertEquals(List.of(false), results);

        // A late result is ignored.
        callbackCaptor
                .getValue()
                .onRequestPermissionsResult(
                        new String[] {Manifest.permission.RECORD_AUDIO},
                        new int[] {PackageManager.PERMISSION_GRANTED});
        assertEquals(List.of(false), results);
    }

    private List<Boolean> requestMicOsPermissionWithResult(int[] grantResults) {
        when(mWindowAndroidMock.hasPermission(Manifest.permission.RECORD_AUDIO)).thenReturn(false);
        when(mWindowAndroidMock.getActivity())
                .thenReturn(
                        new WeakReference<>(
                                Robolectric.buildActivity(Activity.class).setup().get()));
        List<Boolean> results = new ArrayList<>();

        GlicHelper.requestMicOsPermission(mWindowAndroidMock, results::add);

        ArgumentCaptor<PermissionCallback> callbackCaptor =
                ArgumentCaptor.forClass(PermissionCallback.class);
        verify(mWindowAndroidMock)
                .requestPermissions(
                        aryEq(new String[] {Manifest.permission.RECORD_AUDIO}),
                        callbackCaptor.capture());
        assertTrue(results.isEmpty());
        callbackCaptor
                .getValue()
                .onRequestPermissionsResult(
                        new String[] {Manifest.permission.RECORD_AUDIO}, grantResults);
        return results;
    }

    @Test
    public void testIsWindowVisible_NullOrInvalidActivity_ReturnsFalse() {
        assertFalse(GlicHelper.isWindowVisible(null));

        when(mWindowAndroidMock.getActivity()).thenReturn(new WeakReference<>(null));
        assertFalse(GlicHelper.isWindowVisible(mWindowAndroidMock));

        Activity pipActivity = Robolectric.buildActivity(Activity.class).setup().get();
        pipActivity.enterPictureInPictureMode(new PictureInPictureParams.Builder().build());
        when(mWindowAndroidMock.getActivity()).thenReturn(new WeakReference<>(pipActivity));
        assertFalse(GlicHelper.isWindowVisible(mWindowAndroidMock));

        Activity finishingActivity = Robolectric.buildActivity(Activity.class).setup().get();
        finishingActivity.finish();
        when(mWindowAndroidMock.getActivity()).thenReturn(new WeakReference<>(finishingActivity));
        assertFalse(GlicHelper.isWindowVisible(mWindowAndroidMock));

        ActivityController<Activity> destroyedController =
                Robolectric.buildActivity(Activity.class).setup();
        Activity destroyedActivity = destroyedController.get();
        destroyedController.pause().stop().destroy();
        when(mWindowAndroidMock.getActivity()).thenReturn(new WeakReference<>(destroyedActivity));
        assertFalse(GlicHelper.isWindowVisible(mWindowAndroidMock));
    }

    @Test
    public void testIsWindowVisible_ChecksActivityState() {
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        when(mWindowAndroidMock.getActivity()).thenReturn(new WeakReference<>(activity));

        when(mWindowAndroidMock.getActivityState()).thenReturn(ActivityState.CREATED);
        assertFalse(GlicHelper.isWindowVisible(mWindowAndroidMock));

        when(mWindowAndroidMock.getActivityState()).thenReturn(ActivityState.STARTED);
        assertTrue(GlicHelper.isWindowVisible(mWindowAndroidMock));

        when(mWindowAndroidMock.getActivityState()).thenReturn(ActivityState.RESUMED);
        assertTrue(GlicHelper.isWindowVisible(mWindowAndroidMock));

        when(mWindowAndroidMock.getActivityState()).thenReturn(ActivityState.PAUSED);
        assertTrue(GlicHelper.isWindowVisible(mWindowAndroidMock));

        when(mWindowAndroidMock.getActivityState()).thenReturn(ActivityState.STOPPED);
        assertFalse(GlicHelper.isWindowVisible(mWindowAndroidMock));

        when(mWindowAndroidMock.getActivityState()).thenReturn(ActivityState.DESTROYED);
        assertFalse(GlicHelper.isWindowVisible(mWindowAndroidMock));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR + ":show_glic_setting_toggle/true")
    public void testGetAndroidEntryPoint_BottomBar() {
        GlicEnabling.setEnabledForTesting(true);
        // Even with adaptive toolbar set to GLIC, bottom bar takes precedence.
        AdaptiveToolbarPrefs.saveToolbarButtonManualOverride(
                mProfileMock, AdaptiveToolbarButtonVariant.GLIC);

        when(mPrefServiceMock.getBoolean(Pref.BOTTOM_BAR_GLIC_BUTTON_ENABLED)).thenReturn(true);
        assertEquals(AndroidEntryPoint.BOTTOM_BAR, GlicHelper.getAndroidEntryPoint(mProfileMock));

        when(mPrefServiceMock.getBoolean(Pref.BOTTOM_BAR_GLIC_BUTTON_ENABLED)).thenReturn(false);
        assertEquals(
                AndroidEntryPoint.THREE_DOT_ONLY, GlicHelper.getAndroidEntryPoint(mProfileMock));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testGetAndroidEntryPoint_SidePanelTabstrip() {
        GlicEnabling.setEnabledForTesting(true);
        GlicUtils.setIsSidePanelFormFactorForTesting(true);
        // Even with adaptive toolbar set to GLIC, side-panel form factor takes precedence.
        AdaptiveToolbarPrefs.saveToolbarButtonManualOverride(
                mProfileMock, AdaptiveToolbarButtonVariant.GLIC);

        when(mPrefServiceMock.getBoolean(GlicPrefNames.GLIC_PINNED_TO_TABSTRIP)).thenReturn(true);
        assertEquals(AndroidEntryPoint.TABSTRIP, GlicHelper.getAndroidEntryPoint(mProfileMock));

        when(mPrefServiceMock.getBoolean(GlicPrefNames.GLIC_PINNED_TO_TABSTRIP)).thenReturn(false);
        assertEquals(
                AndroidEntryPoint.THREE_DOT_ONLY, GlicHelper.getAndroidEntryPoint(mProfileMock));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testGetAndroidEntryPoint_AdaptiveToolbarSelection() {
        GlicEnabling.setEnabledForTesting(true);
        AdaptiveToolbarPrefs.saveToolbarButtonManualOverride(
                mProfileMock, AdaptiveToolbarButtonVariant.GLIC);
        assertEquals(
                AndroidEntryPoint.ADAPTIVE_TOOLBAR, GlicHelper.getAndroidEntryPoint(mProfileMock));

        AdaptiveToolbarPrefs.saveToolbarButtonManualOverride(
                mProfileMock, AdaptiveToolbarButtonVariant.NEW_TAB);
        assertEquals(
                AndroidEntryPoint.THREE_DOT_ONLY, GlicHelper.getAndroidEntryPoint(mProfileMock));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testGetAndroidEntryPoint_ThreeDotOnlyWhenCustomizationDisabled() {
        GlicEnabling.setEnabledForTesting(true);
        AdaptiveToolbarPrefs.saveToolbarButtonManualOverride(
                mProfileMock, AdaptiveToolbarButtonVariant.GLIC);
        AdaptiveToolbarPrefs.saveToolbarSettingsToggleState(mProfileMock, false);
        assertEquals(
                AndroidEntryPoint.THREE_DOT_ONLY, GlicHelper.getAndroidEntryPoint(mProfileMock));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @DisableFeatures({
        ChromeFeatureList.ANDROID_BOTTOM_BAR,
        ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL,
    })
    public void testGetAndroidEntryPoint_NonFoldableTabletExcludesAdaptiveToolbar() {
        GlicEnabling.setEnabledForTesting(true);
        DeviceInfo.setIsDesktopForTesting(false);
        AdaptiveToolbarPrefs.saveToolbarButtonManualOverride(
                mProfileMock, AdaptiveToolbarButtonVariant.GLIC);

        // Non-foldable tablets do not show Glic in the adaptive toolbar.
        assertEquals(
                AndroidEntryPoint.THREE_DOT_ONLY, GlicHelper.getAndroidEntryPoint(mProfileMock));

        // Unfolded foldables still support the adaptive toolbar shortcut.
        DeviceInfo.setIsFoldableForTesting(true);
        assertEquals(
                AndroidEntryPoint.ADAPTIVE_TOOLBAR, GlicHelper.getAndroidEntryPoint(mProfileMock));
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_BOTTOM_BAR + ":show_glic_setting_toggle/true",
        ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL,
        ChromeFeatureList.GLIC_ANDROID_TABLET,
    })
    public void testGetAndroidEntryPoint_UsesLastTrackedFocusedActivityContext() {
        GlicEnabling.setEnabledForTesting(true);
        DeviceInfo.setIsDesktopForTesting(false);
        when(mPrefServiceMock.getBoolean(Pref.BOTTOM_BAR_GLIC_BUTTON_ENABLED)).thenReturn(true);
        when(mPrefServiceMock.getBoolean(GlicPrefNames.GLIC_PINNED_TO_TABSTRIP)).thenReturn(true);

        // Without a focused Activity, falls back to phone ApplicationContext -> BOTTOM_BAR.
        assertEquals(AndroidEntryPoint.BOTTOM_BAR, GlicHelper.getAndroidEntryPoint(mProfileMock));

        // Register a focused Activity with a tablet configuration (bottom bar ineligible, side
        // panel form factor enabled) and verify form-factor detection uses the Activity context.
        Configuration tabletConfig =
                new Configuration(
                        ContextUtils.getApplicationContext().getResources().getConfiguration());
        tabletConfig.smallestScreenWidthDp = 600;
        Context tabletContext =
                ContextUtils.getApplicationContext().createConfigurationContext(tabletConfig);
        ActivityController<ConfiguredResourcesActivity> controller =
                Robolectric.buildActivity(ConfiguredResourcesActivity.class).setup();
        ConfiguredResourcesActivity tabletActivity = controller.get();
        tabletActivity.mOverrideResources = tabletContext.getResources();
        try {
            assertEquals(tabletActivity, ApplicationStatus.getLastTrackedFocusedActivity());
            assertEquals(AndroidEntryPoint.TABSTRIP, GlicHelper.getAndroidEntryPoint(mProfileMock));
        } finally {
            controller.pause().stop().destroy();
        }
    }

    @Test
    public void testGlicTaskSnackbarDelegate_ServiceLoaderResolution() {
        GlicTaskSnackbarDelegate delegate =
                ServiceLoaderUtil.maybeCreate(GlicTaskSnackbarDelegate.class);
        assertNotNull(delegate);
        assertTrue(delegate instanceof GlicHelper.TaskSnackbarDelegateImpl);
    }
}
