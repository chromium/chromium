// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.browsing_data;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.browsing_data.TimePeriodUtils.getTimePeriodSpinnerOptions;

import android.app.Activity;
import android.app.ProgressDialog;
import android.content.Context;
import android.os.Bundle;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.text.SpannableString;
import android.text.TextUtils;
import android.view.LayoutInflater;
import android.view.Menu;
import android.view.MenuInflater;
import android.view.MenuItem;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.LinearLayout;

import androidx.annotation.ColorRes;
import androidx.annotation.DrawableRes;
import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;
import androidx.collection.ArraySet;
import androidx.preference.Preference;

import org.chromium.base.ApplicationStatus;
import org.chromium.base.Callback;
import org.chromium.base.CallbackUtils;
import org.chromium.base.CollectionUtil;
import org.chromium.base.IntentUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.browsing_data.BrowsingDataCounterBridge.BrowsingDataCounterCallback;
import org.chromium.chrome.browser.browsing_data.TimePeriodUtils.TimePeriodSpinnerOption;
import org.chromium.chrome.browser.feedback.HelpAndFeedbackLauncherFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.PersistedInstanceType;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.password_manager.ManagePasswordsReferrer;
import org.chromium.chrome.browser.password_manager.PasswordManagerLauncher;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.privacy.settings.PrivacySettings;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.searchwidget.SearchActivity;
import org.chromium.chrome.browser.settings.ChromeBaseSettingsFragment;
import org.chromium.chrome.browser.settings.SettingsFragmentRegistry;
import org.chromium.chrome.browser.settings.SettingsInTabNavigationDelegate;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.settings.search.ChromeBaseSearchIndexProvider;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.signin.SignOutCoordinator;
import org.chromium.components.browser_ui.settings.ClickableSpansTextMessagePreference;
import org.chromium.components.browser_ui.settings.CustomDividerFragment;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.browser_ui.settings.SettingsUtils;
import org.chromium.components.browser_ui.settings.SpinnerPreference;
import org.chromium.components.browser_ui.settings.search.SettingsIndexData;
import org.chromium.components.browser_ui.util.TraceEventVectorDrawableCompat;
import org.chromium.components.browsing_data.DeleteBrowsingDataAction;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.search_engines.TemplateUrl;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.signin.metrics.SignoutReason;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.modaldialog.ModalDialogManagerHolder;
import org.chromium.ui.text.ChromeClickableSpan;
import org.chromium.ui.text.SpanApplier;
import org.chromium.ui.text.SpanApplier.SpanInfo;
import org.chromium.ui.widget.ButtonCompat;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Set;

/**
 * Settings screen that allows the user to clear browsing data. The user can choose which types of
 * data to clear (history, cookies, etc), and the time range from which to clear data.
 */
