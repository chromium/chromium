// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.settings;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.content.ComponentCallbacks;
import android.content.Context;
import android.content.Intent;
import android.content.res.Configuration;
import android.os.Bundle;
import android.os.PersistableBundle;
import android.view.ContextThemeWrapper;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewGroup.LayoutParams;
import android.widget.LinearLayout;
import android.widget.TextView;

import androidx.appcompat.widget.Toolbar;
import androidx.fragment.app.Fragment;
import androidx.fragment.app.FragmentActivity;
import androidx.fragment.app.FragmentManager;
import androidx.fragment.app.FragmentTransaction;
import androidx.preference.PreferenceFragmentCompat;
import androidx.recyclerview.widget.RecyclerView;

import com.google.android.material.appbar.AppBarLayout;

import org.chromium.base.IntentUtils;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.feedback.HelpAndFeedbackLauncher;
import org.chromium.chrome.browser.feedback.HelpAndFeedbackLauncherFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.init.AsyncInitializationActivity;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcherProvider;
import org.chromium.chrome.browser.lifecycle.SaveInstanceStateObserver;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.settings.search.SettingsSearchCoordinator;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.settings.PreferenceUpdateObserver;
import org.chromium.components.browser_ui.settings.search.SettingsIndexData;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.browser_ui.util.ToolbarUtils;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.ui.UiUtils;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.edge_to_edge.EdgeToEdgePadAdjuster;
import org.chromium.ui.modaldialog.ModalDialogManager;

import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.function.Function;

/**
 * Implementation of {@link SettingsPage.FragmentDelegate} that manages {@link SettingsPage}
 * fragments. Exists because {@link SettingsPage} is at a lower level in the dependency graph than
 * some of the dependencies needed by {@link FragmentDependencyProvider}.
 */
