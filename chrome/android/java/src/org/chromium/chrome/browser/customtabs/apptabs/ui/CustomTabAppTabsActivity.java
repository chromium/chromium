// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.apptabs.ui;

import static org.chromium.build.NullUtil.assertNonNull;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;

import androidx.activity.OnBackPressedCallback;
import androidx.annotation.VisibleForTesting;
import androidx.appcompat.app.AppCompatDelegate;
import androidx.core.view.ViewCompat;

import org.chromium.base.IntentUtils;
import org.chromium.base.Log;
import org.chromium.base.Promise;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.SnackbarActivity;
import org.chromium.chrome.browser.app.tabmodel.CustomTabAppTabModel;
import org.chromium.chrome.browser.app.tabmodel.CustomTabAppTabModelOrchestrator;
import org.chromium.chrome.browser.app.tabmodel.HeadlessBrowserControlsStateProvider;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.night_mode.NightModeStateProvider;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileTokenUtils;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.components.browser_ui.modaldialog.AppModalPresenter;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;

/**
 * Full-screen Tab Switcher for Tabbed Custom Tabs. Launched by a Custom Tab with {@link
 * Activity#startActivityForResult}, it shows the client app's tabs and returns the picked tab ID
 * (see {@link #getSelectedTabId}).
 */
@NullMarked
public class CustomTabAppTabsActivity extends SnackbarActivity {
    private static final String TAG = "CctTabSwitcher";

    private static final String EXTRA_CLIENT_PACKAGE_NAME =
            "org.chromium.chrome.browser.customtabs.apptabs.EXTRA_CLIENT_PACKAGE_NAME";

    private static final String EXTRA_ACCOUNT_ID =
            "org.chromium.chrome.browser.customtabs.apptabs.EXTRA_ACCOUNT_ID";

    @VisibleForTesting
    static final String EXTRA_CURRENT_TAB_ID =
            "org.chromium.chrome.browser.customtabs.apptabs.EXTRA_CURRENT_TAB_ID";

    private static final String EXTRA_IS_IN_NIGHT_MODE =
            "org.chromium.chrome.browser.customtabs.apptabs.EXTRA_IS_IN_NIGHT_MODE";

    @VisibleForTesting
    static final String EXTRA_SELECTED_TAB_ID =
            "org.chromium.chrome.browser.customtabs.apptabs.EXTRA_SELECTED_TAB_ID";

    private final CustomTabAppTabsMediator.Delegate mCoordinatorDelegate =
            new CustomTabAppTabsMediator.Delegate() {
                @Override
                public void onTabPicked(@TabId int tabId) {
                    finishWithResult(Activity.RESULT_OK, tabId);
                }

                @Override
                public void onDismissed() {
                    dismiss();
                }
            };

    private final LaunchedNightModeStateProvider mNightModeStateProvider =
            new LaunchedNightModeStateProvider();
    private @Nullable CustomTabAppTabsCoordinator mCoordinator;
    private @Nullable TabContentManager mTabContentManager;

    /**
     * Creates an {@link Intent} to launch the Tab Switcher.
     *
     * @param context The launching Custom Tab activity.
     * @param profile The Custom Tab's regular profile.
     * @param clientPackageName The package name of the Custom Tab's client app.
     * @param accountId The client app's account ID for Tabbed Custom Tabs, if any.
     * @param currentTabId The Custom Tab's current tab, highlighted in the switcher, or {@link
     *     Tab#INVALID_TAB_ID}.
     * @param isInNightMode Whether the Custom Tab is in night mode. The switcher matches it, since
     *     the embedder's color scheme may differ from the system's.
     */
    public static Intent createIntent(
            Context context,
            Profile profile,
            String clientPackageName,
            @Nullable String accountId,
            @TabId int currentTabId,
            boolean isInNightMode) {
        Intent intent = new Intent(context, CustomTabAppTabsActivity.class);
        ProfileTokenUtils.addProfileToIntent(profile, intent);
        intent.putExtra(EXTRA_CLIENT_PACKAGE_NAME, clientPackageName);
        intent.putExtra(EXTRA_ACCOUNT_ID, accountId);
        intent.putExtra(EXTRA_CURRENT_TAB_ID, currentTabId);
        intent.putExtra(EXTRA_IS_IN_NIGHT_MODE, isInNightMode);
        return intent;
    }

    /**
     * Returns the tab ID picked in the Tab Switcher, or {@link Tab#INVALID_TAB_ID} if the user
     * closed it without picking a tab.
     */
    public static @TabId int getSelectedTabId(int resultCode, @Nullable Intent data) {
        if (resultCode != Activity.RESULT_OK || data == null) return Tab.INVALID_TAB_ID;
        return IntentUtils.safeGetIntExtra(data, EXTRA_SELECTED_TAB_ID, Tab.INVALID_TAB_ID);
    }

    @Override
    protected boolean shouldApplyNtpThemeCustomization() {
        // Like Custom Tabs, don't tint with Chrome's New Tab Page theme.
        return false;
    }

    @Override
    protected ModalDialogManager createModalDialogManager() {
        // TabListEditorCoordinator requires a ModalDialogManager; the base activity has none.
        return new ModalDialogManager(new AppModalPresenter(this), ModalDialogType.APP);
    }

    @Override
    protected NightModeStateProvider createNightModeStateProvider() {
        return mNightModeStateProvider;
    }