@NullMarked
public class ClearBrowsingDataFragment extends ChromeBaseSettingsFragment
        implements BrowsingDataBridge.OnClearBrowsingDataListener,
                Preference.OnPreferenceClickListener,
                Preference.OnPreferenceChangeListener,
                SigninManager.SignInStateObserver,
                TemplateUrlService.TemplateUrlServiceObserver,
                CustomDividerFragment {

    static final String CLEAR_BROWSING_DATA_REFERRER = "ClearBrowsingDataReferrer";

    /** Represents a single item in the dialog. */
    private static class Item
            implements BrowsingDataCounterCallback, Preference.OnPreferenceClickListener {
        private static final int MIN_DP_FOR_ICON = 360;
        private final ClearBrowsingDataFragment mParent;
        private final @DialogOption int mOption;
        private final ClearBrowsingDataCheckBoxPreference mCheckbox;
        private @Nullable BrowsingDataCounterBridge mCounter;
        private @TimePeriod int mSelectedTimePeriod;

        public Item(
                Context context,
                ClearBrowsingDataFragment parent,
                @DialogOption int option,
                ClearBrowsingDataCheckBoxPreference checkbox,
                boolean selected,
                boolean enabled,
                @TimePeriod int selectedTimePeriod) {
            super();
            mParent = parent;
            mOption = option;
            mCheckbox = checkbox;
            mSelectedTimePeriod = selectedTimePeriod;
            if (option == DialogOption.CLEAR_TABS && !enabled) {
                mCheckbox.setSummary(R.string.clear_tabs_disabled_summary);
            } else {
                mCounter =
                        new BrowsingDataCounterBridge(
                                parent.getProfile(),
                                this,
                                selectedTimePeriod,
                                ClearBrowsingDataFragment.getDataType(mOption));
            }

            mCheckbox.setOnPreferenceClickListener(this);
            mCheckbox.setEnabled(enabled);
            mCheckbox.setChecked(selected);

            int dp = mParent.getResources().getConfiguration().smallestScreenWidthDp;
            if (dp >= MIN_DP_FOR_ICON) {
                @ColorRes
                int colorId =
                        enabled
                                ? R.color.default_icon_color_tint_list
                                : R.color.default_icon_color_disabled;
                mCheckbox.setIcon(
                        SettingsUtils.getTintedIcon(
                                context, ClearBrowsingDataFragment.getIcon(option), colorId));
            }
        }

        public void destroy() {
            if (mCounter != null) mCounter.destroy();
        }

        public @DialogOption int getOption() {
            return mOption;
        }

        public boolean isSelected() {
            return mCheckbox.isChecked();
        }

        public boolean isEnabled() {
            return mCheckbox.isEnabled();
        }

        @Override
        public boolean onPreferenceClick(Preference preference) {
            assert mCheckbox == preference;

            mParent.updateButtonState();
            return true;
        }

        @Override
        public void onCounterFinished(String summary) {
            mCheckbox.setSummary(summary);
            mCheckbox.maybeAnnounceSummaryChange(summary);
        }

        public void setSelectedTimePeriod(@TimePeriod int selectedTimePeriod) {
            if (mSelectedTimePeriod == selectedTimePeriod) {
                return;
            }
            mSelectedTimePeriod = selectedTimePeriod;
            if (mCounter != null) {
                mCounter.setSelectedTimePeriod(mSelectedTimePeriod);
            }
        }
    }

    @VisibleForTesting static final String PREF_TIME_RANGE = "time_period_spinner";

    static final String PREF_SIGN_OUT_OF_CHROME_TEXT = "sign_out_of_chrome_text";

    static final String PREF_MANAGE_OTHER_GOOGLE_DATA_EXPANDABLE =
            "manage_other_google_data_expandable";

    static final String PREF_PASSWORD_MANAGER_LINK_OUT = "password_manager_link_out";
    static final String PREF_SEARCH_HISTORY_LINK_OUT = "search_history_link_out";
    static final String PREF_SEARCH_HISTORY_LINK_OUT_OTHER_DSE =
            "search_history_link_out_other_dse";
    static final String PREF_MY_ACTIVITY_LINK_OUT = "my_activity_link_out";

    /** The "Clear" button preference. */
    @VisibleForTesting public static final String PREF_CLEAR_BUTTON = "clear_button";

    /** The tag used for logging. */
    public static final String TAG = "ClearBrowsingDataFragment";

    private static final int IMPORTANT_SITES_PERCENTAGE_BUCKET_COUNT = 20;

    /** The various data types that can be cleared via this screen. */
    @IntDef({
        DialogOption.CLEAR_HISTORY,
        DialogOption.CLEAR_COOKIES_AND_SITE_DATA,
        DialogOption.CLEAR_CACHE,
        DialogOption.CLEAR_TABS,
        DialogOption.CLEAR_PASSWORDS,
        DialogOption.CLEAR_FORM_DATA,
        DialogOption.CLEAR_SITE_SETTINGS
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface DialogOption {
        // Values used in "for" loop below - should start from 0 and can't have gaps, lowest value
        // is additionally used for starting loop.
        // All updates here must also be reflected in {@link #getDataType(int) getDataType}, {@link
        // #getPreferenceKey(int) getPreferenceKey} and {@link #getIcon(int) getIcon}.
        int CLEAR_HISTORY = 0;
        int CLEAR_COOKIES_AND_SITE_DATA = 1;
        int CLEAR_CACHE = 2;
        int CLEAR_TABS = 3;
        int CLEAR_PASSWORDS = 4;
        int CLEAR_FORM_DATA = 5;
        int CLEAR_SITE_SETTINGS = 6;
        int NUM_ENTRIES = 7;
    }

    public static final String CLEAR_BROWSING_DATA_FETCHER = "clearBrowsingDataFetcher";

    private @Nullable OtherFormsOfHistoryDialogFragment mDialogAboutOtherFormsOfBrowsingHistory;

    /**
     * The URL of the settings page this page was opened from, e.g. All sites. Recorded as a
     * deletion starts, because deleting browsing history also deletes the tab's navigation entry
     * for it. Null if this page was not opened from a settings page.
     */
    private @Nullable String mOpenerUrl;

    private SigninManager mSigninManager;

    private @Nullable ProgressDialog mProgressDialog;
    private Item[] mItems;
    private ClearBrowsingDataFetcher mFetcher;

    private @Nullable ClearBrowsingDataExpandablePreferenceCategory mManageOtherGoogleDataSection;
    private @Nullable Preference mPasswordManagerLinkOut;
    private @Nullable Preference mMyActivityLinkOut;
    private @Nullable Preference mSearchHistoryLinkOut;
    private @Nullable Preference mSearchHistoryLinkOutOtherDse;

    private @TimePeriod int mLastSelectedTimePeriod;
    private boolean mShouldShowPostDeleteFeedback;

    private final SettableMonotonicObservableSupplier<String> mPageTitle =
            ObservableSuppliers.createMonotonic();

    /**
     * @return All available {@link DialogOption} entries.
     */
    protected static final Set<Integer> getAllOptions() {
        assert DialogOption.CLEAR_HISTORY == 0;

        Set<Integer> all = new ArraySet<>();
        for (@DialogOption int i = DialogOption.CLEAR_HISTORY; i < DialogOption.NUM_ENTRIES; i++) {
            all.add(i);
        }
        return all;
    }

    static @BrowsingDataType int getDataType(@DialogOption int type) {
        switch (type) {
            case DialogOption.CLEAR_CACHE:
                return BrowsingDataType.CACHE;
            case DialogOption.CLEAR_COOKIES_AND_SITE_DATA:
                return BrowsingDataType.SITE_DATA;
            case DialogOption.CLEAR_FORM_DATA:
                return BrowsingDataType.FORM_DATA;
            case DialogOption.CLEAR_HISTORY:
                return BrowsingDataType.HISTORY;
            case DialogOption.CLEAR_PASSWORDS:
                return BrowsingDataType.PASSWORDS;
            case DialogOption.CLEAR_SITE_SETTINGS:
                return BrowsingDataType.SITE_SETTINGS;
            case DialogOption.CLEAR_TABS:
                return BrowsingDataType.TABS;
            default:
                throw new IllegalArgumentException();
        }
    }

    static String getPreferenceKey(@DialogOption int type) {
        switch (type) {
            case DialogOption.CLEAR_CACHE:
                return "clear_cache_checkbox";
            case DialogOption.CLEAR_COOKIES_AND_SITE_DATA:
                return "clear_cookies_checkbox";
            case DialogOption.CLEAR_FORM_DATA:
                return "clear_form_data_checkbox";
            case DialogOption.CLEAR_HISTORY:
                return "clear_history_checkbox";
            case DialogOption.CLEAR_PASSWORDS:
                return "clear_passwords_checkbox";
            case DialogOption.CLEAR_SITE_SETTINGS:
                return "clear_site_settings_checkbox";
            case DialogOption.CLEAR_TABS:
                return "clear_tabs_checkbox";
            default:
                throw new IllegalArgumentException();
        }
    }

    static @DrawableRes int getIcon(@DialogOption int type) {
        switch (type) {
            case DialogOption.CLEAR_CACHE:
                return R.drawable.ic_photo_library_fill_24dp;
            case DialogOption.CLEAR_COOKIES_AND_SITE_DATA:
                return R.drawable.permission_cookie;
            case DialogOption.CLEAR_FORM_DATA:
                return R.drawable.ic_edit_24dp;
            case DialogOption.CLEAR_HISTORY:
                return R.drawable.ic_schedule_fill_24dp;
            case DialogOption.CLEAR_PASSWORDS:
                return R.drawable.ic_password_manager_key;
            case DialogOption.CLEAR_SITE_SETTINGS:
                return R.drawable.ic_settings_applications_24dp;
            case DialogOption.CLEAR_TABS:
                return R.drawable.ic_tab_icon_24dp;
            default:
                throw new IllegalArgumentException();
        }
    }

    /**
     * A method to create the {@link ClearBrowsingDataFragment} arguments.
     *
     * @param referrer The name of the referrer activity.
     */
    public static Bundle createFragmentArgs(String referrer) {
        Bundle bundle = new Bundle();
        // Only a SearchActivity referrer changes the page (see getDialogOptions). Any other would
        // just put an activity class name in the page's settings Url.
        if (TextUtils.equals(referrer, SearchActivity.class.getName())) {
            bundle.putString(ClearBrowsingDataFragment.CLEAR_BROWSING_DATA_REFERRER, referrer);
        }
        return bundle;
    }

    /**
     * @return The currently selected {@link DialogOption} entries.
     */
    protected final Set<Integer> getSelectedOptions() {
        Set<Integer> selected = new ArraySet<>();
        for (Item item : mItems) {
            if (item.isSelected()) selected.add(item.getOption());
        }
        return selected;
    }

    @VisibleForTesting
    public ClearBrowsingDataFetcher getClearBrowsingDataFetcher() {
        return mFetcher;
    }

    /** Called when browsing data is about to be cleared. */
    private void onClearBrowsingData() {
        RecordUserAction.record("ClearBrowsingData_AdvancedTab");
    }

    /**
     * Requests the browsing data corresponding to the given dialog options to be deleted.
     *
     * @param options The dialog options whose corresponding data should be deleted.
     */
    private void clearBrowsingData(
            Set<Integer> options,
            String @Nullable [] excludedDomains,
            String @Nullable [] ignoredDomains) {
        mOpenerUrl =
                SettingsNavigationFactory.createSettingsNavigation(requireActivity())
                                instanceof SettingsInTabNavigationDelegate navigation
                        ? navigation.getPreviousSettingsPageUrl()
                        : null;
        onClearBrowsingData();
        showProgressDialog();
        Set<Integer> dataTypes = new ArraySet<>();
        for (@DialogOption Integer option : options) {
            dataTypes.add(getDataType(option));
        }

        final @CookieOrCacheDeletionChoice int choice;
        if (dataTypes.contains(BrowsingDataType.SITE_DATA)) {
            choice =
                    dataTypes.contains(BrowsingDataType.CACHE)
                            ? CookieOrCacheDeletionChoice.BOTH_COOKIES_AND_CACHE
                            : CookieOrCacheDeletionChoice.ONLY_COOKIES;
        } else {
            choice =
                    dataTypes.contains(BrowsingDataType.CACHE)
                            ? CookieOrCacheDeletionChoice.ONLY_CACHE
                            : CookieOrCacheDeletionChoice.NEITHER_COOKIES_NOR_CACHE;
        }
        RecordHistogram.recordEnumeratedHistogram(
                "History.ClearBrowsingData.UserDeletedCookieOrCacheFromDialog",
                choice,
                CookieOrCacheDeletionChoice.MAX_VALUE + 1);

        RecordHistogram.recordEnumeratedHistogram(
                "Privacy.DeleteBrowsingData.Action",
                DeleteBrowsingDataAction.CLEAR_BROWSING_DATA_DIALOG,
                DeleteBrowsingDataAction.MAX_VALUE + 1);

        Object spinnerSelection =
                ((SpinnerPreference) findPreference(PREF_TIME_RANGE)).getSelectedOption();
        assumeNonNull(spinnerSelection);
        mLastSelectedTimePeriod = ((TimePeriodSpinnerOption) spinnerSelection).getTimePeriod();
        int[] dataTypesArray = CollectionUtil.integerCollectionToIntArray(dataTypes);
        if (excludedDomains != null && excludedDomains.length != 0) {
            BrowsingDataBridge.getForProfile(getProfile())
                    .clearBrowsingDataExcludingDomains(
                            this,
                            dataTypesArray,
                            mLastSelectedTimePeriod,
                            excludedDomains,
                            ignoredDomains);
        } else {
            BrowsingDataBridge.getForProfile(getProfile())
                    .clearBrowsingData(this, dataTypesArray, mLastSelectedTimePeriod);
        }

        // Update prefs with the values displayed in the UI.
        updateProfilePrefs();
    }

    private void dismissProgressDialog() {
        if (mProgressDialog != null && mProgressDialog.isShowing()) {
            mProgressDialog.dismiss();
        }
        mProgressDialog = null;
    }

    /** Updates the preferences with the option values of the latest deletion. */
    private void updateProfilePrefs() {
        for (Item item : mItems) {
            // Don't save the selection of items that are disabled, e.g. by policy, into their
            // preference.
            if (!item.isEnabled()) {
                continue;
            }
            BrowsingDataBridge.getForProfile(getProfile())
                    .setBrowsingDataDeletionPreference(
                            ClearBrowsingDataFragment.getDataType(item.getOption()),
                            item.isSelected());
        }

        BrowsingDataBridge.getForProfile(getProfile())
                .setBrowsingDataDeletionTimePeriod(mLastSelectedTimePeriod);
    }

    /** Returns the list of supported {@link DialogOption}. */
    @VisibleForTesting(otherwise = VisibleForTesting.PRIVATE)
    protected static List<Integer> getDialogOptions(Bundle fragmentArgs) {
        String referrer =
                fragmentArgs.getString(
                        ClearBrowsingDataFragment.CLEAR_BROWSING_DATA_REFERRER, null);

        List<Integer> options =
                new ArrayList<>(
                        Arrays.asList(
                                DialogOption.CLEAR_HISTORY,
                                DialogOption.CLEAR_COOKIES_AND_SITE_DATA,
                                DialogOption.CLEAR_CACHE,
                                DialogOption.CLEAR_FORM_DATA,
                                DialogOption.CLEAR_SITE_SETTINGS));

        // TODO(crbug.com/40255099): Remove the Tabs checkbox restriction once tab deletion works
        // properly when CBD is launched in SearchActivity.
        if (!TextUtils.equals(referrer, SearchActivity.class.getName())) {
            options.add(DialogOption.CLEAR_TABS);
        }
        if (!ChromeFeatureList.isEnabled(ChromeFeatureList.DBD_PASSWORD_REMOVAL_ON_ANDROID)) {
            options.add(DialogOption.CLEAR_PASSWORDS);
        }

        return options;
    }

    /**
     * Decides whether a given dialog option should be selected when the dialog is initialized.
     *
     * @param option The option in question.
     * @return boolean Whether the given option should be preselected.
     */
    private boolean isOptionSelectedByDefault(@DialogOption int option) {
        return BrowsingDataBridge.getForProfile(getProfile())
                .getBrowsingDataDeletionPreference(getDataType(option));
    }

    /**
     * Called when clearing browsing data completes. Implements the
     * BrowsingDataBridge.OnClearBrowsingDataListener interface.
     */
    @Override
    public void onBrowsingDataCleared() {
        if (getActivity() == null) return;
        mShouldShowPostDeleteFeedback = true;

        // If the user deleted their browsing history, the dialog about other forms of history
        // is enabled, and it has never been shown before, show it. Note that opening a new
        // DialogFragment is only possible if the Activity is visible.
        //
        // If conditions to show the dialog about other forms of history are not met, just close
        // this preference screen.
        if (MultiWindowUtils.isActivityVisible(getActivity())
                && getSelectedOptions().contains(DialogOption.CLEAR_HISTORY)
                && mFetcher.isDialogAboutOtherFormsOfBrowsingHistoryEnabled()
                && !OtherFormsOfHistoryDialogFragment.wasDialogShown(getProfile())) {
            mDialogAboutOtherFormsOfBrowsingHistory = new OtherFormsOfHistoryDialogFragment();
            mDialogAboutOtherFormsOfBrowsingHistory.show(getChildFragmentManager(), getProfile());
            dismissProgressDialog();
        } else {
            dismissProgressDialog();
            finishClearBrowsingData();
        }
    }

    private void finishClearBrowsingData() {
        // Return to the page this one was opened from, or else to Privacy, where it lives. Name
        // the page rather than going back: the deletion can have deleted the entries before
        // this one. In SettingsActivity, which pops the fragment back stack, it is ignored.
        SettingsNavigation navigation =
                SettingsNavigationFactory.createSettingsNavigation(requireActivity());
        if (mOpenerUrl != null) {
            navigation.finishCurrentSettings(
                    this,
                    SettingsFragmentRegistry.getFragmentClassForUrl(mOpenerUrl),
                    SettingsFragmentRegistry.parseUrlArguments(mOpenerUrl));
        } else {
            navigation.finishCurrentSettings(this, PrivacySettings.class, /* parentArgs= */ null);
        }
    }

    /**
     * Returns if we should show the important sites dialog. We check to see if
     * <ol>
     * <li>We've fetched the important sites,
     * <li>there are important sites,
     * <li>the feature is enabled, and
     * <li>we have cache or cookies selected.
     * </ol>
     */
    private boolean shouldShowImportantSitesDialog() {
        Set<Integer> selectedOptions = getSelectedOptions();
        if (!selectedOptions.contains(DialogOption.CLEAR_CACHE)
                && !selectedOptions.contains(DialogOption.CLEAR_COOKIES_AND_SITE_DATA)) {
            return false;
        }
        boolean haveImportantSites =
                mFetcher.getSortedImportantDomains() != null
                        && mFetcher.getSortedImportantDomains().length != 0;
        RecordHistogram.recordBooleanHistogram(
                "History.ClearBrowsingData.ImportantDialogShown", haveImportantSites);
        return haveImportantSites;
    }

    @Override
    public boolean onPreferenceClick(Preference preference) {
        if (preference.getKey().equals(PREF_CLEAR_BUTTON)) {
            onClearButtonClicked();
            return true;
        }
        return false;
    }

    /**
     * Either shows the important sites dialog or clears browsing data according to the selected
     * options.
     */
    private void onClearButtonClicked() {
        if (shouldShowImportantSitesDialog()) {
            showImportantDialogThenClear();
            return;
        }
        // If sites haven't been fetched, just clear the browsing data regularly rather than
        // waiting to show the important sites dialog.
        clearBrowsingData(getSelectedOptions(), null, null);
    }

    @Override
    public boolean onPreferenceChange(Preference preference, Object value) {
        if (preference.getKey().equals(PREF_TIME_RANGE)) {
            mLastSelectedTimePeriod = ((TimePeriodSpinnerOption) value).getTimePeriod();

            // Inform the items that a recalculation is going to happen as a result of the time
            // period change.
            for (Item item : mItems) {
                item.setSelectedTimePeriod(mLastSelectedTimePeriod);
            }
            return true;
        }
        return false;
    }

    /** Disable the "Clear" button if none of the options are selected. Otherwise, enable it. */
    private void updateButtonState() {
        Button clearButton = assumeNonNull(getView()).findViewById(R.id.clear_button);
        boolean isEnabled = !getSelectedOptions().isEmpty();
        clearButton.setEnabled(isEnabled);
    }

    private int getSpinnerIndex(
            @TimePeriod int timePeriod, TimePeriodSpinnerOption[] spinnerOptions) {
        int spinnerOptionIndex = -1;
        for (int i = 0; i < spinnerOptions.length; ++i) {
            if (spinnerOptions[i].getTimePeriod() == timePeriod) {
                spinnerOptionIndex = i;
                break;
            }
        }
        return spinnerOptionIndex;
    }

    private void setUpClearBrowsingDataFetcher(@Nullable Bundle savedInstanceState) {
        if (savedInstanceState != null) {
            mFetcher =
                    assertNonNull(
                            IntentUtils.safeGetParcelable(
                                    savedInstanceState, CLEAR_BROWSING_DATA_FETCHER));
            return;
        }

        assert mFetcher == null : "Fetcher previously re-assigned";
        mFetcher = new ClearBrowsingDataFetcher();
        mFetcher.fetchImportantSites(getProfile());
        mFetcher.requestInfoAboutOtherFormsOfBrowsingHistory(getProfile());
    }

    @Override
    public void onCreate(@Nullable Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        // The important sites dialog is a child of this page, so it goes away with the page, and
        // its result is only delivered while this page is started.
        getChildFragmentManager()
                .setFragmentResultListener(
                        ConfirmImportantSitesDialogFragment.REQUEST_KEY,
                        this,
                        (String requestKey, Bundle result) -> onImportantSitesConfirmed(result));
        getChildFragmentManager()
                .setFragmentResultListener(
                        OtherFormsOfHistoryDialogFragment.REQUEST_KEY,
                        this,
                        (String requestKey, Bundle result) -> finishClearBrowsingData());
    }

    @Override
    public void onCreatePreferences(@Nullable Bundle savedInstanceState, @Nullable String rootKey) {
        Bundle fragmentArgs = getArguments();
        assert fragmentArgs != null : "A valid fragment argument is required.";

        setUpClearBrowsingDataFetcher(savedInstanceState);
        mPageTitle.set(getString(R.string.clear_browsing_data_title));
        SettingsUtils.addPreferencesFromResource(this, R.xml.clear_browsing_data_preferences);
        mSigninManager =
                assertNonNull(IdentityServicesProvider.get().getSigninManager(getProfile()));
        List<Integer> options = getDialogOptions(fragmentArgs);
        mItems = new Item[options.size()];

        BrowsingDataBridge browsingDataBridge = BrowsingDataBridge.getForProfile(getProfile());

        // Not all checkboxes defined in the layout are necessarily handled by this class
        // or a particular subclass. Hide those that are not.
        Set<Integer> unboundOptions = getAllOptions();
        unboundOptions.removeAll(options);
        for (@DialogOption Integer option : unboundOptions) {
            getPreferenceScreen().removePreference(findPreference(getPreferenceKey(option)));
        }

        // The time range selection spinner.
        SpinnerPreference spinner = findPreference(PREF_TIME_RANGE);
        TimePeriodSpinnerOption[] spinnerOptions = getTimePeriodSpinnerOptions(getActivity());
        @TimePeriod int selectedTimePeriod = browsingDataBridge.getBrowsingDataDeletionTimePeriod();
        int spinnerOptionIndex = getSpinnerIndex(selectedTimePeriod, spinnerOptions);
        // If there is no previously-selected value, use last hour as the default.
        if (spinnerOptionIndex == -1) {
            spinnerOptionIndex = getSpinnerIndex(TimePeriod.LAST_HOUR, spinnerOptions);
        }
        assert spinnerOptionIndex != -1;
        spinner.setOptions(spinnerOptions, spinnerOptionIndex);
        spinner.setOnPreferenceChangeListener(this);

        Object spinnerSelection =
                ((SpinnerPreference) findPreference(PREF_TIME_RANGE)).getSelectedOption();
        assumeNonNull(spinnerSelection);
        mLastSelectedTimePeriod = ((TimePeriodSpinnerOption) spinnerSelection).getTimePeriod();

        for (int i = 0; i < options.size(); i++) {
            @DialogOption int option = options.get(i);
            boolean enabled = true;

            // It is possible to disable the deletion of browsing history.
            if (option == DialogOption.CLEAR_HISTORY
                    && !UserPrefs.get(getProfile())
                            .getBoolean(Pref.ALLOW_DELETING_BROWSER_HISTORY)) {
                enabled = false;
                browsingDataBridge.setBrowsingDataDeletionPreference(
                        getDataType(DialogOption.CLEAR_HISTORY), false);
            }

            // Disable tabs closure if the user is in multi-window mode.
            // TODO(b/333036591): Remove this check once tab closure works properly across
            // multi-instances.
            if (option == DialogOption.CLEAR_TABS) {
                enabled = !isInMultiWindowMode();
                RecordHistogram.recordBooleanHistogram(
                        "Privacy.ClearBrowsingData.TabsEnabled", enabled);
            }

            mItems[i] =
                    new Item(
                            getActivity(),
                            this,
                            option,
                            (ClearBrowsingDataCheckBoxPreference)
                                    findPreference(getPreferenceKey(option)),
                            enabled && isOptionSelectedByDefault(option),
                            enabled,
                            mLastSelectedTimePeriod);
        }

        // Text for sign-out option.
        updateSignOutOfChromeText();

        mSigninManager.addSignInStateObserver(this);
        TemplateUrlServiceFactory.getForProfile(getProfile()).addObserver(this);

        setHasOptionsMenu(true);

        if (ChromeFeatureList.isEnabled(ChromeFeatureList.DBD_PASSWORD_REMOVAL_ON_ANDROID)) {
            setUpManageOtherGoogleDataSection();
        } else {
            getPreferenceScreen()
                    .removePreference(findPreference(PREF_MANAGE_OTHER_GOOGLE_DATA_EXPANDABLE));
        }
    }

    private void setUpManageOtherGoogleDataSection() {
        mManageOtherGoogleDataSection = findPreference(PREF_MANAGE_OTHER_GOOGLE_DATA_EXPANDABLE);
        mPasswordManagerLinkOut = findPreference(PREF_PASSWORD_MANAGER_LINK_OUT);
        mMyActivityLinkOut = findPreference(PREF_MY_ACTIVITY_LINK_OUT);
        mSearchHistoryLinkOut = findPreference(PREF_SEARCH_HISTORY_LINK_OUT);
        mSearchHistoryLinkOutOtherDse = findPreference(PREF_SEARCH_HISTORY_LINK_OUT_OTHER_DSE);

        assert mManageOtherGoogleDataSection != null;
        assert mPasswordManagerLinkOut != null;
        assert mMyActivityLinkOut != null;
        assert mSearchHistoryLinkOut != null;
        assert mSearchHistoryLinkOutOtherDse != null;

        mManageOtherGoogleDataSection.setOnExpandedListener(
                this::updateManageOtherGoogleDataSection);

        // Must be initially collapsed.
        mManageOtherGoogleDataSection.setExpanded(false);

        mPasswordManagerLinkOut.setOnPreferenceClickListener(
                preference -> {
                    RecordUserAction.record("Settings.DeleteBrowsingData.PasswordManagerLinkClick");
                    PasswordManagerLauncher.showPasswordSettings(
                            getContext(),
                            getProfile(),
                            ManagePasswordsReferrer.CHROME_SETTINGS,
                            ((ModalDialogManagerHolder) getActivity()).getModalDialogManager(),
                            /* managePasskeys= */ true);
                    return true;
                });

        mMyActivityLinkOut.setOnPreferenceClickListener(
                preference -> {
                    RecordUserAction.record("Settings.DeleteBrowsingData.MyActivityLinkClick");
                    getCustomTabLauncher()
                            .openUrlInCct(getContext(), UrlConstants.MY_ACTIVITY_URL_IN_CBD);
                    return true;
                });

        mSearchHistoryLinkOut.setOnPreferenceClickListener(
                preference -> {
                    RecordUserAction.record(
                            "Settings.DeleteBrowsingData.GoogleSearchHistoryLinkClick");
                    getCustomTabLauncher()
                            .openUrlInCct(
                                    getContext(), UrlConstants.GOOGLE_SEARCH_HISTORY_URL_IN_CBD);
                    return true;
                });
    }

    private void updateManageOtherGoogleDataSection() {
        if (!ChromeFeatureList.isEnabled(ChromeFeatureList.DBD_PASSWORD_REMOVAL_ON_ANDROID)) return;

        assert mManageOtherGoogleDataSection != null;
        assert mPasswordManagerLinkOut != null;
        assert mMyActivityLinkOut != null;
        assert mSearchHistoryLinkOut != null;
        assert mSearchHistoryLinkOutOtherDse != null;

        TemplateUrl defaultSearchEngine = getSearchEngineTemplateUrlWhenOtherDse();

        boolean isExpanded = mManageOtherGoogleDataSection.isExpanded();
        boolean isSignedIn = mSigninManager.getIdentityManager().hasPrimaryAccount();

        mPasswordManagerLinkOut.setVisible(isExpanded);
        mMyActivityLinkOut.setVisible(isExpanded && isSignedIn);

        if (defaultSearchEngine == null) {
            mSearchHistoryLinkOut.setVisible(isExpanded && isSignedIn);
            mSearchHistoryLinkOutOtherDse.setVisible(false);
        } else {
            mSearchHistoryLinkOut.setVisible(false);
            mSearchHistoryLinkOutOtherDse.setVisible(isExpanded && isSignedIn);

            mSearchHistoryLinkOutOtherDse.setSummary(
                    getString(
                            R.string.search_history_link_out_description_other_dse,
                            defaultSearchEngine.getShortName()));
        }

        notifyPreferencesUpdated();
    }

    private @Nullable TemplateUrl getSearchEngineTemplateUrlWhenOtherDse() {
        TemplateUrlService templateUrlService =
                TemplateUrlServiceFactory.getForProfile(getProfile());
        if (templateUrlService == null || templateUrlService.isDefaultSearchEngineGoogle())
            return null;
        return templateUrlService.getDefaultSearchEngineTemplateUrl();
    }

    @Override
    public void onTemplateURLServiceChanged() {
        updateManageOtherGoogleDataSection();
    }

    @Override
    public MonotonicObservableSupplier<String> getPageTitle() {
        return mPageTitle;
    }

    @Override
    public void onSaveInstanceState(Bundle outState) {
        super.onSaveInstanceState(outState);
        // mFetcher acts as a cache for important sites and history data. If the activity gets
        // suspended, we can save the cached data and reuse it when we are activated again.
        outState.putParcelable(CLEAR_BROWSING_DATA_FETCHER, mFetcher);
    }

    @Override
    public View onCreateView(
            LayoutInflater inflater,
            @Nullable ViewGroup container,
            @Nullable Bundle savedInstanceState) {
        LinearLayout view =
                (LinearLayout) super.onCreateView(inflater, container, savedInstanceState);

        // Add button to bottom of the preferences view.
        ButtonCompat clearButton =
                (ButtonCompat) inflater.inflate(R.layout.clear_browsing_data_button, view, false);
        clearButton.setOnClickListener(_ -> onClearButtonClicked());
        view.addView(clearButton);

        // Disable animations of preference changes.
        getListView().setItemAnimator(null);

        RecordUserAction.record("ClearBrowsingData_DialogCreated");
        return view;
    }

    @Override
    public void onActivityCreated(@Nullable Bundle savedInstanceState) {
        super.onActivityCreated(savedInstanceState);
        // Now that the dialog's view has been created, update the button state.
        updateButtonState();
    }

    @Override
    public boolean hasDivider() {
        // Remove the dividers between checkboxes.
        return false;
    }

    @Override
    public void onDestroy() {
        super.onDestroy();
        dismissProgressDialog();
        for (Item item : mItems) {
            item.destroy();
        }
        TemplateUrlServiceFactory.getForProfile(getProfile()).removeObserver(this);
        mSigninManager.removeSignInStateObserver(this);
        if (mShouldShowPostDeleteFeedback) {
            triggerHapticFeedback();
            showSnackbar();
        }
    }

    // We either show the dialog, or modify the current one to display our messages.  This avoids
    // a dialog flash.
    private void showProgressDialog() {
        if (getActivity() == null) return;
        mProgressDialog =
                ProgressDialog.show(
                        getActivity(),
                        getActivity().getString(R.string.clear_browsing_data_progress_title),
                        getActivity().getString(R.string.clear_browsing_data_progress_message),
                        true,
                        false);
    }

    @VisibleForTesting
    @Nullable ProgressDialog getProgressDialog() {
        return mProgressDialog;
    }

    /** Returns the important sites dialog, if it is showing. */
    @Nullable ConfirmImportantSitesDialogFragment getImportantSitesDialogFragment() {
        return (ConfirmImportantSitesDialogFragment)
                getChildFragmentManager()
                        .findFragmentByTag(ConfirmImportantSitesDialogFragment.FRAGMENT_TAG);
    }

    private void updateSignOutOfChromeText() {
        ClickableSpansTextMessagePreference signOutOfChromeTextPref =
                findPreference(ClearBrowsingDataFragment.PREF_SIGN_OUT_OF_CHROME_TEXT);
        if (mSigninManager.isSignOutAllowed()) {
            signOutOfChromeTextPref.setSummary(buildSignOutOfChromeText());
            signOutOfChromeTextPref.setVisible(true);
        } else {
            signOutOfChromeTextPref.setVisible(false);
        }
    }

    @VisibleForTesting
    SpannableString buildSignOutOfChromeText() {
        return SpanApplier.applySpans(
                getContext().getString(R.string.sign_out_of_chrome_link_advanced),
                new SpanInfo(
                        "<link1>",
                        "</link1>",
                        new ChromeClickableSpan(
                                requireContext(), createSignOutOfChromeCallback())));
    }

    private Callback<View> createSignOutOfChromeCallback() {
        return view ->
                SignOutCoordinator.startSignOutFlow(
                        requireContext(),
                        getProfile(),
                        ((ModalDialogManagerHolder) getActivity()).getModalDialogManager(),
                        ((SnackbarManager.SnackbarManageable) getActivity()).getSnackbarManager(),
                        SignoutReason.USER_CLICKED_SIGNOUT_FROM_CLEAR_BROWSING_DATA_PAGE,
                        /* showConfirmDialog= */ true,
                        /* offerDataDeletionChoice= */ false,
                        CallbackUtils.emptyRunnable());
    }

    /**
     * This method shows the important sites dialog. After the dialog is shown, we correctly clear.
     */
    private void showImportantDialogThenClear() {
        // Already showing, e.g. the button was clicked twice before the dialog appeared.
        if (getImportantSitesDialogFragment() != null) return;

        // Shown as a child of this page, rather than alongside it, so that it cannot outlive this
        // page: finishing this page pops or replaces it in its FragmentManager, which leaves the
        // other fragments there, including a dialog, in place. Shown synchronously, so that a
        // second click sees it.
        ConfirmImportantSitesDialogFragment.newInstance(
                        mFetcher.getSortedImportantDomains(), mFetcher.getSortedExampleOrigins())
                .showNow(
                        getChildFragmentManager(),
                        ConfirmImportantSitesDialogFragment.FRAGMENT_TAG);
    }

    /** Used only to access the dialog about other forms of browsing history from tests. */
    @VisibleForTesting
    @Nullable OtherFormsOfHistoryDialogFragment getDialogAboutOtherFormsOfBrowsingHistory() {
        return mDialogAboutOtherFormsOfBrowsingHistory;
    }

    /**
     * Called when the user confirms the important sites dialog, which reports nothing on cancel.
     *
     * @param result The fragment result posted by {@link ConfirmImportantSitesDialogFragment}.
     */
    private void onImportantSitesConfirmed(Bundle result) {
        // Deselected means that the user is excluding the domain from being cleared.
        String[] deselectedDomains =
                result.getStringArray(ConfirmImportantSitesDialogFragment.DESELECTED_DOMAINS_TAG);
        String[] ignoredDomains =
                result.getStringArray(ConfirmImportantSitesDialogFragment.IGNORED_DOMAINS_TAG);
        if (deselectedDomains != null && mFetcher.getSortedImportantDomains() != null) {
            // mMaxImportantSites is a constant on the C++ side.
            RecordHistogram.recordCustomCountHistogram(
                    "History.ClearBrowsingData.ImportantDeselectedNum",
                    deselectedDomains.length,
                    1,
                    mFetcher.getMaxImportantSites() + 1,
                    mFetcher.getMaxImportantSites() + 1);
            assert ignoredDomains != null;
            RecordHistogram.recordCustomCountHistogram(
                    "History.ClearBrowsingData.ImportantIgnoredNum",
                    ignoredDomains.length,
                    1,
                    mFetcher.getMaxImportantSites() + 1,
                    mFetcher.getMaxImportantSites() + 1);
            // We put our max at 20 instead of 100 to reduce the number of empty buckets (as
            // our maximum denominator is 5).
            RecordHistogram.recordEnumeratedHistogram(
                    "History.ClearBrowsingData.ImportantDeselectedPercent",
                    deselectedDomains.length
                            * IMPORTANT_SITES_PERCENTAGE_BUCKET_COUNT
                            / mFetcher.getSortedImportantDomains().length,
                    IMPORTANT_SITES_PERCENTAGE_BUCKET_COUNT + 1);
            RecordHistogram.recordEnumeratedHistogram(
                    "History.ClearBrowsingData.ImportantIgnoredPercent",
                    ignoredDomains.length
                            * IMPORTANT_SITES_PERCENTAGE_BUCKET_COUNT
                            / mFetcher.getSortedImportantDomains().length,
                    IMPORTANT_SITES_PERCENTAGE_BUCKET_COUNT + 1);
        }
        clearBrowsingData(getSelectedOptions(), deselectedDomains, ignoredDomains);
    }

    /** {@link SigninManager.SignInStateObserver} implementation. */
    @Override
    public void onSignOutAllowedChanged() {
        updateSignOutOfChromeText();
    }

    /** {@link SigninManager.SignInStateObserver} implementation. */
    @Override
    public void onSignedIn() {
        updateManageOtherGoogleDataSection();
    }

    /** {@link SigninManager.SignInStateObserver} implementation. */
    @Override
    public void onSignedOut() {
        updateManageOtherGoogleDataSection();
    }

    @Override
    public void onCreateOptionsMenu(Menu menu, MenuInflater inflater) {
        menu.clear();
        MenuItem help =
                menu.add(Menu.NONE, R.id.menu_id_targeted_help, Menu.NONE, getHelpMenuStringRes());
        help.setIcon(
                TraceEventVectorDrawableCompat.create(
                        getResources(), R.drawable.ic_help_24dp, getActivity().getTheme()));
        help.setShowAsAction(MenuItem.SHOW_AS_ACTION_IF_ROOM);
    }

    @Override
    public boolean onOptionsItemSelected(MenuItem item) {
        if (item.getItemId() == R.id.menu_id_targeted_help) {
            HelpAndFeedbackLauncherFactory.getForProfile(getProfile())
                    .show(
                            getActivity(),
                            getString(R.string.help_context_clear_browsing_data),
                            null);
            return true;
        }
        return super.onOptionsItemSelected(item);
    }

    /** Get the last focused activity that has not been destroyed. */
    private @Nullable Activity getLastFocusedActivity() {
        if (ApplicationStatus.hasVisibleActivities()) {
            return ApplicationStatus.getLastTrackedFocusedActivity();
        } else {
            return null;
        }
    }

    /** A method to show the post-delete snack-bar confirmation. */
    private void showSnackbar() {
        SnackbarManager snackbarManager = null;
        Activity activity = getLastFocusedActivity();
        if (activity instanceof SnackbarManager.SnackbarManageable manageable) {
            snackbarManager = manageable.getSnackbarManager();
        }
        if (snackbarManager == null) return;

        String snackbarMessage;
        if (mLastSelectedTimePeriod == TimePeriod.ALL_TIME) {
            snackbarMessage =
                    getActivity().getString(R.string.quick_delete_snackbar_all_time_message);
        } else {
            snackbarMessage =
                    getActivity()
                            .getString(
                                    R.string.quick_delete_snackbar_message,
                                    TimePeriodUtils.getTimePeriodString(
                                            getActivity(), mLastSelectedTimePeriod));
        }
        Snackbar snackbar =
                Snackbar.make(
                        snackbarMessage,
                        /* controller= */ null,
                        Snackbar.TYPE_NOTIFICATION,
                        Snackbar.UMA_CLEAR_BROWSING_DATA);
        snackbarManager.showSnackbar(snackbar);
    }

    private void triggerHapticFeedback() {
        Activity activity = getLastFocusedActivity();
        if (activity == null) return;
        Vibrator v = (Vibrator) activity.getSystemService(Context.VIBRATOR_SERVICE);
        final long duration = 50;
        v.vibrate(VibrationEffect.createOneShot(duration, VibrationEffect.DEFAULT_AMPLITUDE));
    }

    private boolean isInMultiWindowMode() {
        return MultiWindowUtils.getInstanceCount(PersistedInstanceType.ANY) > 1;
    }

    @Override
    public @AnimationType int getAnimationType() {
        return AnimationType.PROPERTY;
    }

    public static final ChromeBaseSearchIndexProvider SEARCH_INDEX_DATA_PROVIDER =
            new ChromeBaseSearchIndexProvider(
                    ClearBrowsingDataFragment.class.getName(),
                    R.xml.clear_browsing_data_preferences) {
                @Override
                public Bundle getExtras(Context context) {
                    return createFragmentArgs(context.getClass().getName());
                }

                @Override
                public void updateDynamicPreferences(
                        Context context, SettingsIndexData indexData, Profile profile) {
                    Bundle args = createFragmentArgs(context.getClass().getName());
                    List<Integer> options = getDialogOptions(args);
                    // Not all checkboxes defined in the layout are necessarily handled by this
                    // class or a particular subclass. Hide those that are not.
                    Set<Integer> unboundOptions = getAllOptions();
                    unboundOptions.removeAll(options);
                    for (@DialogOption Integer option : unboundOptions) {
                        indexData.removeEntry(getUniqueId(getPreferenceKey(option)));
                    }

                    indexData.removeEntry(getUniqueId(PREF_SIGN_OUT_OF_CHROME_TEXT));
                    indexData.removeEntry(getUniqueId(PREF_MY_ACTIVITY_LINK_OUT));
                    indexData.removeEntry(getUniqueId(PREF_SEARCH_HISTORY_LINK_OUT));
                    indexData.removeEntry(getUniqueId(PREF_SEARCH_HISTORY_LINK_OUT_OTHER_DSE));
                    indexData.removeEntry(getUniqueId(PREF_PASSWORD_MANAGER_LINK_OUT));
                    indexData.removeEntry(getUniqueId(PREF_MANAGE_OTHER_GOOGLE_DATA_EXPANDABLE));
                }
            };
}