@NullMarked
public class SettingsPageFragmentDelegateImpl
        implements SettingsPage.FragmentDelegate,
                SettingsMenuHelper.Delegate,
                PreferenceUpdateObserver,
                MultiColumnSettings.Observer,
                SaveInstanceStateObserver,
                BackPressHandler {
    private static final String SETTINGS_NATIVE_PAGE_TAG = "settings_native_page";

    private final Activity mActivity;
    private final Profile mProfile;
    private final WindowAndroid mWindowAndroid;
    private final ActivityResultTracker mActivityResultTracker;
    private final SnackbarManager mSnackbarManager;
    private final BottomSheetController mBottomSheetController;
    private final ModalDialogManager mModalDialogManager;
    private final SettableMonotonicObservableSupplier<ModalDialogManager> mModalDialogSupplier;
    private final SettableNonNullObservableSupplier<Boolean> mBackPressStateSupplier;
    private final String mFragmentTag;
    private final Tab mTab;
    private final FragmentManager.OnBackStackChangedListener mBackStackChangedListener;

    private @Nullable SettingsHostFragment mSettingsHostFragment;
    private @Nullable FragmentManager mHostChildFragmentManager;
    private @Nullable FragmentManager mMultiColumnChildFragmentManager;

    private @Nullable SettingsInTabNavigationDelegate mSettingsNavigationDelegate;
    private FragmentManager.@Nullable FragmentLifecycleCallbacks mTitleUpdaterLifecycleCallbacks;
    private FragmentManager.@Nullable FragmentLifecycleCallbacks mSettingsMetricsReporter;
    private FragmentManager.@Nullable FragmentLifecycleCallbacks mOptionsMenuLifecycleCallbacks;
    private FragmentManager.@Nullable FragmentLifecycleCallbacks mEdgeToEdgeLifecycleCallbacks;
    private @MonotonicNonNull Function<View, @Nullable EdgeToEdgePadAdjuster>
            mEdgeToEdgePadAdjusterGenerator;
    private final Map<Fragment, EdgeToEdgePadAdjuster> mEdgeToEdgePadAdjusters = new HashMap<>();
    private @Nullable Toolbar mToolbar;
    private @Nullable MultiColumnTitleUpdater mMultiColumnTitleUpdater;
    private @Nullable SettingsSearchCoordinator mSearchCoordinator;
    private @Nullable ComponentCallbacks mComponentCallbacks;
    private @Nullable List<SettingsIndexData.Entry> mInitialBreadcrumbPath;
    private @Nullable String mPendingUrl;

    public SettingsPageFragmentDelegateImpl(
            Activity activity,
            Profile profile,
            WindowAndroid windowAndroid,
            ActivityResultTracker activityResultTracker,
            SnackbarManager snackbarManager,
            BottomSheetController bottomSheetController,
            ModalDialogManager modalDialogManager,
            Tab tab) {
        mActivity = activity;
        mProfile = profile;
        mWindowAndroid = windowAndroid;
        mActivityResultTracker = activityResultTracker;
        mSnackbarManager = snackbarManager;
        mBottomSheetController = bottomSheetController;
        mModalDialogManager = modalDialogManager;
        mModalDialogSupplier = ObservableSuppliers.<ModalDialogManager>createMonotonic();
        mModalDialogSupplier.set(mModalDialogManager);
        mBackPressStateSupplier = ObservableSuppliers.createNonNull(false);
        mTab = tab;
        // Ensure fragment has a globally unique tag so new settings tabs don't collide with
        // existing settings tabs (or closing tabs in the undo close tab snackbar queue). Use
        // tab.getId() because it is stable across Activity restarts (e.g. theme changes).
        mFragmentTag = SETTINGS_NATIVE_PAGE_TAG + "_" + tab.getId();
        mBackStackChangedListener = this::updateBackPressState;
    }

    @Override
    public void initSettings(
            ViewGroup containerView,
            String initialUrl,
            Function<View, @Nullable EdgeToEdgePadAdjuster> padAdjusterGenerator) {
        initSettingsInternal(
                containerView, initialUrl, padAdjusterGenerator, /* attachToContainer= */ false);
    }

    /**
     * Initializes settings and attaches the host fragment directly to the container for testing in
     * standalone test activities (like {@code SettingsInTabTestActivity}) where there is only one
     * tab, multi-tab recreation is not a concern, and tests expect synchronous initialization.
     */
    public void initSettingsForTesting(ViewGroup containerView, String initialUrl) {
        initSettingsInternal(
                containerView,
                initialUrl,
                /* padAdjusterGenerator= */ unused -> null,
                /* attachToContainer= */ true);
    }

    private void initSettingsInternal(
            ViewGroup containerView,
            String initialUrl,
            Function<View, @Nullable EdgeToEdgePadAdjuster> padAdjusterGenerator,
            boolean attachToContainer) {
        FragmentManager fragmentManager =
                ((FragmentActivity) mActivity).getSupportFragmentManager();

        // Create the dependency provider for settings fragments.
        OneshotSupplierImpl<WindowAndroid> windowAndroidSupplier = new OneshotSupplierImpl<>();
        windowAndroidSupplier.set(mWindowAndroid);

        OneshotSupplierImpl<SnackbarManager> snackbarSupplier = new OneshotSupplierImpl<>();
        snackbarSupplier.set(mSnackbarManager);

        OneshotSupplierImpl<BottomSheetController> bottomSheetSupplier =
                new OneshotSupplierImpl<>();
        bottomSheetSupplier.set(mBottomSheetController);

        // Update the search coordinator on configuration change.
        mComponentCallbacks =
                new ComponentCallbacks() {
                    @Override
                    public void onConfigurationChanged(Configuration newConfig) {
                        if (mSearchCoordinator != null) {
                            mSearchCoordinator.onConfigurationChanged(newConfig);
                        }
                    }

                    @Override
                    public void onLowMemory() {}
                };
        mActivity.registerComponentCallbacks(mComponentCallbacks);

        // TODO(crbug.com/521895796): Used for settings fragments that are shown using a
        // new activity, where we want to apply padding and record histograms. Sort out if
        // there are any such fragment left and provide a non-null tag here if so.
        @Nullable String mainFragmentTag = null;

        mSettingsMetricsReporter = new SettingsMetricsReporter(mainFragmentTag);
        fragmentManager.registerFragmentLifecycleCallbacks(
                mSettingsMetricsReporter, /* recursive= */ true);

        mOptionsMenuLifecycleCallbacks =
                new FragmentManager.FragmentLifecycleCallbacks() {
                    @Override
                    public void onFragmentResumed(FragmentManager fm, Fragment f) {
                        updateOptionsMenu();
                    }
                };
        fragmentManager.registerFragmentLifecycleCallbacks(
                mOptionsMenuLifecycleCallbacks, /* recursive= */ true);

        mEdgeToEdgePadAdjusterGenerator = padAdjusterGenerator;
        initEdgeToEdgeLifecycleCallbacks(fragmentManager);

        // Inflate the settings layout into the container view. Ensure it has the right theme.
        // TODO(crbug.com/521895796): Rename settings_activity.xml since with settings-in-a-tab it
        // doesn't map directly to its own activity.
        Context themedContext =
                new ContextThemeWrapper(mActivity, R.style.ThemeOverlay_Chromium_Settings);
        View settingsView =
                LayoutInflater.from(themedContext).inflate(R.layout.settings_activity, null);

        // SettingsInTab uses the root BottomSheetController and ModalDialogManager from
        // ChromeTabbedActivity, so remove the unused local containers to prevent duplicate
        // R.id.sheet_container or R.id.dialog_container instances.
        View sheetContainer = settingsView.findViewById(R.id.sheet_container);
        assert sheetContainer != null;
        UiUtils.removeViewFromParent(sheetContainer);
        View dialogContainer = settingsView.findViewById(R.id.dialog_container);
        assert dialogContainer != null;
        UiUtils.removeViewFromParent(dialogContainer);

        containerView.addView(settingsView);
        ViewGroup fragmentContainer = settingsView.findViewById(R.id.settings_content);
        mToolbar = settingsView.findViewById(R.id.action_bar);

        // Apply semantic colors to the top-level container and app bar.
        int backgroundColor = SemanticColorUtils.getSettingsBackgroundColor(mActivity);
        fragmentContainer.setBackgroundColor(backgroundColor);
        AppBarLayout appBarLayout = settingsView.findViewById(R.id.app_bar_layout);
        appBarLayout.setBackgroundColor(backgroundColor);
        appBarLayout.setElevation(0);
        appBarLayout.setStateListAnimator(null);
        int topPadding =
                mActivity.getResources().getDimensionPixelSize(R.dimen.settings_top_padding);
        appBarLayout.setPaddingRelative(0, topPadding, 0, 0);

        // Set the "Settings" label. The icon is updated in OnHeaderLayoutUpdated(), after layout
        // has determined whether settings is one-column or two-column.
        mToolbar.setTitle(R.string.settings);
        disableTitleHorizontalScrolling(mToolbar);

        // Set up Help Menu on Toolbar.
        updateOptionsMenu();
        mToolbar.setOnMenuItemClickListener(
                item -> SettingsMenuHelper.onOptionsItemSelected(item, mActivity, this));

        var dependencyProvider =
                new FragmentDependencyProvider(
                        mActivity,
                        /* shownInTab= */ true,
                        mProfile,
                        windowAndroidSupplier,
                        mActivityResultTracker,
                        snackbarSupplier,
                        bottomSheetSupplier,
                        mModalDialogSupplier,
                        () -> mSearchCoordinator);

        if (ChromeFeatureList.sSettingsInTabUrlNav.isEnabled()) {
            mSettingsNavigationDelegate = new SettingsInTabNavigationDelegate(mTab);
        }

        // A host fragment that the FragmentManager restored across an activity recreation (e.g. a
        // theme change) has saved state but no save callback yet; one still bound to a live
        // SettingsPage in this activity has a callback.
        SettingsHostFragment existingHostFragment =
                (SettingsHostFragment) fragmentManager.findFragmentByTag(mFragmentTag);
        boolean isRestoredHostFragment =
                existingHostFragment != null
                        && existingHostFragment.getSavedInstanceState() != null
                        && !existingHostFragment.hasSaveInstanceStateCallback();

        mSettingsHostFragment =
                createOrReuseHostFragment(
                        fragmentManager,
                        existingHostFragment,
                        fragmentContainer,
                        attachToContainer,
                        dependencyProvider);
        mSettingsHostFragment.setSaveInstanceStateCallback(this::onSaveInstanceState);
        if (mSettingsHostFragment.isAttachedToActivity()) {
            attachEdgeToEdgeAdjusters(mSettingsHostFragment.getHostFragmentManager());
        }

        // If the host fragment view was attached to a different tab's container, attach it to this
        // tab's container instead.
        View hostView = mSettingsHostFragment.getView();
        if (hostView != null && hostView.getParent() != fragmentContainer) {
            UiUtils.removeViewFromParent(hostView);
            LayoutParams layoutParams =
                    new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT);
            fragmentContainer.addView(hostView, layoutParams);
        }

        // The restored fragments are the source of truth for a restored host: pages opened from
        // search do not change the tab URL, so re-applying it would close search and reset them.
        // https://crbug.com/578622279
        if (ChromeFeatureList.sSettingsInTabUrlNav.isEnabled() && !isRestoredHostFragment) {
            // Prefer the URL being loaded: Tab.loadUrl() shows the native page before the
            // navigation commits, so the tab may still report the previous URL.
            String url = initialUrl;
            if (url.isEmpty() && mTab.getUrl() != null) url = mTab.getUrl().getSpec();
            if (!url.isEmpty()) updateForUrl(url);
        }

        mHostChildFragmentManager =
                updateBackStackChangedListener(
                        mHostChildFragmentManager, mSettingsHostFragment.getHostFragmentManager());

        assert mActivity instanceof ActivityLifecycleDispatcherProvider;
        ((ActivityLifecycleDispatcherProvider) mActivity).getLifecycleDispatcher().register(this);

        // Compute initial breadcrumb path. Only trust the host activity's intent if it is a
        // trusted settings intent from Chrome, since the host activity (e.g. ChromeTabbedActivity)
        // is exported. https://crbug.com/592298349
        Bundle savedInstanceState = getSavedInstanceState();
        if (savedInstanceState == null) {
            Intent intent = mActivity.getIntent();
            if (SettingsIntentUtil.isTrustedSettingsIntent(intent)) {
                mInitialBreadcrumbPath =
                        SettingsBreadcrumbUtil.getInitialBreadcrumbPath(
                                /* context= */ mActivity,
                                assertNonNull(mProfile),
                                IntentUtils.safeGetStringExtra(
                                        intent, SettingsIntentUtil.EXTRA_SHOW_FRAGMENT),
                                IntentUtils.safeGetBundleExtra(
                                        intent, SettingsIntentUtil.EXTRA_SHOW_FRAGMENT_ARGUMENTS));
            }
        } else {
            mInitialBreadcrumbPath =
                    SettingsBreadcrumbUtil.getInitialBreadcrumbPath(savedInstanceState);
        }

        // Set initial navigation icon early to prevent delayed appearance on slow devices.
        updateNavigationIcon();

        // During activity recreation savedInstanceState may be non-null but MultiColumnSettings may
        // not be attached yet. Check for the existing of MultiColumnSettings to decide whether to
        // create the title updater and search coordinator now vs. later.
        // TODO(crbug.com/537343764): Revisit this and make it more similar to SettingsActivity's
        // initialization behavior.
        MultiColumnSettings multiColumnSettings = getMultiColumnSettings();
        if (multiColumnSettings != null && multiColumnSettings.getView() != null) {
            createMultiColumnTitleUpdater(
                    multiColumnSettings, multiColumnSettings.requireView(), savedInstanceState);
            createSearchCoordinator(multiColumnSettings, savedInstanceState);
            multiColumnSettings.addObserver(this);
            mMultiColumnChildFragmentManager =
                    updateBackStackChangedListener(
                            mMultiColumnChildFragmentManager,
                            multiColumnSettings.getChildFragmentManagerOrNull());
            onHeaderLayoutUpdated();
        } else {
            // Otherwise create the title updater and search coordinator when the fragment is
            // created.
            mTitleUpdaterLifecycleCallbacks = new TitleUpdaterLifecycleCallbacks();
            fragmentManager.registerFragmentLifecycleCallbacks(
                    mTitleUpdaterLifecycleCallbacks, /* recursive= */ true);
        }
    }

    /**
     * Returns the {@link SettingsHostFragment} for this tab, creating and committing it if the tab
     * does not have one yet.
     *
     * <p>A host is reused when the {@link FragmentManager} outlived this delegate, e.g. across an
     * activity recreation: the fragment is restored from the manager while every dependency it was
     * given is bound to the activity that has just gone away, so both branches have to hand it the
     * new ones.
     */
    private SettingsHostFragment createOrReuseHostFragment(
            FragmentManager fragmentManager,
            @Nullable SettingsHostFragment existingHostFragment,
            ViewGroup fragmentContainer,
            boolean attachToContainer,
            FragmentDependencyProvider dependencyProvider) {
        if (existingHostFragment != null) {
            attachHostDependencies(existingHostFragment, dependencyProvider);
            return existingHostFragment;
        }

        SettingsHostFragment hostFragment = new SettingsHostFragment();
        // Attach before executing the transaction: the host creates its initial child fragments
        // (MultiColumnSettings, MainSettings) during it, and they read both the dependency
        // provider and the URL-aware SettingsNavigation in onFragmentAttached(), before they
        // create their preferences.
        attachHostDependencies(hostFragment, dependencyProvider);

        FragmentTransaction transaction = fragmentManager.beginTransaction();
        if (attachToContainer) {
            // In standalone test activities, attach directly to the container because tests expect
            // immediate view attachment.
            transaction.add(fragmentContainer.getId(), hostFragment, mFragmentTag);
        } else {
            // Add the fragment without a container using two-parameter add() to prevent multiple
            // settings tabs from colliding on the same container ID during activity recreation.
            transaction.add(hostFragment, mFragmentTag);
        }
        transaction.commitAllowingStateLoss();

        // Execute the transaction so the host creates its view and getView() is non-null for the
        // caller.
        fragmentManager.executePendingTransactions();
        return hostFragment;
    }

    private void attachHostDependencies(
            SettingsHostFragment hostFragment, FragmentDependencyProvider dependencyProvider) {
        hostFragment.setDependencyProvider(dependencyProvider);
        if (mSettingsNavigationDelegate != null) {
            hostFragment.setSettingsNavigation(mSettingsNavigationDelegate);
        }
    }

    @Override
    public void updateForUrl(String url) {
        if (!ChromeFeatureList.sSettingsInTabUrlNav.isEnabled()) return;
        if (mSettingsHostFragment == null) return;

        // If MultiColumnSettings or its view hierarchy is not created yet
        // (e.g. during initial NativePage construction before FragmentManager
        // transaction commit completes), defer the URL update until
        // onFragmentViewCreated via TitleUpdaterLifecycleCallbacks.
        MultiColumnSettings multiColumnSettings = getMultiColumnSettings();
        if (multiColumnSettings == null || multiColumnSettings.getView() == null) {
            mPendingUrl = url;
            mSettingsHostFragment.setInitialUrl(url);
            return;
        }

        mPendingUrl = null;

        // A Url arriving while search is open is the user asking to go somewhere else: an omnibox
        // edit, a restored tab, a redirect. Let search stand down first, rather than replacing the
        // page it is showing and purging the back stack it holds its own pages on underneath it.
        if (mSearchCoordinator != null) {
            mSearchCoordinator.exitSearchIfOpen();
        }

        // A settings URL is user editable and is replayed from history, so it may be missing
        // arguments its page cannot do without, or name data that has since been deleted. Let the
        // registry decide, and send the user to the fallback page rather than crashing.
        SettingsFragmentRegistry.Resolution resolution =
                SettingsFragmentRegistry.resolve(url, mProfile);
        if (resolution.redirectUrl != null && mSettingsNavigationDelegate != null) {
            // Replace rather than push: the entry being left is not a page the user can return to.
            mSettingsNavigationDelegate.redirectFromNavigation(resolution.redirectUrl);
            return;
        }
        var fragmentClass =
                resolution.fragmentClass != null ? resolution.fragmentClass : MainSettings.class;

        // If navigating to root chrome://settings URL (e.g. via Omnibox),
        // clear any stored initial subpage URL on attached host fragment
        // so that resetting the pane loads the default Account fragment
        // without falling back to a stale initial URL.
        if (MainSettings.class.equals(fragmentClass)) {
            mSettingsHostFragment.clearInitialUrl();
        }

        Fragment fragment = null;
        if (!MainSettings.class.equals(fragmentClass)) {
            fragment = Fragment.instantiate(mActivity, fragmentClass.getName(), resolution.args);
        }

        // Transactions pass addToBackStack = false because browser backstack
        // history is strictly managed by WebContents and navigation controller
        // entries.
        mSettingsHostFragment.showFragment(fragment, /* addToBackStack= */ false, /* tag= */ null);
    }

    @Override
    public void destroySettings() {
        // TODO(crbug.com/566898692): Replace this workaround with a proper fix.
        // When the tab is detached from the activity, e.g. by TabReparentingController before a
        // theme change or fold/unfold recreates the activity, TabImpl freezes and destroys this
        // page *before* the activity saves its instance state. Keep the host fragment in the
        // FragmentManager so that its state (including the open detail page) is saved, restored
        // and adopted by the new SettingsPage once the tab is re-attached. Snapshot the per-tab
        // UI state now, because the objects that provide it are destroyed below.
        boolean keepHostFragment = mSettingsHostFragment != null && mTab.isDetachedFromActivity();
        Bundle savedStateSnapshot = new Bundle();
        if (keepHostFragment) {
            onSaveInstanceState(savedStateSnapshot);
        }

        assert mActivity instanceof ActivityLifecycleDispatcherProvider;
        ((ActivityLifecycleDispatcherProvider) mActivity).getLifecycleDispatcher().unregister(this);

        FragmentManager fragmentManager =
                ((FragmentActivity) mActivity).getSupportFragmentManager();

        if (mTitleUpdaterLifecycleCallbacks != null) {
            fragmentManager.unregisterFragmentLifecycleCallbacks(mTitleUpdaterLifecycleCallbacks);
            mTitleUpdaterLifecycleCallbacks = null;
        }

        assumeNonNull(mSettingsMetricsReporter);
        fragmentManager.unregisterFragmentLifecycleCallbacks(mSettingsMetricsReporter);
        mSettingsMetricsReporter = null;

        if (mOptionsMenuLifecycleCallbacks != null) {
            fragmentManager.unregisterFragmentLifecycleCallbacks(mOptionsMenuLifecycleCallbacks);
            mOptionsMenuLifecycleCallbacks = null;
        }

        if (mEdgeToEdgeLifecycleCallbacks != null) {
            fragmentManager.unregisterFragmentLifecycleCallbacks(mEdgeToEdgeLifecycleCallbacks);
            mEdgeToEdgeLifecycleCallbacks = null;
        }

        for (EdgeToEdgePadAdjuster adjuster : mEdgeToEdgePadAdjusters.values()) {
            adjuster.destroy();
        }
        mEdgeToEdgePadAdjusters.clear();

        MultiColumnSettings multiColumnSettings = getMultiColumnSettings();
        if (multiColumnSettings != null) {
            multiColumnSettings.setOnCreateViewRunnable(null);
            if (mMultiColumnTitleUpdater != null) {
                multiColumnSettings.removeObserver(mMultiColumnTitleUpdater);
            }
            if (mSearchCoordinator != null) {
                multiColumnSettings.removeObserver(mSearchCoordinator);
            }
            multiColumnSettings.removeObserver(this);
        }
        mMultiColumnTitleUpdater = null;

        if (mSearchCoordinator != null) {
            mSearchCoordinator.destroy();
            mSearchCoordinator = null;
        }

        if (mComponentCallbacks != null) {
            mActivity.unregisterComponentCallbacks(mComponentCallbacks);
            mComponentCallbacks = null;
        }

        mHostChildFragmentManager = updateBackStackChangedListener(mHostChildFragmentManager, null);
        mMultiColumnChildFragmentManager =
                updateBackStackChangedListener(mMultiColumnChildFragmentManager, null);

        if (mSettingsHostFragment != null) {
            boolean isUrlNavEnabled = ChromeFeatureList.sSettingsInTabUrlNav.isEnabled();
            // Because the SettingsHostFragment is identified by mFragmentTag (derived from Tab ID),
            // a new SettingsPage instantiated for the same Tab will adopt this fragment, replacing
            // our navigation delegate with its own. This can happen during url navigation after a
            // chrome session has been restored (e.g., navigating to a previous page in the Chrome
            // navigation stack). In that case, do not destroy the shared host fragment or clear its
            // callbacks. Do not ask the Tab for its native page instead: while this page is being
            // frozen, the Tab still reports it. https://crbug.com/581444921
            boolean isAdoptedByNewPage =
                    isUrlNavEnabled
                            && mSettingsHostFragment.getSettingsNavigation()
                                    != mSettingsNavigationDelegate;
            if (keepHostFragment) {
                mSettingsHostFragment.setSaveInstanceStateCallback(
                        outState -> outState.putAll(savedStateSnapshot));
                mSettingsHostFragment.setSearchOpenSupplier(null);
            } else if (!isAdoptedByNewPage) {
                mSettingsHostFragment.setSaveInstanceStateCallback(null);
                mSettingsHostFragment.setSearchOpenSupplier(null);
                if (isUrlNavEnabled) {
                    mSettingsHostFragment.setSettingsNavigation(null);
                }
                fragmentManager
                        .beginTransaction()
                        .remove(mSettingsHostFragment)
                        .commitAllowingStateLoss();
            }
        }
        mSettingsHostFragment = null;
        mToolbar = null;
    }

    @Override
    public void onSaveInstanceState(Bundle outState) {
        if (mSearchCoordinator != null) {
            mSearchCoordinator.onSaveInstanceState(outState);
        }
        if (mMultiColumnTitleUpdater != null) {
            mMultiColumnTitleUpdater.onSaveInstanceState(outState);
        }
        SettingsBreadcrumbUtil.saveInitialBreadcrumbPath(outState, mInitialBreadcrumbPath);
    }

    @Override
    public void onSaveInstanceState(Bundle outState, PersistableBundle outPersistentState) {}

    private @Nullable Bundle getSavedInstanceState() {
        // Restore per-tab settings state (e.g. search coordinator, title updater, breadcrumbs)
        // from this host fragment's bundle so multiple settings tabs don't collide in the
        // Activity's shared saved instance state during Activity recreation (such as theme
        // changes).
        if (mSettingsHostFragment != null
                && mSettingsHostFragment.getSavedInstanceState() != null) {
            return mSettingsHostFragment.getSavedInstanceState();
        }
        return mActivity instanceof AsyncInitializationActivity asyncActivity
                ? asyncActivity.getSavedInstanceState()
                : null;
    }

    private void createMultiColumnTitleUpdater(
            MultiColumnSettings multiColumnSettings,
            View view,
            @Nullable Bundle savedInstanceState) {
        assert mMultiColumnTitleUpdater == null;

        LinearLayout titleContainer = view.findViewById(R.id.settings_title_in_detailed_pane);
        assumeNonNull(titleContainer);
        assumeNonNull(mToolbar);

        mMultiColumnTitleUpdater =
                new MultiColumnTitleUpdater(
                        savedInstanceState,
                        multiColumnSettings,
                        /* shownInTab= */ true,
                        titleContainer,
                        mToolbar::setTitle,
                        this::onTitleTapped,
                        mInitialBreadcrumbPath,
                        this::updateBackPressState);
        multiColumnSettings.addObserver(mMultiColumnTitleUpdater);
    }

    private void onTitleTapped(@Nullable String entryName) {
        SettingsSearchCoordinator searchCoordinator = getSearchCoordinator();
        if (searchCoordinator != null) {
            searchCoordinator.onTitleTapped(entryName);
        }
    }

    @Override
    public boolean isShownInTab() {
        // This delegate is only created for settings hosted in a browser tab.
        return true;
    }

    @Override
    public @Nullable Fragment getMainFragment() {
        // Allows tests to simulate activity attachment behavior.
        if (mSettingsHostFragment == null || !mSettingsHostFragment.isAttachedToActivity()) {
            return null;
        }
        return mSettingsHostFragment.getMainFragment();
    }

    @Override
    public @Nullable MultiColumnSettings getMultiColumnSettings() {
        if (mSettingsHostFragment == null || !mSettingsHostFragment.isAttachedToActivity()) {
            return null;
        }
        return mSettingsHostFragment.getMultiColumnSettings();
    }

    @Override
    public @Nullable SettingsSearchCoordinator getSearchCoordinator() {
        return mSearchCoordinator;
    }

    void setSearchCoordinatorForTesting(@Nullable SettingsSearchCoordinator searchCoordinator) {
        mSearchCoordinator = searchCoordinator;
    }

    void setMultiColumnTitleUpdaterForTesting(
            @Nullable MultiColumnTitleUpdater multiColumnTitleUpdater) {
        mMultiColumnTitleUpdater = multiColumnTitleUpdater;
    }

    @Override
    public HelpAndFeedbackLauncher getHelpAndFeedbackLauncher() {
        return HelpAndFeedbackLauncherFactory.getForProfile(mProfile);
    }

    @Override
    public void finishSettings() {
        // TODO(crbug.com/521895796): Define settings-in-tab close behavior.
    }

    @Override
    public void onBackPressed() {
        mActivity.onBackPressed();
    }

    @Override
    public void finishCurrentSettings(Fragment fragment) {
        assert mSettingsHostFragment != null;
        assert mSettingsHostFragment.isAttachedToActivity();
        mSettingsHostFragment.finishCurrentSettings(fragment);
    }

    public boolean isTwoColumnSettingsVisible() {
        MultiColumnSettings multiColumnSettings = getMultiColumnSettings();
        return multiColumnSettings != null && multiColumnSettings.isTwoColumn();
    }

    @Override
    public void onPreferencesUpdated(PreferenceFragmentCompat fragment) {
        if (mSettingsHostFragment != null) {
            mSettingsHostFragment.onPreferencesUpdated(fragment);
        }
    }

    private void createSearchCoordinator(
            MultiColumnSettings multiColumnSettings, @Nullable Bundle savedInstanceState) {
        // mSearchCoordinator may already be non-null if initialized during initSettings() before
        // TitleUpdaterLifecycleCallbacks fired, or during activity recreation / theme change.
        if (mSearchCoordinator != null) return;

        assert mToolbar != null;
        assert mSettingsHostFragment != null;

        // containmentHelper can be null if mSettingsHostFragment is detached or not yet attached
        // during activity recreation / theme changes.
        SettingsContainmentHelper containmentHelper = mSettingsHostFragment.getContainmentHelper();
        if (containmentHelper == null) {
            // SearchCoordinator requires containment item decorations to properly style search
            // result highlights with rounded corners. Delay creation until SettingsHostFragment is
            // attached and containmentHelper is available.
            FragmentManager fragmentManager =
                    ((FragmentActivity) mActivity).getSupportFragmentManager();
            fragmentManager.registerFragmentLifecycleCallbacks(
                    new FragmentManager.FragmentLifecycleCallbacks() {
                        @Override
                        public void onFragmentAttached(
                                FragmentManager fm, Fragment f, Context context) {
                            if (f == mSettingsHostFragment) {
                                fm.unregisterFragmentLifecycleCallbacks(this);
                                createSearchCoordinator(multiColumnSettings, savedInstanceState);
                            }
                        }
                    },
                    /* recursive= */ false);
            return;
        }

        mSearchCoordinator =
                new SettingsSearchCoordinator(
                        (FragmentActivity) mActivity,
                        mToolbar,
                        this::isTwoColumnSettingsVisible,
                        multiColumnSettings,
                        containmentHelper,
                        mProfile,
                        this::updateFirstVisibleTitle,
                        mModalDialogSupplier,
                        /* shownInTab= */ true);

        // Multi column settings may have already created its view (in case of Activity
        // re-creation), so initialize the search coordinator's view if it exists.
        if (multiColumnSettings.getView() != null) {
            mSearchCoordinator.initializeSearchUi(savedInstanceState);
        } else {
            multiColumnSettings.setOnCreateViewRunnable(
                    () -> assumeNonNull(mSearchCoordinator).initializeSearchUi(savedInstanceState));
        }
        multiColumnSettings.addObserver(mSearchCoordinator);

        // Navigation asks the host whether search is open, so that pages opened from search stay
        // on the fragment back stack instead of moving the tab.
        mSettingsHostFragment.setSearchOpenSupplier(
                () -> mSearchCoordinator != null && mSearchCoordinator.isSearchOpen());
    }

    private void updateFirstVisibleTitle(int index) {
        MultiColumnTitleUpdater updater = assumeNonNull(mMultiColumnTitleUpdater);
        updater.closeSearch();
        updater.setFirstVisibleTitleIndex(index);
    }

    @Override
    public void onTitleUpdated() {
        updateNavigationIcon();
        updateOptionsMenu();
        updateBackPressState();
    }

    @Override
    public void onSlideStateUpdated(int newState) {
        updateNavigationIcon();
        updateOptionsMenu();
        updateBackPressState();
    }

    @Override
    public void onHeaderLayoutUpdated() {
        if (mSettingsHostFragment != null) {
            mSettingsHostFragment.updateContainmentForAttachedFragments();
        }
        updateNavigationIcon();
        updateOptionsMenu();
        updateBackPressState();
    }

    /**
     * Stops the toolbar title from positioning its text with a horizontal scroll offset.
     *
     * <p>A single-line {@link TextView} positions RTL text by scrolling a very wide layout, by an
     * offset that depends on the view's width. That offset goes stale when the side UI (vertical
     * tabs, side panel) resizes the view with an animation while the title changes, leaving the
     * title shifted and clipped. See crbug.com/597249934. Without horizontal scrolling no offset is
     * needed; the title is still limited to one line and ellipsized.
     */
    private static void disableTitleHorizontalScrolling(Toolbar toolbar) {
        TextView titleView = assumeNonNull(ToolbarUtils.getTitleTextView(toolbar));
        titleView.setHorizontallyScrolling(false);
    }

    private void updateOptionsMenu() {
        if (mToolbar != null) {
            SettingsMenuHelper.updateOptionsMenu(mToolbar, mActivity, this);
            if (mSearchCoordinator != null) {
                mSearchCoordinator.updateOptionsMenuVisibility();
            }
        }
    }

    private void updateNavigationIcon() {
        if (mToolbar != null) {
            // The layout must be updated at least once before isTwoColumnSettingsVisible() returns
            // the correct value.
            SettingsMenuHelper.updateNavigationIcon(
                    mToolbar,
                    mActivity,
                    /* shownInTab= */ true,
                    /* show= */ shouldShowNavigationIcon(),
                    isTwoColumnSettingsVisible(),
                    isMainSettingsVisible());
        }
    }

    private boolean shouldShowNavigationIcon() {
        return mSearchCoordinator == null || mSearchCoordinator.shouldShowNavigationIcon();
    }

    private boolean isMainSettingsVisible() {
        MultiColumnSettings multiColumnSettings = getMultiColumnSettings();
        // If MultiColumnSettings is attached, use it.
        if (multiColumnSettings != null) {
            return !multiColumnSettings.isLayoutOpen();
        }
        // Before MultiColumnSettings is created or attached, check if an initial deep-link
        // breadcrumb path exists. If not (or size <= 1), top-level main settings is being shown.
        return mInitialBreadcrumbPath == null
                || mInitialBreadcrumbPath.isEmpty()
                || mInitialBreadcrumbPath.size() <= 1;
    }

    @Override
    public NonNullObservableSupplier<Boolean> getHandleBackPressChangedSupplier() {
        return mBackPressStateSupplier;
    }

    @Override
    public @BackPressResult int handleBackPress() {
        if (mSearchCoordinator != null && mSearchCoordinator.handleBackAction()) {
            return BackPressResult.SUCCESS;
        }
        if (mMultiColumnTitleUpdater != null && mMultiColumnTitleUpdater.handleBackAction()) {
            return BackPressResult.SUCCESS;
        }
        MultiColumnSettings multiColumnSettings = getMultiColumnSettings();
        if (multiColumnSettings != null) {
            if (multiColumnSettings.getBackStackEntryCount() > 0) {
                multiColumnSettings.popBackStack();
                return BackPressResult.SUCCESS;
            }
            // When Url Navigation is enabled, the back press should not close the sliding
            // pane, instead the back press should route to the Chrome navigation stack (see
            // shouldNavigateUpOnBack()).
            // This keeps the UI in-sync with the Url, while keep compatibility with the
            // old navigation stack (e.g., still used for search results)
            if (!ChromeFeatureList.sSettingsInTabUrlNav.isEnabled()) {
                var slidingPane = multiColumnSettings.getSlidingPaneLayoutOrNull();
                if (slidingPane != null && slidingPane.isSlideable() && slidingPane.isOpen()) {
                    slidingPane.closePane();
                    return BackPressResult.SUCCESS;
                }
            }
        }
        if (mSettingsHostFragment != null && mSettingsHostFragment.isAttachedToActivity()) {
            if (mSettingsHostFragment.getBackStackEntryCount() > 0) {
                mSettingsHostFragment.popBackStack();
                return BackPressResult.SUCCESS;
            }
        }
        if (shouldNavigateUpOnBack()) {
            assumeNonNull(mSettingsNavigationDelegate).navigateUp();
            return BackPressResult.SUCCESS;
        }
        return BackPressResult.FAILURE;
    }

    /**
     * Returns whether a back press navigates up within settings rather than going back in the tab's
     * history.
     *
     * <p>With URL navigation, this is the case on a subpage in single-column layout, i.e. whenever
     * the toolbar shows a back button, which presses back. A subpage may have been opened directly
     * from outside settings, e.g. "Edit homepage" on the NTP, and going back in the tab's history
     * would then leave settings for the NTP rather than return to main settings, which is what the
     * user expects from a subpage that slid in over main settings. Elsewhere, e.g. in two-column
     * layout where main settings stays on screen, back presses go back in the tab's history.
     */
    private boolean shouldNavigateUpOnBack() {
        if (!ChromeFeatureList.sSettingsInTabUrlNav.isEnabled()
                || mSettingsNavigationDelegate == null) {
            return false;
        }
        MultiColumnSettings multiColumnSettings = getMultiColumnSettings();
        return multiColumnSettings != null
                && !multiColumnSettings.isTwoColumn()
                && multiColumnSettings.isLayoutOpen();
    }

    private void updateBackPressState() {
        boolean canHandle = false;
        if (mMultiColumnTitleUpdater != null && mMultiColumnTitleUpdater.isSearchOpen()) {
            canHandle = true;
        } else {
            MultiColumnSettings multiColumnSettings = getMultiColumnSettings();
            if (multiColumnSettings != null) {
                if (multiColumnSettings.getBackStackEntryCount() > 0) {
                    canHandle = true;
                } else if (!ChromeFeatureList.sSettingsInTabUrlNav.isEnabled()) {
                    // A back press should route through the Chrome navigation stack instead of
                    // handling the slidingPaneLayout to keep the contents in-sync with the Url.
                    var slidingPane = multiColumnSettings.getSlidingPaneLayoutOrNull();
                    if (slidingPane != null && slidingPane.isSlideable() && slidingPane.isOpen()) {
                        canHandle = true;
                    }
                } else {
                    canHandle = shouldNavigateUpOnBack();
                }
            } else if (mSettingsHostFragment != null
                    && mSettingsHostFragment.isAttachedToActivity()) {
                canHandle = mSettingsHostFragment.getBackStackEntryCount() > 0;
            }
        }
        mBackPressStateSupplier.set(canHandle);
    }

    /**
     * Moves {@link #mBackStackChangedListener} from {@code currentManager} to {@code newManager},
     * returning {@code newManager}.
     */
    private @Nullable FragmentManager updateBackStackChangedListener(
            @Nullable FragmentManager currentManager, @Nullable FragmentManager newManager) {
        if (currentManager == newManager) return currentManager;
        if (currentManager != null) {
            currentManager.removeOnBackStackChangedListener(mBackStackChangedListener);
        }
        if (newManager != null) {
            newManager.addOnBackStackChangedListener(mBackStackChangedListener);
        }
        return newManager;
    }

    /** Utility class to handle creating the title updater and deferred URL navigation. */
    private class TitleUpdaterLifecycleCallbacks
            extends FragmentManager.FragmentLifecycleCallbacks {
        @Override
        public void onFragmentViewCreated(
                FragmentManager fm, Fragment f, View v, @Nullable Bundle savedFragmentState) {
            if (!(f instanceof MultiColumnSettings multiColumnSettings)) return;

            // Ensure the MultiColumnSettings instance belongs to this tab's SettingsHostFragment
            // so we don't bind to fragments created for other settings tabs.
            if (mSettingsHostFragment == null
                    || mSettingsHostFragment.containsChild(multiColumnSettings)) {
                Bundle savedInstanceState = getSavedInstanceState();
                createMultiColumnTitleUpdater(multiColumnSettings, v, savedInstanceState);
                createSearchCoordinator(multiColumnSettings, savedInstanceState);
                multiColumnSettings.addObserver(SettingsPageFragmentDelegateImpl.this);
                mMultiColumnChildFragmentManager =
                        updateBackStackChangedListener(
                                mMultiColumnChildFragmentManager,
                                multiColumnSettings.getChildFragmentManagerOrNull());
                updateBackPressState();

                assert mTitleUpdaterLifecycleCallbacks == this;
                fm.unregisterFragmentLifecycleCallbacks(mTitleUpdaterLifecycleCallbacks);
                mTitleUpdaterLifecycleCallbacks = null;

                if (mPendingUrl != null) {
                    String pendingUrl = mPendingUrl;
                    mPendingUrl = null;
                    updateForUrl(pendingUrl);
                }
            }
        }
    }

    /**
     * Returns whether the given fragment is a settings detail fragment hosted by this tab's {@link
     * SettingsHostFragment} (i.e. excluding the host fragment and the multi-column container).
     */
    private boolean isSettingsDetailFragment(Fragment fragment) {
        if (mSettingsHostFragment == null
                || fragment == mSettingsHostFragment
                || fragment instanceof MultiColumnSettings) {
            return false;
        }
        return mSettingsHostFragment.containsFragment(fragment);
    }

    private void initEdgeToEdgeLifecycleCallbacks(FragmentManager fragmentManager) {
        mEdgeToEdgeLifecycleCallbacks =
                new FragmentManager.FragmentLifecycleCallbacks() {
                    @Override
                    public void onFragmentViewCreated(
                            FragmentManager fm,
                            Fragment f,
                            View v,
                            @Nullable Bundle savedInstanceState) {
                        if (!isSettingsDetailFragment(f)) {
                            return;
                        }
                        // Preferences have at most one RecyclerView, so finding the first one is
                        // sufficient.
                        RecyclerView recyclerView = findRecyclerView(v);
                        if (recyclerView != null) {
                            applyEdgeToEdgePadding(f, recyclerView);
                        }
                    }

                    @Override
                    public void onFragmentViewDestroyed(FragmentManager fm, Fragment f) {
                        @Nullable EdgeToEdgePadAdjuster adjuster =
                                mEdgeToEdgePadAdjusters.remove(f);
                        if (adjuster != null) {
                            adjuster.destroy();
                        }
                    }
                };
        fragmentManager.registerFragmentLifecycleCallbacks(
                mEdgeToEdgeLifecycleCallbacks, /* recursive= */ true);
    }

    private void applyEdgeToEdgePadding(Fragment fragment, RecyclerView recyclerView) {
        @Nullable EdgeToEdgePadAdjuster oldAdjuster = mEdgeToEdgePadAdjusters.remove(fragment);
        if (oldAdjuster != null) {
            oldAdjuster.destroy();
        }
        assert mEdgeToEdgePadAdjusterGenerator != null;
        @Nullable EdgeToEdgePadAdjuster adjuster =
                mEdgeToEdgePadAdjusterGenerator.apply(recyclerView);
        if (adjuster != null) {
            mEdgeToEdgePadAdjusters.put(fragment, adjuster);
        }
    }

    /**
     * Recursively attaches edge-to-edge pad adjusters to all settings detail fragments hosted under
     * the given fragment manager.
     */
    private void attachEdgeToEdgeAdjusters(@Nullable FragmentManager fragmentManager) {
        if (fragmentManager == null) return;

        for (Fragment fragment : fragmentManager.getFragments()) {
            if (fragment == null) continue;
            if (isSettingsDetailFragment(fragment)) {
                View view = fragment.getView();
                if (view != null) {
                    // Preferences have at most one RecyclerView, so finding the first one is
                    // sufficient.
                    RecyclerView recyclerView = findRecyclerView(view);
                    if (recyclerView != null) {
                        applyEdgeToEdgePadding(fragment, recyclerView);
                    }
                }
            }
            if (fragment.isAdded()) {
                attachEdgeToEdgeAdjusters(fragment.getChildFragmentManager());
            }
        }
    }

    /** Recursively searches the given view hierarchy for the first {@link RecyclerView}. */
    static @Nullable RecyclerView findRecyclerView(View view) {
        if (view instanceof RecyclerView recyclerView) {
            return recyclerView;
        }
        if (view instanceof ViewGroup viewGroup) {
            for (int i = 0; i < viewGroup.getChildCount(); i++) {
                RecyclerView found = findRecyclerView(viewGroup.getChildAt(i));
                if (found != null) {
                    return found;
                }
            }
        }
        return null;
    }

    Map<Fragment, EdgeToEdgePadAdjuster> getEdgeToEdgePadAdjustersForTesting() {
        return mEdgeToEdgePadAdjusters;
    }

    FragmentManager.@Nullable FragmentLifecycleCallbacks
            getEdgeToEdgeLifecycleCallbacksForTesting() {
        return mEdgeToEdgeLifecycleCallbacks;
    }
}
