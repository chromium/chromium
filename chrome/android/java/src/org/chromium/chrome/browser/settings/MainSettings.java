// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.settings;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.graphics.drawable.Drawable;
import android.os.Bundle;
import android.os.Handler;
import android.os.Parcelable;
import android.provider.Settings;
import android.view.View;

import androidx.fragment.app.Fragment;
import androidx.fragment.app.FragmentManager;
import androidx.lifecycle.Lifecycle;
import androidx.preference.Preference;
import androidx.preference.PreferenceCategory;
import androidx.recyclerview.widget.RecyclerView.LayoutManager;

import org.chromium.base.CallbackController;
import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.appearance.settings.AppearanceSettingsFragment;
import org.chromium.chrome.browser.autofill.settings.SettingsNavigationHelper;
import org.chromium.chrome.browser.device_lock.DeviceLockActivityLauncherImpl;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.homepage.HomepageManager;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.password_manager.PasswordExportLauncher;
import org.chromium.chrome.browser.password_manager.PasswordManagerHelper;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.safety_hub.SafetyHubMetricUtils;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.settings.search.ChromeBaseSearchIndexProvider;
import org.chromium.chrome.browser.settings.startup.OnStartupSettingsFragment;
import org.chromium.chrome.browser.signin.SigninAndHistorySyncActivityLauncherImpl;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.ProfileDataCache;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.subscription_eligibility.SubscriptionEligibilityServiceFactory;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.sync.settings.ManageSyncSettings;
import org.chromium.chrome.browser.sync.settings.SignInPreference;
import org.chromium.chrome.browser.toolbar.settings.AddressBarPreference;
import org.chromium.chrome.browser.tracing.settings.DeveloperSettings;
import org.chromium.chrome.browser.ttc.settings.TtcSettingsUtils;
import org.chromium.chrome.browser.ui.bottombar.BottomBarConfigUtils;
import org.chromium.chrome.browser.ui.default_browser_promo.DefaultBrowserPromoUtils;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.settings_promo_card.SettingsPromoCardPreference;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.SignOutCoordinator;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.settings.ChromeBasePreference;
import org.chromium.components.browser_ui.settings.ManagedPreferenceDelegate;
import org.chromium.components.browser_ui.settings.SettingsUtils;
import org.chromium.components.browser_ui.settings.search.SettingsIndexData;
import org.chromium.components.browser_ui.styles.NewLabelUtils;
import org.chromium.components.browser_ui.util.CustomTabLauncher;
import org.chromium.components.browser_ui.widget.containment.SectionIdProvider;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.FeatureProperties;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.feature_engagement.UiFormat;
import org.chromium.components.search_engines.TemplateUrl;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.signin.AccountManagerFacade;
import org.chromium.components.signin.AccountManagerFacadeProvider;
import org.chromium.components.signin.SigninFeatureMap;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.sync.SyncService;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.function.Supplier;

