// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.history;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.app.download.home.DownloadActivity;
import org.chromium.chrome.browser.download.DownloadUtils;
import org.chromium.chrome.browser.password_manager.CredentialManagerLauncher;
import org.chromium.chrome.browser.password_manager.CredentialManagerLauncherFactory;
import org.chromium.chrome.browser.password_manager.LoginDbDeprecationUtilBridge;
import org.chromium.chrome.browser.password_manager.ManagePasswordsReferrer;
import org.chromium.chrome.browser.password_manager.PasswordManagerBackendSupportHelper;
import org.chromium.chrome.browser.password_manager.PasswordManagerHelper;
import org.chromium.chrome.browser.password_manager.PasswordManagerHelperJni;
import org.chromium.chrome.browser.password_manager.PasswordManagerUtilBridge;
import org.chromium.chrome.browser.password_manager.PasswordManagerUtilBridgeJni;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.browser_ui.settings.SettingsNavigation.SettingsFragment;
import org.chromium.components.browser_ui.site_settings.SingleWebsiteSettings;
import org.chromium.components.browser_ui.site_settings.WebsiteAddress;
import org.chromium.components.critical_actions.ActionType;
import org.chromium.components.sync.SyncService;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.url.GURL;

import java.util.function.Supplier;

/** Unit tests for {@link CriticalActionLinkoutLauncherImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
public class CriticalActionLinkoutLauncherImplUnitTest {
    private static final GURL VISIT_URL = new GURL("https://www.example.com/checkout");
    private static final String CLICK_HISTOGRAM = "HistoryPage.CriticalAction.Click";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Profile mProfile;
    @Mock private Profile mOtrProfile;
    @Mock private Tab mTab;
    @Mock private SettingsNavigation mSettingsNavigation;
    @Mock private ModalDialogManager.Presenter mModalDialogPresenter;
    @Mock private SyncService mSyncService;
    @Mock private PasswordManagerHelper.Natives mPasswordManagerHelperJni;
    @Mock private PasswordManagerUtilBridge.Natives mPasswordManagerUtilBridgeJni;
    @Mock private PasswordManagerBackendSupportHelper mBackendSupportHelper;
    @Mock private CredentialManagerLauncherFactory mCredentialManagerLauncherFactory;
    @Mock private CredentialManagerLauncher mCredentialManagerLauncher;
    @Captor private ArgumentCaptor<Bundle> mFragmentArgsCaptor;

    private final OtrProfileId mOtrProfileId = new OtrProfileId("profile::primary_otr");
    private Activity mActivity;
    private ModalDialogManager mModalDialogManager;
    private CriticalActionLinkoutLauncherImpl mLauncher;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        SettingsNavigationFactory.setInstanceForTesting(mSettingsNavigation);
        mModalDialogManager =
                new ModalDialogManager(
                        mModalDialogPresenter, ModalDialogManager.ModalDialogType.APP);
        ProfileManager.setLastUsedProfileForTesting(mProfile);
        mLauncher = createLauncher(mProfile, /* tabSupplier= */ null);
    }

    private CriticalActionLinkoutLauncherImpl createLauncher(
            Profile profile, @Nullable Supplier<Tab> tabSupplier) {
        return new CriticalActionLinkoutLauncherImpl(
                mActivity, profile, () -> mModalDialogManager, tabSupplier);
    }

    private void setUpPasswordManager() {
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        SyncServiceFactory.setInstanceForTesting(mSyncService);
        PasswordManagerHelperJni.setInstanceForTesting(mPasswordManagerHelperJni);
        when(mPasswordManagerUtilBridgeJni.isPasswordManagerAvailable(anyBoolean()))
                .thenReturn(true);
        PasswordManagerUtilBridgeJni.setInstanceForTesting(mPasswordManagerUtilBridgeJni);
        LoginDbDeprecationUtilBridge.setHasCsvFileForTesting(false);
        when(mBackendSupportHelper.isBackendPresent()).thenReturn(true);
        PasswordManagerBackendSupportHelper.setInstanceForTesting(mBackendSupportHelper);
        when(mCredentialManagerLauncherFactory.createLauncher())
                .thenReturn(mCredentialManagerLauncher);
        CredentialManagerLauncherFactory.setFactoryForTesting(mCredentialManagerLauncherFactory);
    }

    /** Checks that Downloads was opened, for the given off-the-record profile if any. */
    private void assertDownloadsOpened(@Nullable OtrProfileId otrProfileId) {
        Intent intent = shadowOf(mActivity).getNextStartedActivity();
        assertEquals(DownloadActivity.class.getName(), intent.getComponent().getClassName());
        assertEquals(
                OtrProfileId.serialize(otrProfileId),
                intent.getStringExtra(DownloadUtils.EXTRA_OTR_PROFILE_ID));
    }

    @Test
    public void testCanLinkout() {
        for (@ActionType int actionType = 0; actionType <= ActionType.MAX_VALUE; actionType++) {
            assertEquals(actionType != ActionType.WEB_MCP_TOOL, mLauncher.canLinkout(actionType));
        }
    }

    @Test
    public void testCanLinkout_NoModalDialogManager() {
        CriticalActionLinkoutLauncherImpl launcher =
                new CriticalActionLinkoutLauncherImpl(
                        mActivity,
                        mProfile,
                        /* modalDialogManagerSupplier= */ null,
                        /* tabSupplier= */ null);

        // Password Manager can't be opened without a ModalDialogManager.
        assertFalse(launcher.canLinkout(ActionType.CREDENTIAL_ACCESS));
        assertFalse(launcher.canLinkout(ActionType.GOOGLE_PASSWORD_MANAGER));
        assertFalse(launcher.canLinkout(ActionType.FEDERATED_LOGIN));
        assertFalse(launcher.canLinkout(ActionType.CREDENTIALS_OTP));
        assertTrue(launcher.canLinkout(ActionType.FORM_FILL));
    }

    @Test
    public void testOpen_FormFill() {
        try (HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(CLICK_HISTOGRAM, ActionType.FORM_FILL)) {
            mLauncher.open(ActionType.FORM_FILL, VISIT_URL);
        }
        verify(mSettingsNavigation).startSettings(mActivity, SettingsFragment.AUTOFILL_PROFILES);
    }

    @Test
    public void testOpen_ContactInfo() {
        mLauncher.open(ActionType.FORM_FILL_CONTACT_INFO, VISIT_URL);
        verify(mSettingsNavigation).startSettings(mActivity, SettingsFragment.AUTOFILL_PROFILES);
    }

    @Test
    public void testOpen_Payments() {
        mLauncher.open(ActionType.FORM_FILL_PAYMENTS, VISIT_URL);
        verify(mSettingsNavigation).startSettings(mActivity, SettingsFragment.PAYMENT_METHODS);
    }

    @Test
    public void testOpen_SettingChange() {
        mLauncher.open(ActionType.SETTING_CHANGE, VISIT_URL);

        verify(mSettingsNavigation)
                .startSettings(
                        eq(mActivity),
                        eq(SingleWebsiteSettings.class),
                        mFragmentArgsCaptor.capture());
        WebsiteAddress address =
                (WebsiteAddress)
                        mFragmentArgsCaptor
                                .getValue()
                                .getSerializable(SingleWebsiteSettings.EXTRA_SITE_ADDRESS);
        assertEquals("https://www.example.com", address.getOrigin());
    }

    @Test
    public void testOpen_SettingChangeWithoutValidOrigin() {
        mLauncher.open(ActionType.SETTING_CHANGE, GURL.emptyGURL());
        verify(mSettingsNavigation).startSettings(mActivity);
    }

    @Test
    public void testOpen_Unknown() {
        mLauncher.open(ActionType.UNKNOWN, VISIT_URL);
        verify(mSettingsNavigation).startSettings(mActivity);
    }

    @Test
    public void testOpen_Download() {
        try (HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(CLICK_HISTOGRAM, ActionType.DOWNLOAD)) {
            mLauncher.open(ActionType.DOWNLOAD, VISIT_URL);
        }
        assertDownloadsOpened(/* otrProfileId= */ null);
    }

    @Test
    public void testOpen_Download_Incognito() {
        when(mOtrProfile.getOtrProfileId()).thenReturn(mOtrProfileId);
        when(mProfile.hasOffTheRecordProfile(mOtrProfileId)).thenReturn(true);

        createLauncher(mOtrProfile, /* tabSupplier= */ null).open(ActionType.DOWNLOAD, VISIT_URL);

        // Like other entry points, opens the Downloads of the current, Incognito, profile.
        assertDownloadsOpened(mOtrProfileId);
    }

    @Test
    public void testOpen_Download_IgnoresTabOfOtherProfile() {
        // E.g. the Hub's History pane shows the original profile's history while its current tab
        // may be Incognito. DownloadUtils would open the Downloads of the tab's profile.
        when(mTab.getProfile()).thenReturn(mOtrProfile);
        lenient().when(mOtrProfile.getOtrProfileId()).thenReturn(mOtrProfileId);
        lenient().when(mProfile.hasOffTheRecordProfile(mOtrProfileId)).thenReturn(true);

        createLauncher(mProfile, () -> mTab).open(ActionType.DOWNLOAD, VISIT_URL);

        assertDownloadsOpened(/* otrProfileId= */ null);
    }

    @Test
    public void testOpen_Password() {
        setUpPasswordManager();

        try (HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        CLICK_HISTOGRAM, ActionType.GOOGLE_PASSWORD_MANAGER)) {
            mLauncher.open(ActionType.GOOGLE_PASSWORD_MANAGER, VISIT_URL);
        }
        verify(mCredentialManagerLauncher)
                .getLocalCredentialManagerIntent(
                        eq(ManagePasswordsReferrer.CHROME_SETTINGS), any(), any());
    }

    @Test
    public void testOpen_Password_Incognito() {
        setUpPasswordManager();
        when(mOtrProfile.getOriginalProfile()).thenReturn(mProfile);

        try (HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        CLICK_HISTOGRAM, ActionType.CREDENTIAL_ACCESS)) {
            createLauncher(mOtrProfile, /* tabSupplier= */ null)
                    .open(ActionType.CREDENTIAL_ACCESS, VISIT_URL);
        }
        // Password Manager is opened for the original profile. The test SyncService is used for
        // any profile, so which account's passwords are shown can't be checked here.
        verify(mOtrProfile).getOriginalProfile();
        verify(mCredentialManagerLauncher)
                .getLocalCredentialManagerIntent(
                        eq(ManagePasswordsReferrer.CHROME_SETTINGS), any(), any());
    }

    @Test
    public void testOpen_Password_NoModalDialogManager() {
        // The ModalDialogManager went away after the row was bound.
        mModalDialogManager = null;
        assertFalse(mLauncher.canLinkout(ActionType.GOOGLE_PASSWORD_MANAGER));

        try (HistogramWatcher watcher =
                HistogramWatcher.newBuilder().expectNoRecords(CLICK_HISTOGRAM).build()) {
            mLauncher.open(ActionType.GOOGLE_PASSWORD_MANAGER, VISIT_URL);
        }
        // Password Manager isn't opened.
        verify(mProfile, never()).getOriginalProfile();
    }
}