    @Override
    protected void initializeNightModeStateProvider() {
        mNightModeStateProvider.initialize(
                getDelegate(),
                IntentUtils.safeGetBooleanExtra(getIntent(), EXTRA_IS_IN_NIGHT_MODE, false));
    }

    @Override
    protected void onProfileAvailable(Profile profile) {
        super.onProfileAvailable(profile);
        getOnBackPressedDispatcher()
                .addCallback(
                        this,
                        new OnBackPressedCallback(/* enabled= */ true) {
                            @Override
                            public void handleOnBackPressed() {
                                if (mCoordinator == null || !mCoordinator.handleBackPressed()) {
                                    dismiss();
                                }
                            }
                        });

        String clientPackageName =
                IntentUtils.safeGetStringExtra(getIntent(), EXTRA_CLIENT_PACKAGE_NAME);
        String accountId = IntentUtils.safeGetStringExtra(getIntent(), EXTRA_ACCOUNT_ID);
        CustomTabAppTabModelOrchestrator orchestrator =
                clientPackageName == null ? null : getOrchestrator(clientPackageName, accountId);
        if (orchestrator == null) {
            dismiss();
            return;
        }

        @TabId
        int currentTabId =
                IntentUtils.safeGetIntExtra(getIntent(), EXTRA_CURRENT_TAB_ID, Tab.INVALID_TAB_ID);
        Promise<CustomTabAppTabModel> tabModelPromise;
        try {
            tabModelPromise =
                    orchestrator.createTabModel(() -> isFinishing() || isDestroyed(), currentTabId);
        } catch (IllegalStateException e) {
            Log.w(TAG, "Custom Tab state is not ready: %s", e.getMessage());
            dismiss();
            return;
        }
        // Do not drop the Promise with a CallbackController: a late model owns frozen Tabs and
        // must be destroyed.
        tabModelPromise.then(this::onTabModelReady);
    }

    private void onTabModelReady(CustomTabAppTabModel model) {
        if (isFinishing() || isDestroyed()) {
            // Don't finish() here: a destroyed instance shares its token with a recreated one.
            model.destroy();
            return;
        }
        if (model.isDestroyed()) {
            // The orchestrator was torn down while loading.
            dismiss();
            return;
        }
        CustomTabAppTabsCoordinator coordinator = createCoordinator(model, mCoordinatorDelegate);
        mCoordinator = coordinator;
        setContentView(coordinator.getView());
        // The content view is set after the first inset pass (the model loads asynchronously), so
        // ask for insets again; otherwise the switcher draws under the status and navigation bars.
        ViewCompat.requestApplyInsets(getWindow().getDecorView());
        coordinator.show();
    }

    @VisibleForTesting
    protected @Nullable CustomTabAppTabModelOrchestrator getOrchestrator(
            String clientPackageName, @Nullable String accountId) {
        return CustomTabAppTabModelOrchestrator.getInstanceForPackage(clientPackageName, accountId);
    }

    @VisibleForTesting
    protected CustomTabAppTabsCoordinator createCoordinator(
            CustomTabAppTabModel model, CustomTabAppTabsMediator.Delegate delegate) {
        TabContentManager tabContentManager =
                new TabContentManager(
                        this,
                        new HeadlessBrowserControlsStateProvider(),
                        /* snapshotsEnabled= */ true,
                        model::getTabById,
                        TabWindowManagerSingleton.getInstance());
        tabContentManager.initWithNative();
        mTabContentManager = tabContentManager;
        return new CustomTabAppTabsCoordinator(
                this,
                getSnackbarManager(),
                assertNonNull(getModalDialogManager()),
                getEdgeToEdgeSupplier(),
                tabContentManager,
                model,
                delegate);
    }

    private void dismiss() {
        finishWithResult(Activity.RESULT_CANCELED, Tab.INVALID_TAB_ID);
    }

    private void finishWithResult(int resultCode, @TabId int tabId) {
        if (isFinishing() || isDestroyed()) return;
        // Destroy the snapshot (and the frozen Tabs it owns) before the Custom Tab receives the
        // result and switches to the picked tab.
        destroyCoordinator();
        setResult(resultCode, new Intent().putExtra(EXTRA_SELECTED_TAB_ID, tabId));
        finish();
    }

    @Override
    protected void onDestroy() {
        destroyCoordinator();
        super.onDestroy();
    }

    private void destroyCoordinator() {
        if (mCoordinator != null) {
            mCoordinator.destroy();
            mCoordinator = null;
        }
        if (mTabContentManager != null) {
            mTabContentManager.destroy();
            mTabContentManager = null;
        }
    }

    /** Night mode state fixed at launch to match the launching Custom Tab. */
    private static class LaunchedNightModeStateProvider implements NightModeStateProvider {
        private boolean mIsInNightMode;

        void initialize(AppCompatDelegate delegate, boolean isInNightMode) {
            mIsInNightMode = isInNightMode;
            delegate.setLocalNightMode(
                    isInNightMode
                            ? AppCompatDelegate.MODE_NIGHT_YES
                            : AppCompatDelegate.MODE_NIGHT_NO);
        }

        @Override
        public boolean isInNightMode() {
            return mIsInNightMode;
        }

        @Override
        public void addObserver(Observer observer) {}

        @Override
        public void removeObserver(Observer observer) {}

        @Override
        public boolean shouldOverrideConfiguration() {
            // The state is only known in onCreate(), after attachBaseContext().
            return false;
        }
    }
}
