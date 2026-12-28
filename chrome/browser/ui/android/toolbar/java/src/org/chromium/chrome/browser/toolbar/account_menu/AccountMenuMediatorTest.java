// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.account_menu;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;

import static org.chromium.ui.test.util.MockitoHelper.doCallback;

import android.app.Activity;
import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.graphics.Bitmap;
import android.net.Uri;
import android.view.View.OnClickListener;

import androidx.annotation.StringRes;
import androidx.test.core.app.ApplicationProvider;

import org.junit.After;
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

import org.chromium.base.Callback;
import org.chromium.base.Promise;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.enterprise.util.ManagedBrowserUtils;
import org.chromium.chrome.browser.enterprise.util.ManagedBrowserUtilsJni;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.NewWindowAppSource;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestrator;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.profiles.FakeProfileAttributesStorage;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileAttributesStorage;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileManagerJni;
import org.chromium.chrome.browser.profiles.ProfileResolver;
import org.chromium.chrome.browser.profiles.ProfileResolverJni;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.signin.services.DisplayableProfileData;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtils;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtilsJni;
import org.chromium.chrome.browser.subscription_eligibility.AiSubscriptionTierNames;
import org.chromium.chrome.browser.subscription_eligibility.AiSubscriptionTierNamesJni;
import org.chromium.chrome.browser.subscription_eligibility.SubscriptionEligibilityService;
import org.chromium.chrome.browser.subscription_eligibility.SubscriptionEligibilityServiceFactory;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.sync.SyncSettingsUtils;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorSupplier;
import org.chromium.chrome.browser.toolbar.R;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuMediator.Event;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuProperties.ErrorCardProperties;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuProperties.IdentityCardProperties;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuProperties.ItemType;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuProperties.MenuItemProperties;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuProperties.ProfileRowProperties;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuProperties.PromoCardProperties;
import org.chromium.chrome.browser.toolbar.account_menu.AccountMenuProperties.SectionHeaderProperties;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncActivityLauncher;
import org.chromium.chrome.test.util.browser.signin.AccountManagerTestRule;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.browser_ui.settings.SettingsNavigation.SettingsFragment;
import org.chromium.components.browser_ui.util.CustomTabLauncher;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.signin.metrics.SigninPromoAction;
import org.chromium.components.signin.test.util.AccountCapabilitiesBuilder;
import org.chromium.components.signin.test.util.FakeAccountManagerFacade;
import org.chromium.components.signin.test.util.TestAccounts;
import org.chromium.components.sync.BookmarksLimitExceededHelpClickedSource;
import org.chromium.components.sync.SyncService;
import org.chromium.components.sync.SyncService.SyncStateChangedListener;
import org.chromium.components.sync.UserActionableError;
import org.chromium.components.trusted_vault.SecurityDomainId;
import org.chromium.components.trusted_vault.TrustedVaultClient;
import org.chromium.google_apis.gaia.DeviceManagementErrorDetails;
import org.chromium.google_apis.gaia.GoogleServiceAuthError;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.test.util.modaldialog.FakeModalDialogManager;

import java.lang.ref.WeakReference;
import java.util.List;