/** The main settings screen, shown when the user first opens Settings. */
@NullMarked
public class MainSettings extends ChromeBaseSettingsFragment
        implements TemplateUrlService.LoadListener,
                MultiColumnSettings.Observer,
                TemplateUrlService.TemplateUrlServiceObserver,
                SharedPreferences.OnSharedPreferenceChangeListener,
                SyncService.SyncStateChangedListener,
                SigninManager.SignInStateObserver,
                HomepageManager.HomepageStateListener,
                SectionIdProvider,
                CustomTabLauncher.CustomTabLauncherClient {
    private final CallbackController mCallbackController = new CallbackController();
    public static final String PREF_SEARCH_HEADER = "settings_search_header";
    public static final String PREF_SETTINGS_PROMO_CARD = "settings_promo_card";
    public static final String PREF_ACCOUNT_AND_GOOGLE_SERVICES_SECTION =
            "account_and_google_services_section";
    public static final String PREF_SIGN_IN = "sign_in";
    public static final String PREF_GOOGLE_SERVICES = "google_services";
    public static final String PREF_BASICS_SECTION = "basics_section";
    public static final String PREF_SEARCH_ENGINE = "search_engine";
    public static final String PREF_TABS = "tabs";
    public static final String PREF_HOMEPAGE = "homepage";
    public static final String PREF_AUTOFILL_AND_PASSWORDS = "autofill_and_passwords";
    public static final String PREF_PRIVACY = "privacy";
    public static final String PREF_NOTIFICATIONS = "notifications";
    public static final String PREF_DOWNLOADS = "downloads";
    public static final String PREF_DEVELOPER = "developer";
    public static final String PREF_SAFETY_HUB = "safety_hub";
    public static final String PREF_ADDRESS_BAR = "address_bar";
    public static final String PREF_APPEARANCE = "appearance";
    public static final String PREF_DEFAULT_BROWSER = "default_browser";
    public static final String PREF_GLIC = "glic";
    public static final String PREF_TTC = "ttc";
    public static final String PREF_ON_STARTUP = "on_startup";
    static final String PREF_ACCESSIBILITY = "accessibility";
    public static final String PREF_CONTENT_SETTINGS = "content_settings";
    static final String PREF_LANGUAGES = "languages";
    static final String PREF_ABOUT_CHROME = "about_chrome";

    // Tag for Fragment backstack entry loading the search results into the display fragment.
    // Popping the entry means we are transitioning from result -> search state.
    public static final String RESULT_BACKSTACK = "enter_result_settings";

    public interface Observer {
        /** Called when a preference item is selected. */
        void onPreferenceSelected(Preference preference);
    }

    private final Map<String, Preference> mAllPreferences = new HashMap<>();

    /** Section of each row once headers are removed (SettingsIaReorganization only). */
    private final Map<String, String> mSectionIdByKey = new HashMap<>();

    private final FragmentManager.FragmentLifecycleCallbacks mDetailFragmentLifecycleCallbacks =
            new FragmentManager.FragmentLifecycleCallbacks() {
                @Override
                public void onFragmentStarted(FragmentManager fm, Fragment f) {
                    if (f instanceof OnStartupSettingsFragment && isAdded()) {
                        boolean wasShowingNewLabel = Boolean.TRUE.equals(mShowOnStartupNewLabel);
                        mShowOnStartupNewLabel = false;
                        if (wasShowingNewLabel) {
                            updateOnStartupPreference();
                        }
                    }
                }
            };

    private ManagedPreferenceDelegate mManagedPreferenceDelegate;
    private MonotonicObservableSupplier<ModalDialogManager> mModalDialogManagerSupplier;
    // TODO(crbug.com/354927682): This should be removed when the snackbar issue is addressed.
    // Will be true if `onSignedOut()` was called when the current activity state is not
    // `Lifecycle.State.STARTED`.
    private boolean mShouldShowSnackbar;
    private final SettableMonotonicObservableSupplier<String> mPageTitle =
            ObservableSuppliers.createMonotonic();
    private CustomTabLauncher mCustomTabLauncher;

    private @Nullable MultiColumnSettings mMultiColumnSettings;
    private @Nullable SelectionDecoration mSelectionDecoration;
    private Supplier<@Nullable WindowAndroid> mWindowAndroidSupplier;
    private ActivityResultTracker mActivityResultTracker;
    private Supplier<@Nullable BottomSheetController> mBottomSheetControllerSupplier;
    private Supplier<@Nullable SnackbarManager> mSnackbarManagerSupplier;
    private @Nullable BottomSheetSigninAndHistorySyncCoordinator mSigninCoordinator;

    private final List<Observer> mObserverList = new ArrayList<>();

    // Saved state of the ListView to restore the scroll offset.
    private @Nullable Parcelable mSavedListState;

    private @Nullable Boolean mShowOnStartupNewLabel;
    private boolean mWaitingForTrackerInit;

    // Avoids using large numbers of dependencies to simplify testing / mocking.
    private static boolean sSkipPreferencesForTesting;
    private boolean mSkipUpdatePreferencesForTesting;

    public MainSettings() {
        setHasOptionsMenu(true);
    }

    /** Sets dependencies required for the activityless sign-in flow. */
    @Initializer
    public void setDependencies(
            MonotonicObservableSupplier<ModalDialogManager> modalDialogManagerSupplier,
            Supplier<@Nullable WindowAndroid> windowAndroidSupplier,
            ActivityResultTracker activityResultTracker,
            Supplier<@Nullable BottomSheetController> bottomSheetControllerSupplier,
            Supplier<@Nullable SnackbarManager> snackbarManagerSupplier) {
        mModalDialogManagerSupplier = modalDialogManagerSupplier;
        mWindowAndroidSupplier = windowAndroidSupplier;
        mActivityResultTracker = activityResultTracker;
        mBottomSheetControllerSupplier = bottomSheetControllerSupplier;
        mSnackbarManagerSupplier = snackbarManagerSupplier;
    }

    public MonotonicObservableSupplier<ModalDialogManager>
            getModalDialogManagerSupplierForTesting() {
        return mModalDialogManagerSupplier;
    }

    @Override
    public void onCreatePreferences(@Nullable Bundle savedInstanceState, @Nullable String rootKey) {
        if (sSkipPreferencesForTesting) {
            setPreferenceScreen(getPreferenceManager().createPreferenceScreen(requireContext()));
            return;
        }
        createPreferences();
    }

    @Override
    public void onCreate(@Nullable Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        mPageTitle.set(getString(R.string.settings));
        if (sSkipPreferencesForTesting) return;

        getParentFragmentManager()
                .registerFragmentLifecycleCallbacks(
                        mDetailFragmentLifecycleCallbacks, /* recursive= */ false);

        SigninManager signinManager = IdentityServicesProvider.get().getSigninManager(getProfile());
        assumeNonNull(signinManager);
        // The observer is always added and removed, because isSigninSupported() can change while
        // this page is open, so checking it in onDestroy() could skip the removal.
        signinManager.addSignInStateObserver(this);
    }

    @Override
    public MonotonicObservableSupplier<String> getPageTitle() {
        return mPageTitle;
    }

    /** Saves the preference list view state. */
    public void saveListState() {
        var layoutManager = getLayoutManager();
        if (layoutManager != null) mSavedListState = layoutManager.onSaveInstanceState();
    }

    /** Restores the preference list view state. */
    public void restoreListState() {
        if (mSavedListState == null) return;

        var layoutManager = getLayoutManager();
        if (layoutManager != null) layoutManager.onRestoreInstanceState(mSavedListState);
        mSavedListState = null;
    }

    private @Nullable LayoutManager getLayoutManager() {
        if (!isAdded() || getView() == null) return null;
        if (!getViewLifecycleOwner()
                .getLifecycle()
                .getCurrentState()
                .isAtLeast(Lifecycle.State.CREATED)) {
            return null;
        }
        var listView = getListView();
        return listView != null ? listView.getLayoutManager() : null;
    }

    @Override
    public void onViewCreated(View view, @Nullable Bundle savedInstanceState) {
        super.onViewCreated(view, savedInstanceState);

        // Disable animations of preference changes.
        getListView().setItemAnimator(null);
        if (mSelectionDecoration != null) {
            getListView().addItemDecoration(mSelectionDecoration);
        }
        if (!mSectionIdByKey.isEmpty()) {
            // The rows are grouped (SettingsIaReorganization) and the groups have no headers, so
            // screen readers announce a group's name on its first row instead.
            var listView = getListView();
            listView.setAccessibilityDelegateCompat(
                    new SectionTitleAccessibilityDelegate(
                            listView,
                            this,
                            groupId -> {
                                int nameRes = SettingsIaArmHelper.getGroupNameRes(groupId);
                                // Use the list's context: accessibility services can query rows
                                // while the fragment is detached.
                                return nameRes != 0
                                        ? listView.getContext().getString(nameRes)
                                        : null;
                            }));
        }
    }

    @Override
    public void onDestroy() {
        super.onDestroy();
        setMultiColumnSettings(null, null);
        mCallbackController.destroy();
        if (sSkipPreferencesForTesting) return;

        getParentFragmentManager()
                .unregisterFragmentLifecycleCallbacks(mDetailFragmentLifecycleCallbacks);

        SigninManager signinManager = IdentityServicesProvider.get().getSigninManager(getProfile());
        assumeNonNull(signinManager);
        signinManager.removeSignInStateObserver(this);
        if (mSigninCoordinator != null) {
            mSigninCoordinator.destroy();
            mSigninCoordinator = null;
        }
    }

    @SuppressWarnings("UseSharedPreferencesManagerFromChromeCheck")
    @Override
    public void onStart() {
        super.onStart();
        if (sSkipPreferencesForTesting) return;

        TemplateUrlService templateUrlService =
                TemplateUrlServiceFactory.getForProfile(getProfile());
        if (templateUrlService != null) {
            templateUrlService.addObserver(this);
        }

        SharedPreferences sharedPreferences = ContextUtils.getAppSharedPreferences();
        if (sharedPreferences != null) {
            sharedPreferences.registerOnSharedPreferenceChangeListener(this);
        }

        SyncService syncService = SyncServiceFactory.getForProfile(getProfile());
        if (syncService != null) {
            syncService.addSyncStateChangedListener(this);
        }

        // The homepage can be enabled or disabled from the homepage subpage, which stays visible
        // alongside this fragment in multi-column mode, so listen for changes instead of relying
        // on onStart() being called again.
        HomepageManager.getForProfile(getProfile()).addListener(this);

        if (mShouldShowSnackbar) {
            mShouldShowSnackbar = false;
            PostTask.postTask(TaskTraits.UI_DEFAULT, this::showSignoutSnackbar);
        }
        updatePreferences();
    }

    @SuppressWarnings("UseSharedPreferencesManagerFromChromeCheck")
    @Override
    public void onStop() {
        super.onStop();
        if (sSkipPreferencesForTesting) return;

        mShowOnStartupNewLabel = null;

        HomepageManager.getForProfile(getProfile()).removeListener(this);

        SyncService syncService = SyncServiceFactory.getForProfile(getProfile());
        if (syncService != null) {
            syncService.removeSyncStateChangedListener(this);
        }

        SharedPreferences sharedPreferences = ContextUtils.getAppSharedPreferences();
        if (sharedPreferences != null) {
            sharedPreferences.unregisterOnSharedPreferenceChangeListener(this);
        }

        TemplateUrlService templateUrlService =
                TemplateUrlServiceFactory.getForProfile(getProfile());
        if (templateUrlService != null) {
            templateUrlService.removeObserver(this);
        }
    }

    @Override
    public boolean onPreferenceTreeClick(Preference preference) {
        onPreferenceSelected(preference);
        return super.onPreferenceTreeClick(preference);
    }

    private void onPreferenceSelected(Preference preference) {
        if (mSelectionDecoration != null) {
            mSelectionDecoration.setSelectedPreference(preference);
        }

        for (var observer : mObserverList) {
            observer.onPreferenceSelected(preference);
        }
    }

    /**
     * Handles a click on a main menu row that opens an external activity. The detail pane doesn't
     * change, so under SettingsInTabUrlNav the highlight keeps tracking the page that is shown.
     */
    private void onExternalActivityPreferenceClicked(Preference preference) {
        // TODO(crbug.com/565417618): Remove the legacy path once SettingsInTabUrlNav launches.
        if (!ChromeFeatureList.sSettingsInTabUrlNav.isEnabled()) {
            onPreferenceSelected(preference);
        }
    }

    @Override
    public void onConfigurationChanged(Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        if (sSkipPreferencesForTesting) return;

        // Ensure the preference disabled state is reflected when device is folded or unfolded.
        updateAddressBarPreference();
        updateHomepagePreference();
    }

    @Override
    public void setCustomTabLauncher(CustomTabLauncher customTabLauncher) {
        mCustomTabLauncher = customTabLauncher;
    }

    @Initializer
    private void createPreferences() {
        mManagedPreferenceDelegate = createManagedPreferenceDelegate();

        SettingsUtils.addPreferencesFromResource(this, R.xml.main_preferences);

        Profile profile = getProfile();
        IdentityManager identityManager =
                IdentityServicesProvider.get().getIdentityManager(profile);
        assert identityManager != null;
        ProfileDataCache profileDataCache;
        if (SigninFeatureMap.getInstance().isAiTierRingFollowupEnabled()) {
            Resources resources = getResources();
            profileDataCache =
                    ProfileDataCache.createWithAiTierRing(
                            getContext(),
                            identityManager,
                            SubscriptionEligibilityServiceFactory.getForProfile(profile),
                            SyncServiceFactory.getForProfile(profile),
                            resources.getDimensionPixelSize(
                                    R.dimen.user_picture_size_with_ai_tier_ring),
                            resources.getDimensionPixelSize(R.dimen.ai_tier_ring_thickness_large));
        } else {
            profileDataCache =
                    ProfileDataCache.createWithDefaultImageSize(getContext(), identityManager);
        }
        AccountManagerFacade accountManagerFacade = AccountManagerFacadeProvider.getInstance();

        SettingsPromoCardPreference settingsPromoCardPreference =
                findPreference(PREF_SETTINGS_PROMO_CARD);
        settingsPromoCardPreference.initialize(TrackerFactory.getTrackerForProfile(getProfile()));

        OneshotSupplierImpl<BottomSheetSigninAndHistorySyncCoordinator> signinCoordinatorSupplier =
                new OneshotSupplierImpl<>();
        SignInPreference signInPreference = findPreference(PREF_SIGN_IN);
        if (SigninFeatureMap.getInstance().isActivitylessSigninAllEntryPointEnabled()) {
            // TODO(crbug.com/495349057): update this to use the new sign-in coordinator API with
            // suppliers.
            SupplierUtils.waitForAll(
                    mCallbackController.makeCancelable(
                            () -> {
                                OneshotSupplierImpl<Profile> profileSupplier =
                                        new OneshotSupplierImpl<>();
                                profileSupplier.set(getProfile());
                                var l = SigninAndHistorySyncActivityLauncherImpl.get();
                                mSigninCoordinator =
                                        l
                                                .createBottomSheetSigninCoordinatorAndObserveAddAccountResult(
                                                        SupplierUtils.asNonNull(
                                                                        mWindowAndroidSupplier)
                                                                .get(),
                                                        getActivity(),
                                                        mActivityResultTracker,
                                                        signInPreference,
                                                        DeviceLockActivityLauncherImpl.get(),
                                                        profileSupplier,
                                                        SupplierUtils.asNonNull(
                                                                mBottomSheetControllerSupplier),
                                                        SupplierUtils.asNonNull(
                                                                mModalDialogManagerSupplier),
                                                        mSnackbarManagerSupplier,
                                                        SigninAccessPoint.SETTINGS);
                                signinCoordinatorSupplier.set(mSigninCoordinator);
                            }),
                    mWindowAndroidSupplier);
        }
        signInPreference.initialize(
                getProfile(), profileDataCache, accountManagerFacade, signinCoordinatorSupplier);
        ChromeBasePreference googleServicePreference = findPreference(PREF_GOOGLE_SERVICES);
        googleServicePreference.setViewId(R.id.account_management_google_services_row);

        cachePreferences();
        updateAutofillPreferences();
        updateGlicPreference();
        updateTtcPreference();

        setManagedPreferenceDelegateForPreference(PREF_SEARCH_ENGINE);
        if (ChromeFeatureList.isEnabled(ChromeFeatureList.SETTINGS_IA_REORGANIZATION)) {
            applyRowLayouts();
        }

        // The Notifications preference should lead to the Android Settings notifications page.
        Intent intent = new Intent();
        if (shouldShowNotificationPref(getContext(), intent)) {
            addNotificationIntentFlags(intent, SettingsHostUtil.isShownInTab(this));
            Preference notifications = findPreference(PREF_NOTIFICATIONS);
            notifications.setOnPreferenceClickListener(
                    preference -> {
                        onExternalActivityPreferenceClicked(preference);
                        startActivity(intent);
                        // We handle the click so the default action isn't triggered.
                        return true;
                    });

        } else {
            removePreferenceIfPresent(PREF_NOTIFICATIONS);
        }

        TemplateUrlService templateUrlService =
                TemplateUrlServiceFactory.getForProfile(getProfile());
        if (!templateUrlService.isLoaded()) {
            templateUrlService.registerLoadListener(this);
            templateUrlService.load();
        }

        if (!shouldShowSafetyHubPref()) {
            removePreferenceIfPresent(PREF_SAFETY_HUB);
        } else {
            // Set on the cached row, which isn't on the screen when the arm nests it in privacy.
            Preference safetyHub = mAllPreferences.get(PREF_SAFETY_HUB);
            assumeNonNull(safetyHub);
            safetyHub.setOnPreferenceClickListener(
                    preference -> {
                        SafetyHubMetricUtils.recordExternalInteractions(
                                SafetyHubMetricUtils.ExternalInteractions.OPEN_FROM_SETTINGS_PAGE);
                        return false;
                    });
        }
        maybeAddSearchHeaderPreference();
    }

    protected void maybeAddSearchHeaderPreference() {
        if (!ChromeFeatureList.sSettingsSearchCollapsibleSearchBox.isEnabled()) return;

        SettingsUtils.addPreferencesFromResource(this, R.xml.settings_search_header_preference);
    }

    public void setSearchHeaderClickListener(
            Preference.@Nullable OnPreferenceClickListener listener) {
        Preference pref = findPreference(PREF_SEARCH_HEADER);
        if (pref == null) return;

        pref.setOnPreferenceClickListener(listener);
        boolean visible = listener != null;
        if (pref.isVisible() == visible) return;

        pref.setVisible(visible);
        notifyPreferencesUpdated();
    }

    /** Returns whether safety check is shown, on the top level or in privacy and security. */
    public static boolean shouldShowSafetyHubPref() {
        return !DeviceInfo.isAutomotive();
    }

    /**
     * Fills in {@code intent} to open the Android notification settings for Chrome, and returns
     * whether that screen can be resolved. Callers that launch the intent must also call {@link
     * #addNotificationIntentFlags}.
     */
    private static boolean shouldShowNotificationPref(Context context, Intent intent) {
        intent.setAction(Settings.ACTION_APP_NOTIFICATION_SETTINGS);
        intent.putExtra(
                Settings.EXTRA_APP_PACKAGE, ContextUtils.getApplicationContext().getPackageName());
        PackageManager pm = context.getPackageManager();
        return intent.resolveActivity(pm) != null;
    }

    /** Adds the launch flags needed to open the Android notification settings from settings. */
    private static void addNotificationIntentFlags(Intent intent, boolean shownInTab) {
        if (shownInTab) {
            // Settings shown in a tab opens the notification UI in a new window.
            intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        }
    }

    /**
     * Stores all preferences in memory so that, if they needed to be added/removed from the
     * PreferenceScreen, there would be no need to reload them from 'main_preferences.xml'.
     */
    private void cachePreferences() {
        int preferenceCount = getPreferenceScreen().getPreferenceCount();
        for (int index = 0; index < preferenceCount; index++) {
            Preference preference = getPreferenceScreen().getPreference(index);
            mAllPreferences.put(preference.getKey(), preference);
        }
        if (ChromeFeatureList.isEnabled(ChromeFeatureList.SETTINGS_IA_REORGANIZATION)) {
            groupPreferences();
            applyRowIcons();
            hideRowSummaries(SettingsIaArmHelper.getRowsWithHiddenSummary());
        } else {
            hideRowSummaries(SettingsIaArmHelper.ROWS_WITH_SUMMARY);
        }
    }

    /**
     * Drops the category headers, orders the rows by the {@link SettingsIaArmHelper} layout and
     * records each row's group. Containment then splits cards where the group changes. Rows the arm
     * nests in privacy and security are removed. The promo card stays on top, outside the groups.
     * The search header is added after this runs.
     */
    private void groupPreferences() {
        for (Preference preference : mAllPreferences.values()) {
            String key = preference.getKey();
            if (key != null && preference instanceof PreferenceCategory) {
                removePreferenceIfPresent(key);
            }
        }
        for (String key : SettingsIaArmHelper.getRowsNestedInPrivacy()) {
            removePreferenceIfPresent(key);
        }

        // Groups start right after the promo card, which stays at the top.
        Preference promoCard = mAllPreferences.get(PREF_SETTINGS_PROMO_CARD);
        assert promoCard != null;
        int order = promoCard.getOrder() + 1;
        for (SettingsIaArmHelper.Group group : SettingsIaArmHelper.getGroups()) {
            for (String key : group.keys) {
                Preference preference = mAllPreferences.get(key);
                if (preference == null) continue;
                preference.setOrder(order++);
                mSectionIdByKey.put(key, group.id);
            }
        }
    }

    @Override
    public @Nullable String getSectionId(Preference preference) {
        return mSectionIdByKey.get(preference.getKey());
    }

    /**
     * Gives each top-level row a colored, circular icon. Rows without an icon mapping in {@link
     * SettingsIconFactory} (e.g. sign in) keep their own.
     */
    private void applyRowIcons() {
        Context context = getContext();
        for (Map.Entry<String, Preference> entry : mAllPreferences.entrySet()) {
            Drawable icon = SettingsIconFactory.createForKey(context, entry.getKey());
            if (icon != null) entry.getValue().setIcon(icon);
        }
    }

    /**
     * Applies the Settings IA row layout (64dp single-line, 68dp two-line, 12dp top/bottom padding)
     * to top-level rows. Called after {@link #setManagedPreferenceDelegateForPreference} so managed
     * rows keep this layout (which includes {@code managed_disclaimer_text}) instead of {@code
     * chrome_managed_preference}. {@link #PREF_SIGN_IN} keeps its account row layout and applies
     * matching row sizing in {@link SignInPreference}.
     */
    private void applyRowLayouts() {
        for (String key : mSectionIdByKey.keySet()) {
            Preference preference = mAllPreferences.get(key);
            if (preference instanceof SignInPreference signInPreference) {
                signInPreference.setUseSettingsIaRowSizing(true);
            } else if (preference != null) {
                preference.setLayoutResource(R.layout.settings_ia_preference);
            }
        }
    }

    /**
     * Clears the one line summaries that main_preferences.xml gives the top-level rows of {@code
     * keys}. The summaries are only shown under SettingsIaReorganization, and some arms hide some.
     */
    private void hideRowSummaries(Set<String> keys) {
        for (String key : keys) {
            Preference preference = mAllPreferences.get(key);
            if (preference != null) preference.setSummary(null);
        }
    }

    @Override
    public void onTitleUpdated() {
        assert mMultiColumnSettings != null;
        assert mSelectionDecoration != null;

        var titles = mMultiColumnSettings.getTitles();
        String key = titles.isEmpty() ? null : titles.get(0).mainMenuKey;
        mSelectionDecoration.setKey(key);

        // Reflect to the UI.
        var view = getListView();
        if (view != null) {
            view.invalidateItemDecorations();
        }
    }

    public void addObserver(Observer observer) {
        mObserverList.add(observer);
    }

    public void removeObserver(Observer observer) {
        mObserverList.remove(observer);
    }

    void setMultiColumnSettings(
            @Nullable MultiColumnSettings multiColumnSettings,
            @Nullable SelectionDecoration selectionDecoration) {
        assert (multiColumnSettings == null) == (selectionDecoration == null);
        var view = getListView();

        // Only update the observer list if there was a change.
        if (mMultiColumnSettings != multiColumnSettings) {
            if (mMultiColumnSettings != null) {
                mMultiColumnSettings.removeObserver(this);
            }
            mMultiColumnSettings = multiColumnSettings;
            if (mMultiColumnSettings != null) {
                mMultiColumnSettings.addObserver(this);
            }
        }

        // Only update item decorations if there was a change.
        if (mSelectionDecoration != selectionDecoration) {
            if (mSelectionDecoration != null && view != null) {
                view.removeItemDecoration(mSelectionDecoration);
            }
            mSelectionDecoration = selectionDecoration;
            if (mSelectionDecoration != null && view != null) {
                view.addItemDecoration(mSelectionDecoration);
            }
        }

        // Reflect the title update immediately.
        if (mMultiColumnSettings != null) {
            onTitleUpdated();
        }
    }

    private void setManagedPreferenceDelegateForPreference(String key) {
        ChromeBasePreference chromeBasePreference = (ChromeBasePreference) mAllPreferences.get(key);
        assumeNonNull(chromeBasePreference);
        chromeBasePreference.setManagedPreferenceDelegate(mManagedPreferenceDelegate);
    }

    private void maybeUpdatePreferences() {
        // `updatePreferences()` should be called only if the fragment is in the `STARTED` state,
        // otherwise it will be called in `onStart()`.
        if (getLifecycle().getCurrentState().isAtLeast(Lifecycle.State.STARTED)) {
            updatePreferences();
        }
    }

    private void updatePreferences() {
        // Avoids using large numbers of dependencies to simplify testing / mocking.
        if (mSkipUpdatePreferencesForTesting || sSkipPreferencesForTesting) {
            return;
        }

        SettingsPromoCardPreference promoCardPreference =
                (SettingsPromoCardPreference) addPreferenceIfAbsent(PREF_SETTINGS_PROMO_CARD);
        promoCardPreference.updatePreferences();

        if (shouldShowSignInPref(getProfile())) {
            addPreferenceIfAbsent(PREF_SIGN_IN);
        } else {
            removePreferenceIfPresent(PREF_SIGN_IN);
        }

        updateSearchEnginePreference();
        updateAutofillPreferences();
        updateAddressBarPreference();
        updateAppearancePreference();
        updateOnStartupPreference();
        addPreferenceIfAbsent(PREF_TABS);

        updateHomepagePreference();

        if (shouldShowDeveloperSettings()) {
            addPreferenceIfAbsent(PREF_DEVELOPER);
        } else {
            removePreferenceIfPresent(PREF_DEVELOPER);
        }

        if (shouldShowDefaultBrowserSetting()) {
            Preference pref = addPreferenceIfAbsent(PREF_DEFAULT_BROWSER);
            pref.setOnPreferenceClickListener((p) -> showDefaultBrowserSettings(getActivity()));
        } else {
            removePreferenceIfPresent(PREF_DEFAULT_BROWSER);
        }

        notifyPreferencesUpdated();
    }

    // Evaluates the "New" label once per onStart()-to-onStop() visibility cycle via Feature
    // Engagement.
    private void updateOnStartupPreference() {
        if (!MultiWindowUtils.isOnStartupSettingsUiDesktopEnabled()) {
            removePreferenceIfPresent(PREF_ON_STARTUP);
            return;
        }
        Preference onStartupPref = addPreferenceIfAbsent(PREF_ON_STARTUP);
        Context context = getContext();
        String title = context.getString(R.string.on_startup_title);
        if (mShowOnStartupNewLabel == null) {
            Tracker tracker = TrackerFactory.getTrackerForProfile(getProfile());
            if (tracker.isInitialized()) {
                mShowOnStartupNewLabel =
                        tracker.shouldTriggerHelpUi(
                                FeatureConstants.ON_STARTUP_SETTINGS_NEW_LABEL,
                                new FeatureProperties(UiFormat.INLINE_PROMO));
                if (mShowOnStartupNewLabel) {
                    tracker.dismissed(FeatureConstants.ON_STARTUP_SETTINGS_NEW_LABEL);
                }
            } else if (!mWaitingForTrackerInit) {
                mWaitingForTrackerInit = true;
                tracker.addOnInitializedCallback(
                        mCallbackController.makeCancelable(
                                success -> {
                                    mWaitingForTrackerInit = false;
                                    if (success
                                            && isAdded()
                                            && getLifecycle()
                                                    .getCurrentState()
                                                    .isAtLeast(Lifecycle.State.STARTED)) {
                                        updateOnStartupPreference();
                                    }
                                }));
            }
        }
        if (Boolean.TRUE.equals(mShowOnStartupNewLabel)) {
            onStartupPref.setTitle(
                    NewLabelUtils.withBadge(
                            context, context.getString(R.string.prefs_new_label, title)));
            onStartupPref.setOnPreferenceClickListener(
                    preference -> {
                        mShowOnStartupNewLabel = false;
                        preference.setTitle(title);
                        preference.setOnPreferenceClickListener(null);
                        return false;
                    });
        } else {
            onStartupPref.setTitle(title);
            onStartupPref.setOnPreferenceClickListener(null);
        }
    }

    private static boolean showDefaultBrowserSettings(Activity activity) {
        // We decided not to show the Role Model Dialog at all when the menu item in
        // Settings is clicked.
        DefaultBrowserPromoUtils.getInstance()
                .onMenuItemClick(
                        activity,
                        /* windowAndroid= */ null,
                        DefaultBrowserPromoUtils.DefaultBrowserPromoEntryPoint.SETTINGS);
        return true;
    }

    private static boolean shouldShowSignInPref(Profile profile) {
        SigninManager signinManager = IdentityServicesProvider.get().getSigninManager(profile);
        assumeNonNull(signinManager);
        return signinManager.isSigninSupported(/* requireUpdatedPlayServices= */ false);
    }

    private static boolean shouldShowDefaultBrowserSetting() {
        return !DefaultBrowserPromoUtils.isDefaultBrowserDisabledByPolicy();
    }

    private static boolean shouldShowDeveloperSettings() {
        return DeveloperSettings.shouldShowDeveloperSettings();
    }

    private Preference addPreferenceIfAbsent(String key) {
        Preference preference = getPreferenceScreen().findPreference(key);
        Preference preferenceInAllPreferences = mAllPreferences.get(key);
        assumeNonNull(preferenceInAllPreferences);
        if (preference == null) getPreferenceScreen().addPreference(preferenceInAllPreferences);
        return preferenceInAllPreferences;
    }

    private void removePreferenceIfPresent(String key) {
        Preference preference = getPreferenceScreen().findPreference(key);
        if (preference != null) getPreferenceScreen().removePreference(preference);
    }

    private void updateSearchEnginePreference() {
        TemplateUrlService templateUrlService =
                TemplateUrlServiceFactory.getForProfile(getProfile());
        if (!templateUrlService.isLoaded()) {
            ChromeBasePreference searchEnginePref =
                    (ChromeBasePreference) findPreference(PREF_SEARCH_ENGINE);
            searchEnginePref.setEnabled(false);
            return;
        }

        String defaultSearchEngineName = null;
        TemplateUrl dseTemplateUrl = templateUrlService.getDefaultSearchEngineTemplateUrl();
        if (dseTemplateUrl != null) defaultSearchEngineName = dseTemplateUrl.getShortName();

        Preference searchEnginePreference = findPreference(PREF_SEARCH_ENGINE);
        searchEnginePreference.setEnabled(true);
        searchEnginePreference.setSummary(defaultSearchEngineName);
    }

    private void updateAutofillPreferences() {
        Preference autofillAndPasswordsEntry = addPreferenceIfAbsent(PREF_AUTOFILL_AND_PASSWORDS);
        autofillAndPasswordsEntry.setOnPreferenceClickListener(
                preference -> {
                    onPreferenceSelected(preference);
                    return SettingsNavigationHelper.showAutofillAndPasswordsSettings(getContext());
                });

        maybeStartPasswordsExportFlow();
    }

    private void maybeStartPasswordsExportFlow() {
        // This is temporary code needed for migrating people to UPM. With UPM there is no
        // longer passwords setting page in Chrome, so we need to ask users to export their
        // passwords here, in main settings.
        boolean startPasswordsExportFlow =
                getArguments() != null
                        && getArguments().containsKey(PasswordExportLauncher.START_PASSWORDS_EXPORT)
                        && getArguments().getBoolean(PasswordExportLauncher.START_PASSWORDS_EXPORT);
        if (startPasswordsExportFlow) {
            assert mCustomTabLauncher != null
                    : "The CSV download flow dialog requires a non-null CustomTabLauncher.";
            PasswordManagerHelper.getForProfile(getProfile())
                    .launchDownloadPasswordsCsvFlow(getContext(), mCustomTabLauncher);
            getArguments().putBoolean(PasswordExportLauncher.START_PASSWORDS_EXPORT, false);
        }
    }

    /**
     * From search results, open a preference that is not handled via {@code android:fragment}
     * specified in the xml resource, therefore needs manual processing.
     *
     * @param context The context used to launch the target activity.
     * @param profile The profile for which settings are shown.
     * @param key The key of the chosen preference.
     * @param extras Additional arguments for the chosen preference.
     * @param modalDialogManager The manager for showing modal dialogs.
     * @param shownInTab Whether settings is being shown in a browser tab.
     * @return Whether the flow should proceed and update the fragment state. For some preferences
     *     that open an external activity, the state should remain as is.
     */
    public static boolean openSearchResult(
            Context context,
            Profile profile,
            String key,
            Bundle extras,
            ModalDialogManager modalDialogManager,
            boolean shownInTab) {
        if (key.equals(PREF_NOTIFICATIONS)) {
            Intent intent = new Intent();
            if (shouldShowNotificationPref(context, intent)) {
                addNotificationIntentFlags(intent, shownInTab);
                context.startActivity(intent);
            }
            return false;
        } else if (key.equals(PREF_DEFAULT_BROWSER)) {
            if (shouldShowDefaultBrowserSetting()) {
                Activity activity = ContextUtils.activityFromContext(context);
                assumeNonNull(activity);
                showDefaultBrowserSettings(activity);
            }
            return false;
        }
        // TODO(crbug.com/469676538): Handle the rest of preferences.
        return false;
    }

    private static boolean shouldShowGlicPreference(Profile profile) {
        return GlicEnabling.shouldShowSettingsPage(profile);
    }

    private void updateGlicPreference() {
        if (shouldShowGlicPreference(getProfile())) {
            addPreferenceIfAbsent(PREF_GLIC);
        } else {
            removePreferenceIfPresent(PREF_GLIC);
        }
    }

    private void updateTtcPreference() {
        if (TtcSettingsUtils.shouldShowSettingsPage(getProfile())) {
            addPreferenceIfAbsent(PREF_TTC);
        } else {
            removePreferenceIfPresent(PREF_TTC);
        }
    }

    private void updateAddressBarPreference() {
        if (shouldShowAddressBarPref(getContext())) {
            Preference addressBarPreference = addPreferenceIfAbsent(PREF_ADDRESS_BAR);
            addressBarPreference.setSummary(
                    AddressBarPreference.isToolbarConfiguredToShowOnTop()
                            ? R.string.address_bar_settings_top
                            : R.string.address_bar_settings_bottom);
        } else {
            removePreferenceIfPresent(PREF_ADDRESS_BAR);
        }
    }

    private static boolean shouldShowAddressBarPref(Context context) {
        // Similar to ToolbarPositionController#isToolbarPositionCustomizationEnabled(), except
        // - no CCT checks (settings are not accessible from CCTs),
        // - showing on Foldables in unfolded (open) state.
        return !BottomBarConfigUtils.shouldMoveToolbarSettingsToAppearance(context)
                && !DeviceInfo.isAutomotive()
                && (DeviceInfo.isFoldable()
                        || !DeviceFormFactor.isNonMultiDisplayContextOnTablet(context));
    }

    private void updateAppearancePreference() {
        Preference pref = findPreference(PREF_APPEARANCE);
        pref.setTitle(AppearanceSettingsFragment.getTitle(getContext()));
    }

    private void updateHomepagePreference() {
        if (!shouldShowHomepagePref(getContext(), getProfile())) {
            removePreferenceIfPresent(PREF_HOMEPAGE);
        } else {
            Preference homepagePref = addPreferenceIfAbsent(PREF_HOMEPAGE);
            setOnOffSummary(
                    homepagePref, HomepageManager.getForProfile(getProfile()).isHomepageEnabled());
        }
    }

    private static boolean shouldShowHomepagePref(Context context, Profile profile) {
        return !BottomBarConfigUtils.shouldMoveToolbarSettingsToAppearance(context)
                && HomepageManager.getForProfile(profile).shouldShowHomepageSettings();
    }

    private void setOnOffSummary(Preference pref, boolean isOn) {
        pref.setSummary(isOn ? R.string.text_on : R.string.text_off);
    }

    private void showSignoutSnackbar() {
        assert getLifecycle().getCurrentState().isAtLeast(Lifecycle.State.STARTED);
        Profile profile = getProfile();
        assumeNonNull(profile);
        SyncService syncService = SyncServiceFactory.getForProfile(profile);
        assumeNonNull(syncService);
        SignOutCoordinator.showSnackbar(
                getContext(), SupplierUtils.asNonNull(mSnackbarManagerSupplier).get(), syncService);
    }

    // SigninManager.SignInStateObserver implementation.
    @Override
    public void onSignedIn() {
        // After signing in or out of a managed account, preferences may change or become enabled or
        // disabled.
        new Handler().post(() -> maybeUpdatePreferences());
    }

    @Override
    public void onSignedOut() {
        // TODO(crbug.com/343933167): The snackbar should be shown from
        // SignOutCoordinator.startSignOutFlow(), in other words SignOutCoordinator.showSnackbar()
        // should be private method.
        Profile profile = getProfile();
        assumeNonNull(profile);
        IdentityManager identityManager =
                IdentityServicesProvider.get().getIdentityManager(profile);
        assumeNonNull(identityManager);
        if (identityManager.getPrimaryAccountInfo() == null) {
            // Show the signout snackbar, or wait until `onStart()` if the fragment is not in the
            // `STARTED` state.
            if (getLifecycle().getCurrentState().isAtLeast(Lifecycle.State.STARTED)) {
                showSignoutSnackbar();
            } else {
                mShouldShowSnackbar = true;
            }
        }

        updatePreferences();
    }

    @Override
    public void onSignInAllowedChanged() {
        updatePreferences();
    }

    @Override
    public void onSignOutAllowedChanged() {
        updatePreferences();
    }

    // TemplateUrlService.LoadListener implementation.
    @Override
    public void onTemplateUrlServiceLoaded() {
        TemplateUrlServiceFactory.getForProfile(getProfile()).unregisterLoadListener(this);
        updateSearchEnginePreference();
    }

    @Override
    public void onTemplateURLServiceChanged() {
        updateSearchEnginePreference();
    }

    @Override
    public void onSharedPreferenceChanged(
            SharedPreferences sharedPreferences, @Nullable String key) {
        if (ChromePreferenceKeys.TOOLBAR_TOP_ANCHORED.equals(key)) {
            updateAddressBarPreference();
        }
    }

    @Override
    public void syncStateChanged() {
        updateAutofillPreferences();
    }

    /** HomepageManager.HomepageStateListener implementation. */
    @Override
    public void onHomepageStateUpdated() {
        updateHomepagePreference();
    }

    public ManagedPreferenceDelegate getManagedPreferenceDelegateForTest() {
        return mManagedPreferenceDelegate;
    }

    private ManagedPreferenceDelegate createManagedPreferenceDelegate() {
        return new ChromeManagedPreferenceDelegate(getProfile()) {
            @Override
            public boolean isPreferenceControlledByPolicy(Preference preference) {
                if (PREF_SEARCH_ENGINE.equals(preference.getKey())) {
                    return TemplateUrlServiceFactory.getForProfile(getProfile())
                            .isDefaultSearchManaged();
                }
                return false;
            }

            @Override
            public boolean isPreferenceClickDisabled(Preference preference) {
                if (PREF_SEARCH_ENGINE.equals(preference.getKey())) {
                    return TemplateUrlServiceFactory.getForProfile(getProfile())
                            .isDefaultSearchManaged();
                }
                return isPreferenceControlledByPolicy(preference)
                        || isPreferenceControlledByCustodian(preference);
            }
        };
    }

    @Override
    public @AnimationType int getAnimationType() {
        return AnimationType.PROPERTY;
    }

    public static void setSkipPreferencesForTesting(boolean skip) {
        sSkipPreferencesForTesting = skip;
        ResettersForTesting.register(() -> sSkipPreferencesForTesting = false);
    }

    public void setSkipUpdatePreferencesForTesting(boolean skip) {
        mSkipUpdatePreferencesForTesting = skip;
    }

    public static final ChromeBaseSearchIndexProvider SEARCH_INDEX_DATA_PROVIDER =
            new ChromeBaseSearchIndexProvider(
                    MainSettings.class.getName(), R.xml.main_preferences) {

                @Override
                public void updateDynamicPreferences(
                        Context context, SettingsIndexData indexData, Profile profile) {
                    indexData.removeEntry(getUniqueId(PREF_SETTINGS_PROMO_CARD));
                    if (ChromeFeatureList.isEnabled(ChromeFeatureList.SETTINGS_IA_REORGANIZATION)) {
                        SettingsIaArmHelper.updateSearchIndex(context, indexData, this);
                    } else {
                        SettingsIaArmHelper.removeSummariesFromSearchIndex(indexData, this);
                    }
                    if (!shouldShowAddressBarPref(context)) {
                        indexData.removeEntry(getUniqueId(PREF_ADDRESS_BAR));
                    }
                    if (!shouldShowNotificationPref(context, new Intent())) {
                        indexData.removeEntry(getUniqueId(PREF_NOTIFICATIONS));
                    }

                    if (!shouldShowSafetyHubPref()) {
                        indexData.removeEntry(getUniqueId(PREF_SAFETY_HUB));
                    }
                    if (!shouldShowSignInPref(profile) || !SignInPreference.isSignedIn(profile)) {
                        indexData.removeEntry(getUniqueId(PREF_SIGN_IN));
                    } else {
                        indexData.updateEntryForKey(
                                getPrefFragmentName(),
                                PREF_SIGN_IN,
                                R.string.prefs_section_account_and_google_services,
                                ManageSyncSettings.class.getName());
                    }
                    if (!shouldShowDeveloperSettings()) {
                        indexData.removeEntry(getUniqueId(PREF_DEVELOPER));
                    }
                    if (!shouldShowDefaultBrowserSetting()) {
                        indexData.removeEntry(getUniqueId(PREF_DEFAULT_BROWSER));
                    }
                    if (!shouldShowGlicPreference(profile)) {
                        indexData.removeEntry(getUniqueId(PREF_GLIC));
                    }
                    if (!TtcSettingsUtils.shouldShowSettingsPage(profile)) {
                        indexData.removeEntry(getUniqueId(PREF_TTC));
                    }
                    if (!MultiWindowUtils.isOnStartupSettingsUiDesktopEnabled()) {
                        indexData.removeEntry(getUniqueId(PREF_ON_STARTUP));
                    }
                    if (!shouldShowHomepagePref(context, profile)) {
                        indexData.removeEntry(getUniqueId(PREF_HOMEPAGE));
                    }
                }
            };
}