/** Unit tests for {@link AccountMenuMediator}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures({
    SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS,
    SigninFeatures.ENABLE_ACTIVITYLESS_SIGNIN_ALL_ENTRY_POINT
})
@DisableFeatures({
    SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_ERROR_CARD,
    SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS,
    SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING,
    SigninFeatures.AI_SUBSCRIPTION_AVATAR_RING_FOLLOWUP
})
public class AccountMenuMediatorTest {
    // Any tier: the tier is an opaque value from the server, and the tests mock its names for any
    // tier.
    private static final int AI_SUBSCRIPTION_TIER = 1;
    private static final String FIRST_PROFILE_NAME = "Person 1";
    private static final String PROFILE_1 = "Profile 1";
    private static final String PROFILE_2 = "Profile 2";

    private final FakeAccountManagerFacade mFakeAccountManagerFacade =
            spy(new FakeAccountManagerFacade());

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public final AccountManagerTestRule mAccountManagerTestRule =
            new AccountManagerTestRule(mFakeAccountManagerFacade);

    @Mock private WindowAndroid mWindowAndroid;
    @Mock private @Nullable Profile mProfile;
    @Mock private Profile mIncognitoProfile;
    @Mock private Profile mNewProfile;
    @Mock private TabCreator mIncognitoTabCreator;
    @Mock private TabCreator mRegularTabCreator;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabCreatorManager mTabCreatorManager;
    @Mock private MultiInstanceOrchestrator mOrchestrator;
    @Mock private SettingsNavigation mSettingsNavigation;
    @Mock private Runnable mDismissCallback;
    @Mock private IdentityServicesProvider mIdentityServicesProvider;
    @Mock private SigninManager mSigninManager;
    @Mock private SyncService mSyncService;
    @Mock private TrustedVaultClient.Backend mTrustedVaultBackend;
    @Mock private BottomSheetSigninAndHistorySyncCoordinator mSigninCoordinator;
    @Mock private SigninAndHistorySyncActivityLauncher mSigninLauncher;
    @Mock private CustomTabLauncher mCustomTabLauncher;
    @Mock private SigninMetricsUtils.Natives mSigninMetricsUtilsNativeMock;
    @Mock private ManagedBrowserUtils.Natives mManagedBrowserUtilsNatives;
    @Mock private ProfileManager.Natives mProfileManagerNatives;
    @Mock private ProfileResolver.Natives mProfileResolverNatives;
    @Mock private Profile mProfile2;
    @Mock private SubscriptionEligibilityService mSubscriptionEligibilityService;
    @Mock private AiSubscriptionTierNames.Natives mTierNamesJni;
    @Captor private ArgumentCaptor<Callback<Boolean>> mCallbackCaptor;
    @Captor private ArgumentCaptor<Callback<@Nullable Profile>> mProfileCallbackCaptor;
    @Captor private ArgumentCaptor<SyncStateChangedListener> mSyncStateChangedListenerCaptor;
    @Captor private ArgumentCaptor<Intent> mIntentCaptor;

    private final FakeProfileAttributesStorage mProfileAttributesStorage =
            new FakeProfileAttributesStorage();

    private Activity mActivity;
    private Context mContext;
    private ModelList mModelList;
    private AccountMenuMediator mMediator;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        ManagedBrowserUtilsJni.setInstanceForTesting(mManagedBrowserUtilsNatives);
        mContext = spy(ApplicationProvider.getApplicationContext());
        SettingsNavigationFactory.setInstanceForTesting(mSettingsNavigation);
        IdentityServicesProvider.setInstanceForTests(mIdentityServicesProvider);
        SyncServiceFactory.setInstanceForTesting(mSyncService);
        TrustedVaultClient.get(SecurityDomainId.CHROME_SYNC)
                .setBackendForTesting(mTrustedVaultBackend);
        doReturn(mProfile).when(mProfile).getOriginalProfile();
        doReturn(mSigninManager).when(mIdentityServicesProvider).getSigninManager(mProfile);
        doReturn(mAccountManagerTestRule.getIdentityManager())
                .when(mIdentityServicesProvider)
                .getIdentityManager(mProfile);
        doReturn(UserActionableError.NONE).when(mSyncService).getUserActionableError();
        doReturn(true).when(mSigninManager).isSigninAllowed();
        MultiInstanceOrchestratorFactory.setInstanceForTesting(mOrchestrator);
        TabModelSelectorSupplier.setInstanceForTesting(mTabModelSelector);
        doReturn(mTabCreatorManager).when(mTabModelSelector).getTabCreatorManager();
        doReturn(mIncognitoTabCreator).when(mTabCreatorManager).getTabCreator(true);
        doReturn(mRegularTabCreator).when(mTabCreatorManager).getTabCreator(false);

        IncognitoUtils.setEnabledForTesting(true);

        SigninMetricsUtilsJni.setInstanceForTesting(mSigninMetricsUtilsNativeMock);
        ProfileAttributesStorage.setInstanceForTesting(mProfileAttributesStorage);
        ProfileManagerJni.setInstanceForTesting(mProfileManagerNatives);
        ProfileResolverJni.setInstanceForTesting(mProfileResolverNatives);
        doReturn("Default").when(mProfile).getBaseName();
        SubscriptionEligibilityServiceFactory.setForTesting(mSubscriptionEligibilityService);
        AiSubscriptionTierNamesJni.setInstanceForTesting(mTierNamesJni);
        doReturn(true).when(mTierNamesJni).shouldShowDecoration(anyInt());

        mModelList = new ModelList();
        mMediator =
                new AccountMenuMediator(
                        mContext,
                        mProfile,
                        mWindowAndroid,
                        mModelList,
                        mSigninCoordinator,
                        mSigninLauncher,
                        mCustomTabLauncher,
                        mDismissCallback);
    }

    @After
    public void tearDown() {
        mMediator.destroy();
        SettingsNavigationFactory.setInstanceForTesting(null);
        IdentityServicesProvider.setInstanceForTests(null);
        SyncServiceFactory.setInstanceForTesting(null);
        ManagedBrowserUtilsJni.setInstanceForTesting(null);
        ProfileManagerJni.setInstanceForTesting(null);
    }

    @Test
    @DisableFeatures(SigninFeatures.ENABLE_ACTIVITYLESS_SIGNIN_ALL_ENTRY_POINT)
    public void testSignedOut_showsPromoCardAndSigninsOnClick() {
        assertEquals(4, mModelList.size());
        clickPromoSigninButton();

        verify(mDismissCallback).run();
        verify(mSigninLauncher)
                .createBottomSheetSigninIntentOrShowErrorLegacy(
                        eq(mContext),
                        eq(mProfile),
                        any(),
                        eq(SigninAccessPoint.ACCOUNT_MENU_SIGNED_OUT_STATE));
    }

    @Test
    @EnableFeatures(SigninFeatures.ENABLE_ACTIVITYLESS_SIGNIN_ALL_ENTRY_POINT)
    public void testSignedOut_activitylessSigninOnClick() {
        assertEquals(4, mModelList.size());
        clickPromoSigninButton();

        verify(mDismissCallback).run();
        verify(mSigninCoordinator).startSigninFlow(any());
    }

    @Test
    public void testSigninNotAllowed_omitsPromoCard() {
        doReturn(false).when(mSigninManager).isSigninAllowed();
        mMediator.updateMenuItems();

        assertEquals(3, mModelList.size());
        assertEquals(ItemType.MENU_ITEM, mModelList.get(0).type);
        assertEquals(
                R.string.menu_passwords_and_autofill,
                mModelList.get(0).model.get(MenuItemProperties.TITLE_ID));
    }

    @Test
    public void testAutofillItemClick_dismissesAndOpensAutofillSettings() {
        assertEquals(4, mModelList.size());
        PropertyModel model = mModelList.get(1).model;
        assertEquals(R.string.menu_passwords_and_autofill, model.get(MenuItemProperties.TITLE_ID));
        assertEquals(
                R.drawable.ic_password_manager_24dp, model.get(MenuItemProperties.START_ICON_ID));

        clickMenuItem(/* index= */ 1);

        verify(mDismissCallback).run();
        verify(mSettingsNavigation)
                .startSettings(mContext, SettingsFragment.AUTOFILL_AND_PASSWORDS);
    }

    @Test
    public void testAccountSettingsItemClick_dismissesAndOpensAccountSettings() {
        signInAndUpdateMenu();

        assertEquals(6, mModelList.size());
        PropertyModel model = mModelList.get(3).model;
        assertEquals(
                R.string.profile_menu_account_settings_button,
                model.get(MenuItemProperties.TITLE_ID));
        assertEquals(R.drawable.settings_cog, model.get(MenuItemProperties.START_ICON_ID));
        assertFalse(model.get(MenuItemProperties.SHOW_ICON_BADGE));

        clickMenuItem(/* index= */ 3);

        verify(mDismissCallback).run();
        verify(mSettingsNavigation).startSettings(mContext, SettingsFragment.MAIN);
    }

    @Test
    public void testOpenIncognitoItemClick_dismissesAndOpensNewIncognitoWindow() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        mMediator.updateMenuItems();

        doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getActivity();
        doReturn(mIncognitoProfile).when(mProfile).getOrCreatePrimaryOtrProfile();

        assertEquals(4, mModelList.size());
        assertEquals(ItemType.DIVIDER, mModelList.get(2).type);
        ListItem item = mModelList.get(3);
        assertEquals(
                R.string.menu_new_incognito_window, item.model.get(MenuItemProperties.TITLE_ID));
        assertEquals(
                R.drawable.ic_incognito_24dp, item.model.get(MenuItemProperties.START_ICON_ID));

        clickMenuItem(/* index= */ 3);

        verify(mDismissCallback).run();
        verify(mOrchestrator)
                .createNewWindow(
                        eq(mActivity),
                        eq(mIncognitoProfile),
                        isNull(),
                        isNull(),
                        eq(NewWindowAppSource.ACCOUNT_MENU));
    }

    @Test
    public void testOpenIncognitoItemClick_dismissesAndOpensNewIncognitoTab() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(false);
        mMediator.updateMenuItems();

        assertEquals(4, mModelList.size());
        ListItem item = mModelList.get(3);
        assertEquals(R.string.menu_new_incognito_tab, item.model.get(MenuItemProperties.TITLE_ID));

        clickMenuItem(/* index= */ 3);

        verify(mDismissCallback).run();
        verify(mIncognitoTabCreator).launchNtp(TabLaunchType.FROM_CHROME_UI);
    }

    @Test
    public void testOpenIncognitoDisabled_omitsIncognitoItemAndDivider() {
        IncognitoUtils.setEnabledForTesting(false);
        mMediator.updateMenuItems();

        assertEquals(2, mModelList.size());
        assertEquals(ItemType.PROMO_CARD, mModelList.get(0).type);
        assertEquals(ItemType.MENU_ITEM, mModelList.get(1).type);
        assertEquals(
                R.string.menu_passwords_and_autofill,
                mModelList.get(1).model.get(MenuItemProperties.TITLE_ID));
    }

    @Test
    public void testSignedIn_showsIdentityCard() {
        signInAndUpdateMenu();

        assertEquals(6, mModelList.size());
        ListItem item = mModelList.get(0);
        assertEquals(ItemType.IDENTITY_CARD, item.type);
        DisplayableProfileData profileData = item.model.get(IdentityCardProperties.PROFILE_DATA);
        assertNotNull(profileData);
        assertEquals(TestAccounts.ACCOUNT1.getFullName(), profileData.getFullName());
        assertEquals(TestAccounts.ACCOUNT1.getEmail(), profileData.getAccountEmail());
        assertFalse(item.model.get(IdentityCardProperties.SHOULD_DISPLAY_MANAGED_HEADER));
        assertNull(item.model.get(IdentityCardProperties.MANAGED_HEADER_CLICK_LISTENER));
    }

    @Test
    @EnableFeatures(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS)
    public void testSignedIn_managedProfile_showsManagedHeader() {
        doReturn(true).when(mManagedBrowserUtilsNatives).isProfileManaged(mProfile);
        signInAndUpdateMenu();

        assertEquals(5, mModelList.size());
        clickManagedHeaderButton();

        verify(mDismissCallback).run();
        verify(mRegularTabCreator)
                .launchUrl(UrlConstants.MANAGEMENT_URL, TabLaunchType.FROM_CHROME_UI);
    }

    @Test
    @EnableFeatures(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS)
    public void testSignedIn_managedAccount_showsManagedHeader() {
        doReturn(false).when(mManagedBrowserUtilsNatives).isProfileManaged(mProfile);
        setAccountManaged(TestAccounts.MANAGED_ACCOUNT, true);
        signInAndUpdateMenu(TestAccounts.MANAGED_ACCOUNT);

        assertEquals(5, mModelList.size());
        clickManagedHeaderButton();

        verify(mDismissCallback).run();
        verify(mRegularTabCreator)
                .launchUrl(UrlConstants.MANAGEMENT_URL, TabLaunchType.FROM_CHROME_UI);
    }

    @Test
    @EnableFeatures(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS)
    public void testSignedIn_managedAccountCallbackAfterAccountChange_ignoresStaleCallback() {
        doReturn(false).when(mManagedBrowserUtilsNatives).isProfileManaged(mProfile);
        signInAndUpdateMenu(TestAccounts.MANAGED_ACCOUNT);

        verify(mSigninManager)
                .isAccountManaged(eq(TestAccounts.MANAGED_ACCOUNT), mCallbackCaptor.capture());

        // Switch primary account before the first account's callback resolves.
        mAccountManagerTestRule.getIdentityManager().setPrimaryAccount(null);
        signInAndUpdateMenu(TestAccounts.ACCOUNT1);

        mCallbackCaptor.getValue().onResult(true);

        ListItem item = mModelList.get(0);
        assertEquals(ItemType.IDENTITY_CARD, item.type);
        assertFalse(item.model.get(IdentityCardProperties.SHOULD_DISPLAY_MANAGED_HEADER));
        assertNull(item.model.get(IdentityCardProperties.MANAGED_HEADER_CLICK_LISTENER));
    }

    @Test
    @EnableFeatures(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS)
    public void testSignedOut_setsSectionBoundaries() {
        mMediator.updateMenuItems();

        assertEquals(3, mModelList.size());
        assertEquals(ItemType.PROMO_CARD, mModelList.get(0).type);

        // First section: Autofill (single item when signed out, so both top and
        // bottom).
        assertTrue(mModelList.get(1).model.get(MenuItemProperties.IS_SECTION_TOP));
        assertTrue(mModelList.get(1).model.get(MenuItemProperties.IS_SECTION_BOTTOM));

        // Second section: Incognito (single item, so both top and bottom).
        assertTrue(mModelList.get(2).model.get(MenuItemProperties.IS_SECTION_TOP));
        assertTrue(mModelList.get(2).model.get(MenuItemProperties.IS_SECTION_BOTTOM));
    }

    @Test
    @EnableFeatures(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS)
    public void testSignedIn_setsSectionBoundaries() {
        signInAndUpdateMenu();

        assertEquals(5, mModelList.size());
        assertEquals(ItemType.IDENTITY_CARD, mModelList.get(0).type);

        // First section: Autofill (top), Manage account (middle), Account settings
        // (bottom).
        assertTrue(mModelList.get(1).model.get(MenuItemProperties.IS_SECTION_TOP));
        assertFalse(mModelList.get(1).model.get(MenuItemProperties.IS_SECTION_BOTTOM));
        assertFalse(mModelList.get(2).model.get(MenuItemProperties.IS_SECTION_TOP));
        assertFalse(mModelList.get(2).model.get(MenuItemProperties.IS_SECTION_BOTTOM));
        assertFalse(mModelList.get(3).model.get(MenuItemProperties.IS_SECTION_TOP));
        assertTrue(mModelList.get(3).model.get(MenuItemProperties.IS_SECTION_BOTTOM));

        // Second section: Incognito (single item, so both top and bottom).
        assertTrue(mModelList.get(4).model.get(MenuItemProperties.IS_SECTION_TOP));
        assertTrue(mModelList.get(4).model.get(MenuItemProperties.IS_SECTION_BOTTOM));
    }

    @Test
    public void testProfileDataUpdated_updatesIdentityCard() {
        signInAndUpdateMenu();

        ListItem item = mModelList.get(0);
        assertEquals(ItemType.IDENTITY_CARD, item.type);
        DisplayableProfileData initialProfileData =
                item.model.get(IdentityCardProperties.PROFILE_DATA);
        assertNotNull(initialProfileData);
        assertEquals(TestAccounts.ACCOUNT1.getFullName(), initialProfileData.getFullName());
        assertEquals(TestAccounts.ACCOUNT1.getEmail(), initialProfileData.getAccountEmail());

        // When profile data updates for another account, identity card is not updated.
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT2);
        mAccountManagerTestRule.updateAccount(TestAccounts.ACCOUNT2);
        DisplayableProfileData profileData = item.model.get(IdentityCardProperties.PROFILE_DATA);
        // TODO(crbug.com/485508396): Instead assert that the instance is unchanged once
        // adding an
        // account no longer regenerates DisplayableProfileData for other accounts.
        assertEquals(initialProfileData.getAccountId(), profileData.getAccountId());
        assertEquals(initialProfileData.getFullName(), profileData.getFullName());
        assertEquals(initialProfileData.getAccountEmail(), profileData.getAccountEmail());

        // When profile data updates for the primary account, identity card is updated.
        AccountInfo updatedAccount =
                new AccountInfo.Builder(TestAccounts.ACCOUNT1).fullName("Updated Name").build();
        mAccountManagerTestRule.updateAccount(updatedAccount);

        DisplayableProfileData updatedProfileData =
                item.model.get(IdentityCardProperties.PROFILE_DATA);
        assertNotNull(updatedProfileData);
        assertEquals("Updated Name", updatedProfileData.getFullName());
        assertEquals(TestAccounts.ACCOUNT1.getEmail(), updatedProfileData.getAccountEmail());
    }

    @Test
    public void testObserverRegistrationAndTeardown() {
        verify(mSigninManager).addSignInStateObserver(mMediator);

        mMediator.destroy();
        verify(mSigninManager).removeSignInStateObserver(mMediator);
    }

    @Test
    public void testSignInStateObservers_updateMenuItems() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mAccountManagerTestRule.getIdentityManager().setPrimaryAccount(TestAccounts.ACCOUNT1);
        mMediator.onSignedIn();
        // Identity card, autofill, account settings, manage Google account, divider and
        // incognito
        // items.
        assertEquals(6, mModelList.size());
        assertEquals(ItemType.IDENTITY_CARD, mModelList.get(0).type);

        mAccountManagerTestRule.getIdentityManager().setPrimaryAccount(null);
        mMediator.onSignedOut();
        assertEquals(4, mModelList.size());
        assertEquals(ItemType.PROMO_CARD, mModelList.get(0).type);

        doReturn(false).when(mSigninManager).isSigninAllowed();
        mMediator.onSignInAllowedChanged();
        assertEquals(3, mModelList.size());
        assertEquals(ItemType.MENU_ITEM, mModelList.get(0).type);
    }

    @Test
    public void testManageGoogleAccountItemClick_opensMyAccount() {
        signInAndUpdateMenu();

        assertEquals(6, mModelList.size());
        ListItem item = mModelList.get(2);
        assertEquals(
                R.string.manage_your_google_account, item.model.get(MenuItemProperties.TITLE_ID));

        clickMenuItem(/* index= */ 2);

        verify(mDismissCallback).run();
        verify(mSigninLauncher).openManageGoogleAccount(eq(mContext));
    }

    @Test
    public void testSignedOut_doesNotDisplayManageGoogleAccountItem() {
        // The FakeIdentityManager from `mAccountManagerTestRule` has no primary account
        // by default.
        mMediator.updateMenuItems();

        for (ListItem item : mModelList) {
            if (item.type == ItemType.MENU_ITEM) {
                assertNotEquals(
                        R.string.manage_your_google_account,
                        item.model.get(MenuItemProperties.TITLE_ID));
            }
        }
    }

    @Test
    public void testUpdateMenuItems_doesNotRecordShownMetrics() {
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder().expectNoRecords("Signin.AccountMenu.Event").build();

        mMediator.updateMenuItems();

        watcher.assertExpected();
        verify(mSigninMetricsUtilsNativeMock, never()).logSigninOffered(anyInt(), anyInt());
    }

    @Test
    public void testRecordMenuShown_signedOut() {
        HistogramWatcher watcher = expectEvent(Event.SHOWN_SIGNED_OUT);

        mMediator.recordShownMetrics();

        watcher.assertExpected();
        verify(mSigninMetricsUtilsNativeMock)
                .logSigninOffered(
                        SigninPromoAction.NO_SIGNIN_PROMO,
                        SigninAccessPoint.ACCOUNT_MENU_SIGNED_OUT_STATE);
    }

    @Test
    public void testRecordMenuShown_signinNotAllowed() {
        doReturn(false).when(mSigninManager).isSigninAllowed();
        HistogramWatcher watcher = expectEvent(Event.SHOWN_SIGNED_OUT_SIGNIN_DISABLED);

        mMediator.recordShownMetrics();

        watcher.assertExpected();
        // Sign-in was not offered, since no promo card is shown.
        verify(mSigninMetricsUtilsNativeMock, never()).logSigninOffered(anyInt(), anyInt());
    }

    @Test
    public void testRecordMenuShown_signedIn() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mAccountManagerTestRule.getIdentityManager().setPrimaryAccount(TestAccounts.ACCOUNT1);
        HistogramWatcher watcher = expectEvent(Event.SHOWN_SIGNED_IN);

        mMediator.recordShownMetrics();

        watcher.assertExpected();
        verify(mSigninMetricsUtilsNativeMock, never()).logSigninOffered(anyInt(), anyInt());
    }

    @Test
    public void testRecordMenuShown_signedInWithError() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mAccountManagerTestRule.getIdentityManager().setPrimaryAccount(TestAccounts.ACCOUNT1);
        doReturn(UserActionableError.NEEDS_TRUSTED_VAULT_KEY_FOR_EVERYTHING)
                .when(mSyncService)
                .getUserActionableError();
        HistogramWatcher watcher = expectEvent(Event.SHOWN_SIGNED_IN_WITH_ERROR);

        mMediator.recordShownMetrics();

        watcher.assertExpected();
    }

    @Test
    public void testRecordEvent_signinPromo() {
        HistogramWatcher watcher = expectEvent(Event.SIGNIN_PROMO_CLICKED);

        clickPromoSigninButton();

        watcher.assertExpected();
    }

    @Test
    public void testRecordEvent_passwordsAndAutofill() {
        HistogramWatcher watcher = expectEvent(Event.PASSWORDS_AND_AUTOFILL_CLICKED);

        clickMenuItem(/* index= */ 1);

        watcher.assertExpected();
    }

    @Test
    public void testRecordEvent_newIncognitoWindow() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        mMediator.updateMenuItems();
        doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getActivity();
        HistogramWatcher watcher = expectEvent(Event.NEW_INCOGNITO_WINDOW_CLICKED);

        clickMenuItem(/* index= */ 3);

        watcher.assertExpected();
    }

    @Test
    public void testRecordEvent_newIncognitoTab() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(false);
        mMediator.updateMenuItems();
        HistogramWatcher watcher = expectEvent(Event.NEW_INCOGNITO_TAB_CLICKED);

        clickMenuItem(/* index= */ 3);

        watcher.assertExpected();
    }

    @Test
    public void testRecordEvent_manageGoogleAccount() {
        signInAndUpdateMenu();
        HistogramWatcher watcher = expectEvent(Event.MANAGE_GOOGLE_ACCOUNT_CLICKED);

        clickMenuItem(/* index= */ 2);

        watcher.assertExpected();
    }

    @Test
    public void testRecordEvent_accountSettings() {
        signInAndUpdateMenu();
        HistogramWatcher watcher = expectEvent(Event.ACCOUNT_SETTINGS_CLICKED);

        clickMenuItem(/* index= */ 3);

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS)
    public void testRecordEvent_managedHeader() {
        doReturn(true).when(mManagedBrowserUtilsNatives).isProfileManaged(mProfile);
        signInAndUpdateMenu();
        HistogramWatcher watcher = expectEvent(Event.MANAGED_HEADER_CLICKED);

        clickManagedHeaderButton();

        watcher.assertExpected();
    }

    @Test
    public void testSignedIn_aiTierRingDisabled_identityCardWithoutRing() {
        doReturn(AI_SUBSCRIPTION_TIER)
                .when(mSubscriptionEligibilityService)
                .getAiSubscriptionTier();
        signInAndUpdateMenu();

        PropertyModel model = getIdentityCardModel();
        assertFalse(model.get(IdentityCardProperties.PROFILE_DATA).hasAiTierRing());
        assertEquals(0, model.get(IdentityCardProperties.AI_TIER_RING_PADDING));
        verify(mSubscriptionEligibilityService, never()).getAiSubscriptionTier();
    }

    @Test
    @EnableFeatures(SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING)
    @DisableFeatures(SigninFeatures.AI_SUBSCRIPTION_AVATAR_RING_FOLLOWUP)
    public void testSignedIn_aiTierRingFollowupDisabled_identityCardWithoutRing() {
        doReturn(AI_SUBSCRIPTION_TIER)
                .when(mSubscriptionEligibilityService)
                .getAiSubscriptionTier();
        signInAndUpdateMenu();

        PropertyModel model = getIdentityCardModel();
        assertFalse(model.get(IdentityCardProperties.PROFILE_DATA).hasAiTierRing());
        assertEquals(0, model.get(IdentityCardProperties.AI_TIER_RING_PADDING));
    }

    @Test
    @EnableFeatures({
        SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING,
        SigninFeatures.AI_SUBSCRIPTION_AVATAR_RING_FOLLOWUP
    })
    public void testSignedIn_aiTierRingEnabled_identityCardWithRing() {
        doReturn(AI_SUBSCRIPTION_TIER)
                .when(mSubscriptionEligibilityService)
                .getAiSubscriptionTier();
        signInAndUpdateMenu();

        PropertyModel model = getIdentityCardModel();
        assertTrue(model.get(IdentityCardProperties.PROFILE_DATA).hasAiTierRing());
        assertTrue(model.get(IdentityCardProperties.AI_TIER_RING_PADDING) > 0);
    }

    @Test
    @EnableFeatures({
        SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING,
        SigninFeatures.AI_SUBSCRIPTION_AVATAR_RING_FOLLOWUP,
        SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS
    })
    public void testSignedIn_aiTierRingEnabledWithRefinements_identityCardWithRing() {
        doReturn(AI_SUBSCRIPTION_TIER)
                .when(mSubscriptionEligibilityService)
                .getAiSubscriptionTier();
        signInAndUpdateMenu();

        PropertyModel model = getIdentityCardModel();
        assertTrue(model.get(IdentityCardProperties.PROFILE_DATA).hasAiTierRing());
        assertTrue(model.get(IdentityCardProperties.AI_TIER_RING_PADDING) > 0);
    }

    @Test
    @EnableFeatures({
        SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING,
        SigninFeatures.AI_SUBSCRIPTION_AVATAR_RING_FOLLOWUP
    })
    public void testSignedIn_aiTierRingEnabledWithoutTier_identityCardWithoutRing() {
        signInAndUpdateMenu();

        PropertyModel model = getIdentityCardModel();
        assertFalse(model.get(IdentityCardProperties.PROFILE_DATA).hasAiTierRing());
        // The card still makes room for the ring, so that the avatar doesn't move.
        assertTrue(model.get(IdentityCardProperties.AI_TIER_RING_PADDING) > 0);
    }

    @Test
    @EnableFeatures({
        SigninFeatures.ENABLE_AI_SUBSCRIPTION_AVATAR_RING,
        SigninFeatures.AI_SUBSCRIPTION_AVATAR_RING_FOLLOWUP
    })
    public void testSignedIn_aiTierRingEnabledWithIdentityError_hidesRing() {
        doReturn(AI_SUBSCRIPTION_TIER)
                .when(mSubscriptionEligibilityService)
                .getAiSubscriptionTier();
        signInAndUpdateMenu();
        assertTrue(getIdentityCardModel().get(IdentityCardProperties.PROFILE_DATA).hasAiTierRing());

        doReturn(UserActionableError.NEEDS_PASSPHRASE).when(mSyncService).getUserActionableError();
        // Notifies all the listeners, like the SyncService: the mediator and the ProfileDataCache.
        verify(mSyncService, atLeastOnce())
                .addSyncStateChangedListener(mSyncStateChangedListenerCaptor.capture());
        for (SyncStateChangedListener listener : mSyncStateChangedListenerCaptor.getAllValues()) {
            listener.syncStateChanged();
        }

        PropertyModel model = getIdentityCardModel();
        DisplayableProfileData profileData = model.get(IdentityCardProperties.PROFILE_DATA);
        assertFalse(profileData.hasAiTierRing());
        assertEquals("", profileData.getAiTierPillName());
    }

    @Test
    public void testSyncError_flagDisabled_showsIconBadgeWithoutErrorCard() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mAccountManagerTestRule.getIdentityManager().setPrimaryAccount(TestAccounts.ACCOUNT1);
        doReturn(UserActionableError.NEEDS_PASSPHRASE).when(mSyncService).getUserActionableError();

        mMediator.syncStateChanged();

        assertEquals(6, mModelList.size());
        for (ListItem item : mModelList) {
            assertNotEquals(ItemType.ERROR_CARD, item.type);
        }

        ListItem accountSettingsItem = mModelList.get(3);
        assertEquals(ItemType.MENU_ITEM, accountSettingsItem.type);
        assertEquals(
                R.string.profile_menu_account_settings_button,
                accountSettingsItem.model.get(MenuItemProperties.TITLE_ID));
        assertTrue(accountSettingsItem.model.get(MenuItemProperties.SHOW_ICON_BADGE));
    }

    @Test
    @EnableFeatures(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_ERROR_CARD)
    public void testSyncError_flagEnabled_showsErrorCardWithoutIconBadge() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mAccountManagerTestRule.getIdentityManager().setPrimaryAccount(TestAccounts.ACCOUNT1);
        doReturn(UserActionableError.NEEDS_PASSPHRASE).when(mSyncService).getUserActionableError();

        mMediator.syncStateChanged();

        assertEquals(7, mModelList.size());
        ListItem errorCardItem = mModelList.get(1);
        assertEquals(ItemType.ERROR_CARD, errorCardItem.type);
        assertEquals(
                UserActionableError.NEEDS_PASSPHRASE,
                errorCardItem.model.get(ErrorCardProperties.TYPE));

        ListItem accountSettingsItem = mModelList.get(4);
        assertEquals(ItemType.MENU_ITEM, accountSettingsItem.type);
        assertEquals(
                R.string.profile_menu_account_settings_button,
                accountSettingsItem.model.get(MenuItemProperties.TITLE_ID));
        assertFalse(accountSettingsItem.model.get(MenuItemProperties.SHOW_ICON_BADGE));
    }

    @Test
    @EnableFeatures(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_ERROR_CARD)
    public void testNoSyncError_flagEnabled_omitsErrorCardAndIconBadge() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mAccountManagerTestRule.getIdentityManager().setPrimaryAccount(TestAccounts.ACCOUNT1);
        doReturn(UserActionableError.NONE).when(mSyncService).getUserActionableError();

        mMediator.syncStateChanged();

        assertEquals(6, mModelList.size());
        for (ListItem item : mModelList) {
            assertNotEquals(ItemType.ERROR_CARD, item.type);
        }

        ListItem accountSettingsItem = mModelList.get(3);
        assertEquals(ItemType.MENU_ITEM, accountSettingsItem.type);
        assertEquals(
                R.string.profile_menu_account_settings_button,
                accountSettingsItem.model.get(MenuItemProperties.TITLE_ID));
        assertFalse(accountSettingsItem.model.get(MenuItemProperties.SHOW_ICON_BADGE));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testAddProfileItem_flagEnabled_createsProfileAndOpensWindowOnClick() {
        // TODO(crbug.com/565217896): Use TestProfiles instead of mocking ProfileManager natives
        // once they exist.
        doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getActivity();

        int addProfileIndex = findMenuItemIndex(R.string.account_menu_add_chrome_profile);
        clickMenuItem(addProfileIndex);

        verify(mDismissCallback).run();
        verify(mProfileManagerNatives)
                .createMultiProfileAsync(eq(FIRST_PROFILE_NAME), mProfileCallbackCaptor.capture());
        mProfileCallbackCaptor.getValue().onResult(mNewProfile);
        verify(mOrchestrator)
                .createNewWindow(
                        eq(mActivity),
                        eq(mNewProfile),
                        isNull(),
                        isNull(),
                        eq(NewWindowAppSource.ACCOUNT_MENU));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testAddProfileItem_creationFails_doesNotOpenWindow() {
        doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getActivity();

        int addProfileIndex = findMenuItemIndex(R.string.account_menu_add_chrome_profile);
        clickMenuItem(addProfileIndex);

        verify(mDismissCallback).run();
        verify(mProfileManagerNatives)
                .createMultiProfileAsync(eq(FIRST_PROFILE_NAME), mProfileCallbackCaptor.capture());
        mProfileCallbackCaptor.getValue().onResult(null);
        verify(mOrchestrator, never()).createNewWindow(any(), any(), any(), any(), anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testAddProfileItem_nullActivity_doesNotOpenWindow() {
        doReturn(new WeakReference<Activity>(null)).when(mWindowAndroid).getActivity();

        int addProfileIndex = findMenuItemIndex(R.string.account_menu_add_chrome_profile);
        clickMenuItem(addProfileIndex);

        verify(mDismissCallback).run();
        verify(mProfileManagerNatives)
                .createMultiProfileAsync(eq(FIRST_PROFILE_NAME), mProfileCallbackCaptor.capture());
        mProfileCallbackCaptor.getValue().onResult(mNewProfile);
        verify(mOrchestrator, never()).createNewWindow(any(), any(), any(), any(), anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    public void testAddProfileItem_destroyedBeforeCreationCompletes_doesNotOpenWindow() {
        doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getActivity();

        int addProfileIndex = findMenuItemIndex(R.string.account_menu_add_chrome_profile);
        clickMenuItem(addProfileIndex);

        verify(mDismissCallback).run();
        verify(mProfileManagerNatives)
                .createMultiProfileAsync(eq(FIRST_PROFILE_NAME), mProfileCallbackCaptor.capture());
        mMediator.destroy();
        mProfileCallbackCaptor.getValue().onResult(mNewProfile);
        verify(mOrchestrator, never()).createNewWindow(any(), any(), any(), any(), anyInt());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_MULTIPROFILE,
        SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS
    })
    public void testSingleProfileDoesNotShowBrowseAs() {
        // Creates the "Default" profile only.
        mProfileAttributesStorage.setPrimaryAccountIds(List.of(TestAccounts.ACCOUNT1.getId()));
        mMediator.updateMenuItems();

        for (ListItem item : mModelList) {
            assertNotEquals(ItemType.SECTION_HEADER, item.type);
            assertNotEquals(ItemType.PROFILE_ROW, item.type);
        }
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_MULTIPROFILE,
        SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS
    })
    public void testMultiprofile_supervisedAccount_hidesOtherProfilesAndAddProfile() {
        // Creates the "Default" and "Profile 1" profiles.
        mProfileAttributesStorage.setPrimaryAccountIds(
                List.of(TestAccounts.CHILD_ACCOUNT.getId(), TestAccounts.ACCOUNT2.getId()));
        signInAndUpdateMenu(TestAccounts.CHILD_ACCOUNT);

        assertMultiprofileItemsHidden();
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_MULTIPROFILE,
        SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS
    })
    public void testMultiprofile_unknownSupervisionAccount_hidesOtherProfilesAndAddProfile() {
        AccountInfo unknownSupervisionAccount =
                new AccountInfo.Builder(TestAccounts.ACCOUNT1)
                        .accountCapabilities(new AccountCapabilitiesBuilder().build())
                        .build();
        // Creates the "Default" and "Profile 1" profiles.
        mProfileAttributesStorage.setPrimaryAccountIds(
                List.of(unknownSupervisionAccount.getId(), TestAccounts.ACCOUNT2.getId()));
        signInAndUpdateMenu(unknownSupervisionAccount);

        assertMultiprofileItemsHidden();
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_MULTIPROFILE,
        SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS
    })
    public void testMultiprofile_nonSupervisedAccount_showsOtherProfilesAndAddProfile() {
        AccountInfo nonSupervisedAccount =
                new AccountInfo.Builder(TestAccounts.ACCOUNT1)
                        .accountCapabilities(
                                new AccountCapabilitiesBuilder()
                                        .setIsSubjectToParentalControls(false)
                                        .build())
                        .build();
        // Creates the "Default" and "Profile 1" profiles.
        mProfileAttributesStorage.setPrimaryAccountIds(
                List.of(nonSupervisedAccount.getId(), TestAccounts.ACCOUNT2.getId()));
        signInAndUpdateMenu(nonSupervisedAccount);

        ListItem headerItem = mModelList.get(mModelList.size() - 3);
        assertEquals(ItemType.SECTION_HEADER, headerItem.type);
        ListItem profileRow = mModelList.get(mModelList.size() - 2);
        assertEquals(ItemType.PROFILE_ROW, profileRow.type);
        assertEquals(PROFILE_1, profileRow.model.get(ProfileRowProperties.NAME));
        assertEquals(
                mModelList.size() - 1, findMenuItemIndex(R.string.account_menu_add_chrome_profile));
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_MULTIPROFILE,
        SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS
    })
    public void testBrowseAs_showsOtherProfiles() {
        // TODO(crbug.com/589721784): Add a render test for the profile rows once the account menu
        // render tests land.
        // TODO(crbug.com/565217896): Use TestProfiles instead of FakeProfileAttributesStorage
        // once they exist.

        // Creates the "Default", "Profile 1" and "Profile 2" profiles.
        mProfileAttributesStorage.setPrimaryAccountIds(
                List.of(
                        TestAccounts.ACCOUNT1.getId(),
                        TestAccounts.ACCOUNT2.getId(),
                        TestAccounts.MANAGED_ACCOUNT.getId()));
        mMediator.updateMenuItems();

        ListItem headerItem = mModelList.get(mModelList.size() - 4);
        assertEquals(ItemType.SECTION_HEADER, headerItem.type);
        assertEquals(
                mContext.getString(R.string.profile_menu_profiles_list_title),
                headerItem.model.get(SectionHeaderProperties.TITLE));

        ListItem firstRow = mModelList.get(mModelList.size() - 3);
        assertEquals(ItemType.PROFILE_ROW, firstRow.type);
        assertEquals(PROFILE_1, firstRow.model.get(ProfileRowProperties.NAME));
        assertTrue(firstRow.model.get(ProfileRowProperties.IS_SECTION_TOP));
        assertFalse(firstRow.model.get(ProfileRowProperties.IS_SECTION_BOTTOM));

        ListItem secondRow = mModelList.get(mModelList.size() - 2);
        assertEquals(ItemType.PROFILE_ROW, secondRow.type);
        assertEquals(PROFILE_2, secondRow.model.get(ProfileRowProperties.NAME));
        assertFalse(secondRow.model.get(ProfileRowProperties.IS_SECTION_TOP));
        assertTrue(secondRow.model.get(ProfileRowProperties.IS_SECTION_BOTTOM));
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_MULTIPROFILE,
        SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS
    })
    public void testBrowseAs_updatesProfileAvatarOnChange() {
        // Creates the "Default" and "Profile 1" profiles.
        mProfileAttributesStorage.setPrimaryAccountIds(
                List.of(TestAccounts.ACCOUNT1.getId(), TestAccounts.ACCOUNT2.getId()));
        mMediator.updateMenuItems();

        ListItem profileRow = mModelList.get(mModelList.size() - 2);
        assertEquals(PROFILE_1, profileRow.model.get(ProfileRowProperties.NAME));
        assertNull(profileRow.model.get(ProfileRowProperties.AVATAR));

        Bitmap avatar = Bitmap.createBitmap(64, 64, Bitmap.Config.ARGB_8888);
        mProfileAttributesStorage.setAvatar(PROFILE_1, avatar);

        profileRow = mModelList.get(mModelList.size() - 2);
        assertEquals(PROFILE_1, profileRow.model.get(ProfileRowProperties.NAME));
        assertNotNull(profileRow.model.get(ProfileRowProperties.AVATAR));
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_MULTIPROFILE,
        SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS
    })
    public void testBrowseAs_clickProfileRow_focusesExistingOrOpensNewWindow() {
        doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getActivity();
        // Creates the "Default" and "Profile 1" profiles.
        mProfileAttributesStorage.setPrimaryAccountIds(
                List.of(TestAccounts.ACCOUNT1.getId(), TestAccounts.ACCOUNT2.getId()));
        mMediator.updateMenuItems();

        ListItem profileRow = mModelList.get(mModelList.size() - 2);
        profileRow.model.get(ProfileRowProperties.CLICK_LISTENER).onClick(null);

        verify(mDismissCallback).run();
        verify(mProfileResolverNatives)
                .resolveProfileFromBytes(any(), mProfileCallbackCaptor.capture());
        mProfileCallbackCaptor.getValue().onResult(mProfile2);
        verify(mOrchestrator)
                .focusExistingWindowOrCreateNewForProfile(
                        eq(mActivity), eq(mProfile2), eq(NewWindowAppSource.ACCOUNT_MENU));
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_MULTIPROFILE,
        SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS
    })
    public void testBrowseAs_clickProfileRow_unresolvedProfile_doesNotOpenWindow() {
        doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getActivity();
        // Creates the "Default" and "Profile 1" profiles.
        mProfileAttributesStorage.setPrimaryAccountIds(
                List.of(TestAccounts.ACCOUNT1.getId(), TestAccounts.ACCOUNT2.getId()));
        mMediator.updateMenuItems();

        ListItem profileRow = mModelList.get(mModelList.size() - 2);
        profileRow.model.get(ProfileRowProperties.CLICK_LISTENER).onClick(null);

        verify(mProfileResolverNatives)
                .resolveProfileFromBytes(any(), mProfileCallbackCaptor.capture());
        mProfileCallbackCaptor.getValue().onResult(null);
        verify(mOrchestrator, never())
                .focusExistingWindowOrCreateNewForProfile(any(), any(), anyInt());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_MULTIPROFILE,
        SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS
    })
    public void testBrowseAs_clickProfileRow_nullActivity_doesNotOpenWindow() {
        doReturn(new WeakReference<Activity>(null)).when(mWindowAndroid).getActivity();
        // Creates the "Default" and "Profile 1" profiles.
        mProfileAttributesStorage.setPrimaryAccountIds(
                List.of(TestAccounts.ACCOUNT1.getId(), TestAccounts.ACCOUNT2.getId()));
        mMediator.updateMenuItems();

        ListItem profileRow = mModelList.get(mModelList.size() - 2);
        profileRow.model.get(ProfileRowProperties.CLICK_LISTENER).onClick(null);

        verify(mProfileResolverNatives)
                .resolveProfileFromBytes(any(), mProfileCallbackCaptor.capture());
        mProfileCallbackCaptor.getValue().onResult(mProfile2);
        verify(mOrchestrator, never())
                .focusExistingWindowOrCreateNewForProfile(any(), any(), anyInt());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_MULTIPROFILE,
        SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_REFINEMENTS
    })
    public void testBrowseAs_clickProfileRow_destroyedBeforeResolution_doesNotOpenWindow() {
        doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getActivity();
        // Creates the "Default" and "Profile 1" profiles.
        mProfileAttributesStorage.setPrimaryAccountIds(
                List.of(TestAccounts.ACCOUNT1.getId(), TestAccounts.ACCOUNT2.getId()));
        mMediator.updateMenuItems();

        ListItem profileRow = mModelList.get(mModelList.size() - 2);
        profileRow.model.get(ProfileRowProperties.CLICK_LISTENER).onClick(null);

        verify(mProfileResolverNatives)
                .resolveProfileFromBytes(any(), mProfileCallbackCaptor.capture());
        mMediator.destroy();
        mProfileCallbackCaptor.getValue().onResult(mProfile2);
        verify(mOrchestrator, never())
                .focusExistingWindowOrCreateNewForProfile(any(), any(), anyInt());
    }

    @Test
    @EnableFeatures(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_ERROR_CARD)
    public void testErrorCardClick_signInNeedsUpdate() {
        signInWithSyncError(UserActionableError.SIGN_IN_NEEDS_UPDATE);

        clickErrorCardButton();

        verify(mDismissCallback).run();
        verify(mFakeAccountManagerFacade)
                .updateCredentials(TestAccounts.ACCOUNT1.getId(), mActivity, null);
    }

    @Test
    @EnableFeatures(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_ERROR_CARD)
    public void testErrorCardClick_needsClientUpgrade() {
        signInWithSyncError(UserActionableError.NEEDS_CLIENT_UPGRADE);

        clickErrorCardButton();

        verify(mDismissCallback).run();
        verify(mContext).startActivity(mIntentCaptor.capture(), any());
        Intent startedIntent = mIntentCaptor.getValue();
        assertEquals(Intent.ACTION_VIEW, startedIntent.getAction());
        assertEquals(
                Uri.parse("market://details?id=" + mContext.getPackageName()),
                startedIntent.getData());
        assertEquals(Intent.FLAG_ACTIVITY_NEW_TASK, startedIntent.getFlags());
    }

    @Test
    @EnableFeatures(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_ERROR_CARD)
    public void testErrorCardClick_needsTrustedVaultKeyForEverything() {
        verifyTrustedVaultKeyRetrievalErrorCardClick(
                UserActionableError.NEEDS_TRUSTED_VAULT_KEY_FOR_EVERYTHING);
    }

    @Test
    @EnableFeatures(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_ERROR_CARD)
    public void testErrorCardClick_needsTrustedVaultKeyForPasswords() {
        verifyTrustedVaultKeyRetrievalErrorCardClick(
                UserActionableError.NEEDS_TRUSTED_VAULT_KEY_FOR_PASSWORDS);
    }

    @Test
    @EnableFeatures(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_ERROR_CARD)
    public void testErrorCardClick_trustedVaultRecoverabilityDegradedForEverything() {
        verifyTrustedVaultRecoverabilityDegradedErrorCardClick(
                UserActionableError.TRUSTED_VAULT_RECOVERABILITY_DEGRADED_FOR_EVERYTHING);
    }

    @Test
    @EnableFeatures(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_ERROR_CARD)
    public void testErrorCardClick_trustedVaultRecoverabilityDegradedForPasswords() {
        verifyTrustedVaultRecoverabilityDegradedErrorCardClick(
                UserActionableError.TRUSTED_VAULT_RECOVERABILITY_DEGRADED_FOR_PASSWORDS);
    }

    @Test
    @EnableFeatures(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_ERROR_CARD)
    public void testErrorCardClick_needsUpmBackendUpgrade() {
        signInWithSyncError(UserActionableError.NEEDS_UPM_BACKEND_UPGRADE);

        clickErrorCardButton();

        verify(mDismissCallback).run();
        verify(mContext).startActivity(mIntentCaptor.capture());
        Intent startedIntent = mIntentCaptor.getValue();
        assertEquals(Intent.ACTION_VIEW, startedIntent.getAction());
        assertEquals("com.android.vending", startedIntent.getPackage());
        assertEquals(
                Uri.parse("market://details?id=com.google.android.gms&referrer=chrome_upm"),
                startedIntent.getData());
        assertEquals(mContext.getPackageName(), startedIntent.getStringExtra("callerId"));
        assertEquals(Intent.FLAG_ACTIVITY_NEW_TASK, startedIntent.getFlags());
    }

    @Test
    @EnableFeatures(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_ERROR_CARD)
    public void testErrorCardClick_bookmarksLimitExceeded() {
        signInWithSyncError(UserActionableError.BOOKMARKS_LIMIT_EXCEEDED);

        clickErrorCardButton();

        verify(mDismissCallback).run();
        verify(mSyncService)
                .acknowledgeBookmarksLimitExceededError(
                        BookmarksLimitExceededHelpClickedSource.ACCOUNT_MENU);
        verify(mCustomTabLauncher)
                .openUrlInCct(
                        mActivity, SyncSettingsUtils.BOOKMARKS_LIMIT_EXCEEDED_HELP_CENTER_URL);
    }

    @Test
    @EnableFeatures(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_ERROR_CARD)
    public void testErrorCardClick_deviceManagementError() throws Exception {
        PendingIntent pendingIntent =
                PendingIntent.getActivity(
                        ApplicationProvider.getApplicationContext(),
                        0,
                        new Intent(),
                        PendingIntent.FLAG_IMMUTABLE);
        doReturn(
                        GoogleServiceAuthError.fromDeviceManagementError(
                                new DeviceManagementErrorDetails(pendingIntent)))
                .when(mSyncService)
                .getAuthError();
        doNothing()
                .when(mContext)
                .startIntentSender(any(), any(), anyInt(), anyInt(), anyInt(), any());
        signInWithSyncError(UserActionableError.DEVICE_MANAGEMENT_ERROR);

        clickErrorCardButton();

        verify(mDismissCallback).run();
        verify(mContext)
                .startIntentSender(
                        eq(pendingIntent.getIntentSender()),
                        isNull(),
                        eq(Intent.FLAG_ACTIVITY_NEW_TASK),
                        eq(Intent.FLAG_ACTIVITY_NEW_TASK),
                        eq(0),
                        any());
    }

    @Test
    @EnableFeatures(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_ERROR_CARD)
    public void testErrorCardClick_nullActivity_dismissesWithoutHandlingError() {
        signInWithSyncError(UserActionableError.SIGN_IN_NEEDS_UPDATE, /* activity= */ null);

        clickErrorCardButton();

        verify(mDismissCallback).run();
        verify(mFakeAccountManagerFacade, never()).updateCredentials(any(), any(), any());
    }

    @Test
    @EnableFeatures(SigninFeatures.SIGNIN_BUTTON_PROFILE_MENU_ERROR_CARD)
    public void testErrorCardClicked_needsPassphrase_showsPassphraseDialog() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        mAccountManagerTestRule.getIdentityManager().setPrimaryAccount(TestAccounts.ACCOUNT1);
        doReturn(UserActionableError.NEEDS_PASSPHRASE).when(mSyncService).getUserActionableError();
        doReturn(TestAccounts.ACCOUNT1).when(mSyncService).getAccountInfo();
        doReturn(true).when(mSyncService).isEngineInitialized();
        doReturn(true).when(mSyncService).isPassphraseRequiredForPreferredDataTypes();
        doReturn(new WeakReference<>(mActivity)).when(mWindowAndroid).getActivity();
        FakeModalDialogManager modalDialogManager = new FakeModalDialogManager(ModalDialogType.APP);
        doReturn(modalDialogManager).when(mWindowAndroid).getModalDialogManager();

        mMediator.syncStateChanged();

        ListItem errorCardItem = mModelList.get(1);
        assertEquals(ItemType.ERROR_CARD, errorCardItem.type);
        Runnable clickAction = errorCardItem.model.get(ErrorCardProperties.BUTTON_CLICK_ACTION);
        assertNotNull(clickAction);

        clickAction.run();

        verify(mDismissCallback).run();
        PropertyModel dialogModel = modalDialogManager.getShownDialogModel();
        assertNotNull(dialogModel);
        assertEquals(
                mActivity.getString(R.string.sync_enter_passphrase_title),
                dialogModel.get(ModalDialogProperties.TITLE));
    }

    private PropertyModel getIdentityCardModel() {
        ListItem item = mModelList.get(0);
        assertEquals(ItemType.IDENTITY_CARD, item.type);
        return item.model;
    }

    private void signInAndUpdateMenu() {
        signInAndUpdateMenu(TestAccounts.ACCOUNT1);
    }

    private void signInAndUpdateMenu(AccountInfo account) {
        mAccountManagerTestRule.addAccount(account);
        mAccountManagerTestRule.getIdentityManager().setPrimaryAccount(account);
        mMediator.updateMenuItems();
    }

    private void clickPromoSigninButton() {
        ListItem item = mModelList.get(0);
        assertEquals(ItemType.PROMO_CARD, item.type);
        OnClickListener onSigninClick =
                item.model.get(PromoCardProperties.ON_SIGNIN_CLICK_LISTENER);
        assertNotNull(onSigninClick);
        onSigninClick.onClick(null);
    }

    private void clickManagedHeaderButton() {
        ListItem item = mModelList.get(0);
        assertEquals(ItemType.IDENTITY_CARD, item.type);
        assertTrue(item.model.get(IdentityCardProperties.SHOULD_DISPLAY_MANAGED_HEADER));
        OnClickListener clickListener =
                item.model.get(IdentityCardProperties.MANAGED_HEADER_CLICK_LISTENER);
        assertNotNull(clickListener);
        clickListener.onClick(null);
    }

    private void clickMenuItem(int index) {
        ListItem item = mModelList.get(index);
        assertEquals(ItemType.MENU_ITEM, item.type);
        OnClickListener clickListener = item.model.get(MenuItemProperties.CLICK_LISTENER);
        assertNotNull(clickListener);
        clickListener.onClick(null);
    }

    /** Returns the index of the menu item with the given title, failing if there isn't one. */
    private int findMenuItemIndex(@StringRes int titleId) {
        for (int i = 0; i < mModelList.size(); i++) {
            ListItem item = mModelList.get(i);
            if (item.type == ItemType.MENU_ITEM
                    && item.model.get(MenuItemProperties.TITLE_ID) == titleId) {
                return i;
            }
        }
        throw new AssertionError("No menu item with title " + titleId);
    }

    private void signInWithSyncError(@UserActionableError int error) {
        signInWithSyncError(error, mActivity);
    }

    private void signInWithSyncError(@UserActionableError int error, @Nullable Activity activity) {
        doReturn(new WeakReference<>(activity)).when(mWindowAndroid).getActivity();
        doReturn(error).when(mSyncService).getUserActionableError();
        signInAndUpdateMenu();
    }

    private void clickErrorCardButton() {
        ListItem item = mModelList.get(1);
        assertEquals(ItemType.ERROR_CARD, item.type);
        Runnable clickAction = item.model.get(ErrorCardProperties.BUTTON_CLICK_ACTION);
        assertNotNull(clickAction);
        clickAction.run();
    }

    private void verifyTrustedVaultKeyRetrievalErrorCardClick(@UserActionableError int error) {
        PendingIntent pendingIntent =
                PendingIntent.getActivity(
                        ApplicationProvider.getApplicationContext(),
                        0,
                        new Intent(),
                        PendingIntent.FLAG_IMMUTABLE);
        doReturn(Promise.fulfilled(pendingIntent))
                .when(mTrustedVaultBackend)
                .createKeyRetrievalIntent(TestAccounts.ACCOUNT1);
        signInWithSyncError(error);

        clickErrorCardButton();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mDismissCallback).run();
        verify(mTrustedVaultBackend).createKeyRetrievalIntent(TestAccounts.ACCOUNT1);
    }

    private void verifyTrustedVaultRecoverabilityDegradedErrorCardClick(
            @UserActionableError int error) {
        PendingIntent pendingIntent =
                PendingIntent.getActivity(
                        ApplicationProvider.getApplicationContext(),
                        0,
                        new Intent(),
                        PendingIntent.FLAG_IMMUTABLE);
        doReturn(Promise.fulfilled(pendingIntent))
                .when(mTrustedVaultBackend)
                .createRecoverabilityDegradedIntent(TestAccounts.ACCOUNT1);
        signInWithSyncError(error);

        clickErrorCardButton();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mDismissCallback).run();
        verify(mTrustedVaultBackend).createRecoverabilityDegradedIntent(TestAccounts.ACCOUNT1);
    }

    private void assertMultiprofileItemsHidden() {
        for (ListItem item : mModelList) {
            assertNotEquals(ItemType.SECTION_HEADER, item.type);
            assertNotEquals(ItemType.PROFILE_ROW, item.type);
            if (item.type == ItemType.MENU_ITEM) {
                assertNotEquals(
                        R.string.account_menu_add_chrome_profile,
                        item.model.get(MenuItemProperties.TITLE_ID));
            }
        }
    }

    private void setAccountManaged(AccountInfo account, boolean isManaged) {
        doCallback(1, (Callback<Boolean> callback) -> callback.onResult(isManaged))
                .when(mSigninManager)
                .isAccountManaged(eq(account), any());
    }

    /** Expects the given event to be recorded once. */
    private static HistogramWatcher expectEvent(@Event int event) {
        return HistogramWatcher.newSingleRecordWatcher("Signin.AccountMenu.Event", event);
    }
}
