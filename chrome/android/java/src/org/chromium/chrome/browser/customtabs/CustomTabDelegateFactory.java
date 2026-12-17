// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.url_constants.UrlConstantResolver.getOriginalNativeNtpUrl;

import android.Manifest;
import android.app.Activity;
import android.app.ActivityOptions;
import android.content.ActivityNotFoundException;
import android.content.ComponentName;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.graphics.Rect;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.text.TextUtils;

import androidx.annotation.VisibleForTesting;
import androidx.browser.trusted.TrustedWebActivityIntentBuilder;

import org.chromium.base.ApiCompatibilityUtils;
import org.chromium.base.CallbackUtils;
import org.chromium.base.Log;
import org.chromium.base.PackageManagerUtils;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.blink.mojom.DisplayMode;
import org.chromium.blink.mojom.DisplayMode.EnumType;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.app.tab_activity_glue.ActivityTabWebContentsDelegateAndroid;
import org.chromium.chrome.browser.app.tab_activity_glue.ReparentingTask;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider.CustomTabsUiType;
import org.chromium.chrome.browser.browserservices.intents.WebApkExtras;
import org.chromium.chrome.browser.browserservices.intents.WebappExtras;
import org.chromium.chrome.browser.browserservices.permissiondelegation.InstalledWebappPermissionManager;
import org.chromium.chrome.browser.browserservices.ui.controller.AuthTabVerifier;
import org.chromium.chrome.browser.browserservices.ui.controller.Verifier;
import org.chromium.chrome.browser.compositor.CompositorViewHolder;
import org.chromium.chrome.browser.contextmenu.ChromeContextMenuPopulator;
import org.chromium.chrome.browser.contextmenu.ChromeContextMenuPopulatorFactory;
import org.chromium.chrome.browser.ephemeraltab.EphemeralTabCoordinator;
import org.chromium.chrome.browser.externalnav.ExternalNavigationDelegateImpl;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.fullscreen.BrowserControlsManager;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.init.ChromeActivityNativeDelegate;
import org.chromium.chrome.browser.native_page.NativePageFactory;
import org.chromium.chrome.browser.pdf.PdfInfo;
import org.chromium.chrome.browser.printing.PrintingDelegate;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabAssociatedApp;
import org.chromium.chrome.browser.tab.TabContextMenuItemDelegate;
import org.chromium.chrome.browser.tab.TabDelegateFactory;
import org.chromium.chrome.browser.tab.TabStateBrowserControlsVisibilityDelegate;
import org.chromium.chrome.browser.tab.TabWebContentsDelegateAndroid;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelType;
import org.chromium.chrome.browser.ui.ExclusiveAccessManager;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.native_page.NativePage;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager;
import org.chromium.components.browser_ui.util.BrowserControlsVisibilityDelegate;
import org.chromium.components.browser_ui.util.ComposedBrowserControlsVisibilityDelegate;
import org.chromium.components.embedder_support.contextmenu.ContextMenuPopulatorFactory;
import org.chromium.components.embedder_support.delegate.WebContentsDelegateAndroid;
import org.chromium.components.embedder_support.util.Origin;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.external_intents.ExternalNavigationHandler;
import org.chromium.components.external_intents.ExternalNavigationParams;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.url.GURL;
import org.chromium.webapk.lib.common.WebApkConstants;

import java.util.List;
import java.util.function.Supplier;

/**
 * A {@link TabDelegateFactory} class to be used in all {@link Tab} owned by a {@link
 * CustomTabActivity}.
 */
@NullMarked
public class CustomTabDelegateFactory implements TabDelegateFactory {
    @VisibleForTesting static final int MIN_SHELL_APK_VERSION_BRING_TO_FRONT = 189;
    @VisibleForTesting static final int MIN_SHELL_APK_VERSION_TRANSPARENT_BRING_TO_FRONT = 203;

    /** A custom external navigation delegate that forbids the intent picker from showing up. */
    static class CustomTabNavigationDelegate extends ExternalNavigationDelegateImpl {
        private static final String TAG = "customtabs";
        private final @Nullable String mClientPackageName;
        private final Verifier mVerifier;
        private final @ActivityType int mActivityType;
        private final @Nullable BrowserServicesIntentDataProvider mIntentDataProvider;
        private final @Nullable AuthTabVerifier mAuthTabVerifier;

        /** Constructs a new instance of {@link CustomTabNavigationDelegate}. */
        CustomTabNavigationDelegate(
                Tab tab,
                Verifier verifier,
                @ActivityType int activityType,
                @Nullable BrowserServicesIntentDataProvider intentDataProvider,
                @Nullable AuthTabVerifier authTabVerifier) {
            super(tab);
            mClientPackageName = TabAssociatedApp.getAppId(tab);
            mVerifier = verifier;
            mActivityType = activityType;
            mIntentDataProvider = intentDataProvider;
            mAuthTabVerifier = authTabVerifier;
        }

        @Override
        public void setPackageForTrustedCallingApp(Intent intent) {
            assert !TextUtils.isEmpty(mClientPackageName);
            intent.setPackage(mClientPackageName);
        }

        @Override
        public boolean shouldAvoidDisambiguationDialog(GURL intentDataUrl) {
            // Don't show the disambiguation dialog if Chrome could handle the intent.
            return UrlUtilities.isAcceptedScheme(intentDataUrl);
        }

        @Override
        public boolean isForTrustedCallingApp(Supplier<List<ResolveInfo>> resolveInfoSupplier) {
            if (TextUtils.isEmpty(mClientPackageName)) return false;

            return ExternalNavigationHandler.resolveInfoContainsPackage(
                    resolveInfoSupplier.get(), mClientPackageName);
        }

        @Override
        public boolean shouldDisableExternalIntentRequestsForUrl(
                ExternalNavigationParams params, Intent intent) {
            if (shouldSelfNavigationLaunchAsMultipleTask(params)) {
                return false;
            }

            // TODO(crbug.com/40549331): Migrate verifier hierarchy to GURL.
            boolean isUrlInVerifiedScope =
                    mVerifier != null && mVerifier.isUrlInVerifiedScope(params.getUrl().getSpec());

            // http://crbug.com/40485189 : Do not forward URL requests to external intents for URLs
            // within the Webapp/TWA's scope.
            return isUrlInVerifiedScope;
        }

        @Override
        public boolean isUrlInPwaScope(GURL url) {
            if (mVerifier == null || !mVerifier.isUrlInVerifiedScope(url.getSpec())) {
                return false;
            }
            if (mActivityType == ActivityType.TRUSTED_WEB_ACTIVITY) {
                // Intentionally narrower than shouldDisableExternalIntentRequestsForUrl() and
                // shouldSelfNavigationLaunchAsMultipleTask(), which stay at origin-level
                // verification to avoid per-navigation PackageManager IPC and preserve same-tab
                // TWA behavior (crbug.com/40485189). isUrlInPwaScope() is only queried for
                // initial navigations in new tabs in desktop windowing mode.
                return canTwaPackageHandleUrl(url);
            }
            return true;
        }

        /**
         * Returns whether the TWA package declares an enabled, specialized {@code ACTION_VIEW} +
         * {@code CATEGORY_BROWSABLE} intent-filter matching {@code url}. This aligns TWA
         * reparenting scope with link-handling filters (matching {@code
         * PermissionUpdater#appHandlesBrowsableIntent}); launcher-only TWAs and unfiltered
         * additional trusted origins therefore fall back to opening new tabs in the browser.
         */
        private boolean canTwaPackageHandleUrl(GURL url) {
            // Use mIntentDataProvider rather than mClientPackageName (TabAssociatedApp), which is
            // null on newly created window.open() / target="_blank" child tabs.
            String twaPackageName =
                    mIntentDataProvider != null ? mIntentDataProvider.getClientPackageName() : null;
            if (TextUtils.isEmpty(twaPackageName)) return false;

            Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(url.getSpec()));
            intent.addCategory(Intent.CATEGORY_BROWSABLE);
            intent.setPackage(twaPackageName);
            List<ResolveInfo> resolveInfos =
                    PackageManagerUtils.queryIntentActivities(
                            intent,
                            PackageManager.GET_RESOLVED_FILTER | PackageManager.MATCH_DEFAULT_ONLY);
            return ExternalNavigationHandler.isPackageSpecializedHandler(
                    twaPackageName, resolveInfos);
        }

        @Override
        public void reparentTabToSamePwa() {
            if (mIntentDataProvider != null && mIntentDataProvider.getIntent() != null) {
                Intent intent = new Intent(mIntentDataProvider.getIntent());
                intent.removeExtra(TrustedWebActivityIntentBuilder.EXTRA_SPLASH_SCREEN_PARAMS);
                CustomTabResumeManager.clearResumptionExtras(intent);
                intent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
                intent.putExtra(IntentHandler.EXTRA_SKIP_LOAD_ON_REPARENTING, true);
                ReparentingTask.from(getTab()).begin(getAvailableContext(), intent, null, null);
            }
        }

        @Override
        public boolean shouldSelfNavigationLaunchAsMultipleTask(ExternalNavigationParams params) {
            boolean isUrlInVerifiedScope =
                    mVerifier != null && mVerifier.isUrlInVerifiedScope(params.getUrl().getSpec());

            if (isUrlInVerifiedScope && shouldLaunchNewWindow(params) && params.isTabInPWA()) {
                return true;
            }

            // Launch Handler Web API requires for an app to be opened in multiple instances. The
            // logic to achieve this is defined in the Android app layer and an intent must be
            // generated even if the same activity could handle the navigation.
            WebContents webContents = getWebContents();
            if (webContents != null
                    && !webContents.hasOpener()
                    && params.isTabInPWA()
                    && params.isInitialNavigationInFrame()
                    && wasTabLaunchedFromLinkCreatingNewForegroundTab()
                    && isUrlInVerifiedScope) {
                return true;
            }

            return false;
        }

        @Override
        public boolean shouldDisableAllExternalIntents() {
            return false;
        }

        @Override
        public boolean shouldReturnAsActivityResult(GURL url) {
            if (mActivityType != ActivityType.AUTH_TAB) return false;

            var authTabVerifier = assumeNonNull(mAuthTabVerifier);
            return authTabVerifier.isCustomScheme(url)
                    || authTabVerifier.shouldRedirectHttpsAuthUrl(url);
        }

        @Override
        public void returnAsActivityResult(GURL url) {
            assert mIntentDataProvider != null;
            assert mIntentDataProvider.isAuthTab();
            assumeNonNull(mAuthTabVerifier).returnAsActivityResult(url);
        }

        @Override
        public boolean allowExternalNavigationForHttpProtocols(
                GURL url, Supplier<List<ResolveInfo>> resolveInfoSupplier) {
            return true;
        }

        public void resumeDelayedVerificationForTesting() {
            assumeNonNull(mAuthTabVerifier).onFinishNativeInitialization();
        }
    }

    private static class CustomTabWebContentsDelegate
            extends ActivityTabWebContentsDelegateAndroid {
        private static final String TAG = "CustomTabWebContentsDelegate";
        private static final String TWA_FOCUS_ACTIVITY_CLASS_NAME =
                "com.google.androidbrowserhelper.trusted.FocusActivity";

        private final @Nullable Activity mActivity;
        private final @ActivityType int mActivityType;
        private final @Nullable String mWebApkScopeUrl;
        private final @Nullable BrowserServicesIntentDataProvider mIntentDataProvider;
        private final @DisplayMode.EnumType int mDisplayMode;
        private final boolean mShouldEnableEmbeddedMediaExperience;
        private final Supplier<Boolean> mHeaderControlsVisibilitySupplier;
        private final Supplier<Boolean> mHeaderAsOverlaySupplier;
        private final @Nullable DesktopWindowStateManager mDesktopWindowStateManager;

        /** See {@link TabWebContentsDelegateAndroid}. */
        public CustomTabWebContentsDelegate(
                Tab tab,
                Activity activity,
                @ActivityType int activityType,
                @Nullable String webApkScopeUrl,
                @Nullable BrowserServicesIntentDataProvider intentDataProvider,
                @EnumType int displayMode,
                boolean shouldEnableEmbeddedMediaExperience,
                ChromeActivityNativeDelegate chromeActivityNativeDelegate,
                boolean isCustomTab,
                BrowserControlsStateProvider browserControlsStateProvider,
                FullscreenManager fullscreenManager,
                TabCreatorManager tabCreatorManager,
                Supplier<@Nullable TabModelSelector> tabModelSelectorSupplier,
                Supplier<@Nullable CompositorViewHolder> compositorViewHolderSupplier,
                Supplier<@Nullable ModalDialogManager> modalDialogManagerSupplier,
                Supplier<SnackbarManager> snackbarManagerSupplier,
                Supplier<Boolean> headerControlsVisibilitySupplier,
                Supplier<Boolean> headerAsOverlaySupplier,
                @Nullable ExclusiveAccessManager exclusiveAccessManager,
                @Nullable DesktopWindowStateManager desktopWindowStateManager) {
            super(
                    tab,
                    activity,
                    chromeActivityNativeDelegate,
                    isCustomTab,
                    browserControlsStateProvider,
                    fullscreenManager,
                    tabCreatorManager,
                    tabModelSelectorSupplier,
                    compositorViewHolderSupplier,
                    modalDialogManagerSupplier,
                    snackbarManagerSupplier,
                    exclusiveAccessManager);
            mActivity = activity;
            mActivityType = activityType;
            mWebApkScopeUrl = webApkScopeUrl;
            mIntentDataProvider = intentDataProvider;
            mDisplayMode = displayMode;
            mShouldEnableEmbeddedMediaExperience = shouldEnableEmbeddedMediaExperience;
            mHeaderControlsVisibilitySupplier = headerControlsVisibilitySupplier;
            mHeaderAsOverlaySupplier = headerAsOverlaySupplier;
            mDesktopWindowStateManager = desktopWindowStateManager;
        }

        @Override
        public boolean shouldResumeRequestsForCreatedWindow() {
            return true;
        }

        @Override
        protected void bringActivityToForeground() {
            assert mActivity != null;

            if (ChromeFeatureList.sUseAppTaskForCustomTabActivation.isEnabled()) {
                if (tryBringingWebApkToForeground()) return;
                if (tryBringingTwaToForeground()) return;
            }

            // Fallback for when the flag is disabled, or when starting the client activity fails.
            // Note on the fallback path: Calling moveTaskToFront() directly from the host browser
            // works reliably to restore occluded/covered windows, but cannot restore minimized
            // windows due to Android's Background Activity Launch (BAL) restrictions. Full
            // minimization support requires the client app (such as a TWA) to properly configure
            // its manifest with REORDER_TASKS permission and a valid taskAffinity.
            // TODO(crbug.com/555937489): Some 1P TWA configs are pending uprev to declare
            // REORDER_TASKS and valid taskAffinity.
            ApiCompatibilityUtils.moveTaskToFront(mActivity, mActivity.getTaskId(), 0);
        }

        @Override
        protected boolean shouldEnableEmbeddedMediaExperience() {
            return mShouldEnableEmbeddedMediaExperience;
        }

        @Override
        public boolean isTrustedWebActivity(WebContents webContents) {
            // Note that `shouldIgnore` simply checks if `webContents` has an origin that the TWA
            // considers to be trusted.  This is a weaker check than `verify()`, but is also
            // synchronous.  For now, this is a good trade since we're only used for deciding if
            // unmuted autoplay should be allowed without a user gesture.
            GURL url = webContents.getLastCommittedUrl();
            return url != null
                    && mIntentDataProvider != null
                    && mIntentDataProvider.isTrustedWebActivity()
                    && assumeNonNull(mIntentDataProvider.getAllTrustedWebActivityOrigins())
                            .contains(Origin.create(url.getSpec()));
        }

        @Override
        public @DisplayMode.EnumType int getDisplayMode() {
            if (isFullscreen()) {
                return DisplayMode.FULLSCREEN;
            }

            // A page using `window-controls-overlay` and `minimal-ui` display modes expects certain
            // UI features to be in the web app header. If these features cannot be rendred for
            // whatever reason (e.g. desktop window is too small) then it is not accurate to set the
            // `display-mode` media query to these display modes.

            // If the manifest display mode is `minimal-ui` but the minimal UI controls
            // (back/refresh) are not actually rendered, then it is more accurate to to say the page
            // is being rendered in `standalone` mode.
            if (mDisplayMode == DisplayMode.MINIMAL_UI
                    && !mHeaderControlsVisibilitySupplier.get()) {
                return DisplayMode.STANDALONE;
            }

            // If the manifest display mode is `window-controls-overlay` but the web app header is
            // not being rendered as an overaly, then it is more accurate to to say the page is
            // being rendered in `standalone` mode.
            if (mDisplayMode == DisplayMode.WINDOW_CONTROLS_OVERLAY
                    && !mHeaderAsOverlaySupplier.get()) {
                return DisplayMode.STANDALONE;
            }

            return mDisplayMode;
        }

        @Override
        protected @Nullable String getManifestScope() {
            return mWebApkScopeUrl;
        }

        @Override
        public boolean canShowAppBanners() {
            return mActivityType == ActivityType.CUSTOM_TAB;
        }

        @Override
        protected boolean isInstalledWebappDelegateGeolocation() {
            if ((mActivity instanceof CustomTabActivity cctActivity) && cctActivity.isInTwaMode()) {
                // Whether the corresponding TWA client app enrolled in location delegation.
                return InstalledWebappPermissionManager.hasAndroidLocationPermission(
                                cctActivity.getTwaPackage())
                        != null;
            }
            return false;
        }

        @Override
        protected boolean isPopup() {
            return assumeNonNull(mIntentDataProvider).getUiType() == CustomTabsUiType.POPUP;
        }

        @Override
        public void nonDraggableRegionsChanged(List<Rect> regions) {
            if (mDesktopWindowStateManager != null) {
                mDesktopWindowStateManager.updateSystemGestureExclusionRects(regions);
            }
        }

        /**
         * Tries to restore a minimized WebAPK activity to the foreground by starting its launcher
         * activity ({@link WebApkConstants#WEBAPK_TRANSPARENT_LAUNCHER_ACTIVITY_CLASS_NAME} on
         * shells 203+, {@link WebApkConstants#WEBAPK_OPAQUE_MAIN_ACTIVITY_CLASS_NAME} on shells
         * 189-202) with the {@link WebApkConstants#EXTRA_BRING_TO_FRONT} instruction.
         *
         * <p>This acts as a bypass for Background Activity Launch (BAL) restrictions where
         * moveTaskToFront() is blocked if the host browser is in the background.
         *
         * @return true if the WebAPK activity start was successfully triggered, false otherwise.
         */
        private boolean tryBringingWebApkToForeground() {
            if (mActivity == null
                    || mIntentDataProvider == null
                    || !mIntentDataProvider.isWebApkActivity()) {
                return false;
            }

            // Only WebAPKs launched in the WebAPK's own task (SameTaskWebApkActivity) can be
            // restored by starting a shell activity; ARC/ChromeOS and non-H2O WebappActivities run
            // in Chrome's task and must fall back to moveTaskToFront().
            WebApkExtras webApkExtras = mIntentDataProvider.getWebApkExtras();
            if (webApkExtras == null || !webApkExtras.isSplashProvidedByWebApk) return false;

            String webApkPackageName = webApkExtras.webApkPackageName;
            if (TextUtils.isEmpty(webApkPackageName)) return false;

            // Shells before 189 lack REORDER_TASKS and EXTRA_BRING_TO_FRONT handling; starting
            // H2OOpaqueMainActivity would launch singleTask SplashActivity and clear
            // SameTaskWebApkActivity.
            if (webApkExtras.shellApkVersion < MIN_SHELL_APK_VERSION_BRING_TO_FRONT) return false;

            // TODO(crbug.com/512117951): This extra hoop of launching an activity in the target
            // task and then calling moveTaskToFront() internally is a workaround for an Android OS
            // bug where startActivity() (even with FLAG_ACTIVITY_REORDER_TO_FRONT) fails to
            // foreground an occluded task. Once crbug.com/512117951 is addressed, we should be able
            // to simplify this and rely on the OS to correctly foreground the task via
            // startActivity().
            // Shell APK 200+ made @style/SplashTheme (used by H2OOpaqueMainActivity) opaque on
            // Android S+. Route bring-to-front intents to H2OTransparentLauncherActivity on shells
            // 203+ so restoring an existing task stays transparent, while keeping
            // H2OOpaqueMainActivity for shells 189-202 whose TransparentLauncherActivity did
            // not handle EXTRA_BRING_TO_FRONT.
            boolean useTransparentLauncher =
                    webApkExtras.shellApkVersion
                            >= MIN_SHELL_APK_VERSION_TRANSPARENT_BRING_TO_FRONT;
            String targetActivityClassName =
                    useTransparentLauncher
                            ? WebApkConstants.WEBAPK_TRANSPARENT_LAUNCHER_ACTIVITY_CLASS_NAME
                            : WebApkConstants.WEBAPK_OPAQUE_MAIN_ACTIVITY_CLASS_NAME;
            Intent intent =
                    useTransparentLauncher
                            ? new Intent(WebApkConstants.ACTION_BRING_TO_FRONT)
                            : new Intent();
            intent.setComponent(new ComponentName(webApkPackageName, targetActivityClassName));
            intent.putExtra(WebApkConstants.EXTRA_BRING_TO_FRONT, /* bringToFront= */ true);
            intent.addFlags(
                    Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_EXCLUDE_FROM_RECENTS);
            Bundle options = null;
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
                options = ActivityOptions.makeBasic().setShareIdentityEnabled(true).toBundle();
            }
            try {
                mActivity.startActivity(intent, options);
                return true;
            } catch (ActivityNotFoundException | SecurityException e) {
                Log.e(TAG, "Failed to start WebAPK activity via startActivity", e);
            }

            return false;
        }

        /**
         * Tries to restore a minimized TWA activity to the foreground by starting its
         * FocusActivity.
         *
         * <p>This acts as a bypass for Background Activity Launch (BAL) restrictions where
         * moveTaskToFront() is blocked if the host browser is in the background.
         *
         * @return true if the TWA activity start was successfully triggered, false otherwise.
         */
        private boolean tryBringingTwaToForeground() {
            if (mActivity == null || mIntentDataProvider == null) return false;
            if (!mIntentDataProvider.isTrustedWebActivity()) return false;

            String twaPackageName = mIntentDataProvider.getClientPackageName();
            if (TextUtils.isEmpty(twaPackageName)) return false;

            PackageManager packageManager = mActivity.getPackageManager();
            if (packageManager != null) {
                // FocusActivity requires REORDER_TASKS to invoke moveTaskToFront().
                if (packageManager.checkPermission(
                                Manifest.permission.REORDER_TASKS, twaPackageName)
                        != PackageManager.PERMISSION_GRANTED) {
                    Log.w(
                            TAG,
                            "TWA package %s lacks REORDER_TASKS permission; skipping"
                                    + " FocusActivity.",
                            twaPackageName);
                    return false;
                }

                // If taskAffinity is empty (e.g. android:taskAffinity=""), FocusActivity
                // launches in a separate task and cannot bring the TWA task to front.
                Intent resolveIntent = new Intent();
                resolveIntent.setComponent(
                        new ComponentName(twaPackageName, TWA_FOCUS_ACTIVITY_CLASS_NAME));
                ResolveInfo resolveInfo = packageManager.resolveActivity(resolveIntent, 0);
                if (resolveInfo == null || resolveInfo.activityInfo == null) {
                    Log.w(TAG, "FocusActivity not found in %s; skipping.", twaPackageName);
                    return false;
                }
                if (TextUtils.isEmpty(resolveInfo.activityInfo.taskAffinity)) {
                    Log.w(
                            TAG,
                            "FocusActivity in %s has empty taskAffinity; skipping.",
                            twaPackageName);
                    return false;
                }
            }

            Intent intent = new Intent();
            intent.setComponent(new ComponentName(twaPackageName, TWA_FOCUS_ACTIVITY_CLASS_NAME));
            intent.addFlags(
                    Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_EXCLUDE_FROM_RECENTS);
            try {
                mActivity.startActivity(intent);
                return true;
            } catch (ActivityNotFoundException | SecurityException e) {
                Log.e(TAG, "Failed to start TWA FocusActivity via startActivity", e);
            }

            return false;
        }
    }

    private final Activity mActivity;
    private final boolean mShouldHideBrowserControls;
    private final boolean mIsOpenedByChrome;
    private final @ActivityType int mActivityType;
    private final @Nullable String mWebApkScopeUrl;
    private final @Nullable BrowserServicesIntentDataProvider mIntentDataProvider;
    private final @DisplayMode.EnumType int mDisplayMode;
    private final boolean mShouldEnableEmbeddedMediaExperience;
    private final BrowserControlsVisibilityDelegate mBrowserStateVisibilityDelegate;
    private final Verifier mVerifier;
    private final ChromeActivityNativeDelegate mChromeActivityNativeDelegate;
    private final BrowserControlsStateProvider mBrowserControlsStateProvider;
    private final FullscreenManager mFullscreenManager;
    private final TabCreatorManager mTabCreatorManager;
    private final BrowserControlsManager mBrowserControlsManager;
    private final Supplier<@Nullable TabModelSelector> mTabModelSelectorSupplier;
    private final Supplier<@Nullable CompositorViewHolder> mCompositorViewHolderSupplier;
    private final Supplier<@Nullable ModalDialogManager> mModalDialogManagerSupplier;
    // Should only be used after inflation.
    private final Supplier<SnackbarManager> mSnackbarManager;
    private final Supplier<@Nullable ShareDelegate> mShareDelegateSupplier;
    // Should only be used after inflation.
    private final Supplier<@Nullable BottomSheetController> mBottomSheetController;
    private final @Nullable AuthTabVerifier mAuthTabVerifier;
    private final boolean mContextMenuEnabled;
    private final Supplier<Boolean> mHeaderControlsVisibilitySupplier;
    private final Supplier<Boolean> mHeaderAsOverlaySupplier;

    private @Nullable TabWebContentsDelegateAndroid mWebContentsDelegateAndroid;
    private @Nullable ExternalNavigationDelegateImpl mNavigationDelegate;
    private @Nullable Supplier<@Nullable EphemeralTabCoordinator> mEphemeralTabCoordinatorSupplier;
    private final @Nullable ExclusiveAccessManager mExclusiveAccessManager;
    private final @Nullable DesktopWindowStateManager mDesktopWindowStateManager;

    /**
     * @param activity {@link Activity} instance.
     * @param shouldHideBrowserControls Whether or not the browser controls may auto-hide.
     * @param isOpenedByChrome Whether the CustomTab was originally opened by Chrome.
     * @param webApkScopeUrl The URL of the WebAPK web manifest scope. Null if the delegate is not
     *     for a WebAPK.
     * @param intentDataProvider Used to verify if an origin is trusted for TWAs.
     * @param displayMode The activity's display mode.
     * @param shouldEnableEmbeddedMediaExperience Whether embedded media experience is enabled.
     * @param visibilityDelegate The delegate that handles browser control visibility associated
     *     with browser actions (as opposed to tab state).
     * @param authUtils To determine whether apps are Google signed.
     * @param verifier Decides how to handle navigation to a new URL.
     * @param chromeActivityNativeDelegate Delegate for native initialziation.
     * @param browserControlsStateProvider Provides state of the browser controls.
     * @param fullscreenManager Manages the fullscreen state.
     * @param tabCreatorManager Manages the tab creators.
     * @param tabModelSelectorSupplier Supplies the tab model selector.
     * @param compositorViewHolderSupplier Supplies the compositor view holder.
     * @param modalDialogManagerSupplier Supplies the modal dialogManager.
     * @param snackbarManager Manages the snackbar.
     * @param shareDelegateSupplier Supplies the share delegate.
     * @param activityType The type of the current activity.
     * @param bottomSheetController Controls the bottom sheet.
     * @param contextMenuEnabled Whether the context menu will be enabled.
     * @param browserControlsManager Manages the browser controls.
     * @param exclusiveAccessManager The fullscreen, pointer and keyboard lock controller
     */
    public CustomTabDelegateFactory(
            Activity activity,
            @Nullable BrowserServicesIntentDataProvider intentDataProvider,
            BrowserControlsVisibilityDelegate visibilityDelegate,
            Verifier verifier,
            ChromeActivityNativeDelegate chromeActivityNativeDelegate,
            BrowserControlsStateProvider browserControlsStateProvider,
            FullscreenManager fullscreenManager,
            TabCreatorManager tabCreatorManager,
            Supplier<@Nullable TabModelSelector> tabModelSelectorSupplier,
            Supplier<@Nullable CompositorViewHolder> compositorViewHolderSupplier,
            Supplier<@Nullable ModalDialogManager> modalDialogManagerSupplier,
            Supplier<SnackbarManager> snackbarManager,
            Supplier<@Nullable ShareDelegate> shareDelegateSupplier,
            @ActivityType int activityType,
            Supplier<@Nullable BottomSheetController> bottomSheetController,
            @Nullable AuthTabVerifier authTabVerifier,
            BrowserControlsManager browserControlsManager,
            Supplier<Boolean> headerControlsVisibilitySupplier,
            Supplier<Boolean> headerAsOverlaySupplier,
            @Nullable ExclusiveAccessManager exclusiveAccessManager,
            @Nullable DesktopWindowStateManager desktopWindowStateManager) {
        mIntentDataProvider = intentDataProvider;
        if (mIntentDataProvider != null) {
            mShouldHideBrowserControls = mIntentDataProvider.shouldEnableUrlBarHiding();
            mIsOpenedByChrome = mIntentDataProvider.isOpenedByChrome();
            mWebApkScopeUrl = getWebApkScopeUrl(mIntentDataProvider);
            mDisplayMode = mIntentDataProvider.getResolvedDisplayMode();
            mShouldEnableEmbeddedMediaExperience =
                    mIntentDataProvider.shouldEnableEmbeddedMediaExperience();
            mContextMenuEnabled = !mIntentDataProvider.isAuthTab();
        } else {
            // Default values for empty CustomTabDelegateFactory that won't be used.
            mShouldHideBrowserControls = false;
            mIsOpenedByChrome = false;
            mWebApkScopeUrl = null;
            mDisplayMode = DisplayMode.BROWSER;
            mShouldEnableEmbeddedMediaExperience = false;
            mContextMenuEnabled = false;
        }
        mActivity = activity;
        mBrowserStateVisibilityDelegate = visibilityDelegate;
        mVerifier = verifier;
        mChromeActivityNativeDelegate = chromeActivityNativeDelegate;
        mBrowserControlsStateProvider = browserControlsStateProvider;
        mFullscreenManager = fullscreenManager;
        mTabCreatorManager = tabCreatorManager;
        mTabModelSelectorSupplier = tabModelSelectorSupplier;
        mCompositorViewHolderSupplier = compositorViewHolderSupplier;
        mModalDialogManagerSupplier = modalDialogManagerSupplier;
        mSnackbarManager = snackbarManager;
        mShareDelegateSupplier = shareDelegateSupplier;
        mActivityType = activityType;
        mBottomSheetController = bottomSheetController;
        mAuthTabVerifier = authTabVerifier;
        mBrowserControlsManager = browserControlsManager;
        mHeaderControlsVisibilitySupplier = headerControlsVisibilitySupplier;
        mHeaderAsOverlaySupplier = headerAsOverlaySupplier;
        mExclusiveAccessManager = exclusiveAccessManager;
        mDesktopWindowStateManager = desktopWindowStateManager;
    }

    /**
     * Creates a basic/empty {@link TabDelegateFactory} for use when creating a hidden tab. It will
     * be replaced when the hidden Tab becomes shown.
     */
    @SuppressWarnings("NullAway")
    // TODO (crbug.com/389129271): Callers of this method should use null instead.
    public static CustomTabDelegateFactory createEmpty() {
        return new CustomTabDelegateFactory(
                null,
                null,
                null,
                null,
                null,
                null,
                null,
                null,
                SupplierUtils.ofNull(),
                SupplierUtils.ofNull(),
                SupplierUtils.ofNull(),
                null,
                SupplierUtils.ofNull(),
                ActivityType.CUSTOM_TAB,
                null,
                null,
                null,
                SupplierUtils.of(false),
                SupplierUtils.of(false),
                null,
                null);
    }

    @Override
    public BrowserControlsVisibilityDelegate createBrowserControlsVisibilityDelegate(Tab tab) {
        ComposedBrowserControlsVisibilityDelegate composed =
                new ComposedBrowserControlsVisibilityDelegate(
                        TabStateBrowserControlsVisibilityDelegate.from(tab));
        if (!mShouldHideBrowserControls) {
            composed.addDelegate(new BrowserControlsVisibilityDelegate(BrowserControlsState.SHOWN));
        }
        // mBrowserStateVisibilityDelegate == null for background tabs for which
        // fullscreen state info from BrowserStateVisibilityDelegate is not available.
        if (mBrowserStateVisibilityDelegate != null) {
            composed.addDelegate(mBrowserStateVisibilityDelegate);
        }
        return composed;
    }

    @Override
    public TabWebContentsDelegateAndroid createWebContentsDelegate(Tab tab) {
        mWebContentsDelegateAndroid =
                new CustomTabWebContentsDelegate(
                        tab,
                        mActivity,
                        mActivityType,
                        mWebApkScopeUrl,
                        mIntentDataProvider,
                        mDisplayMode,
                        mShouldEnableEmbeddedMediaExperience,
                        mChromeActivityNativeDelegate,
                        /* isCustomTab= */ true,
                        mBrowserControlsStateProvider,
                        mFullscreenManager,
                        mTabCreatorManager,
                        mTabModelSelectorSupplier,
                        mCompositorViewHolderSupplier,
                        mModalDialogManagerSupplier,
                        mSnackbarManager,
                        mHeaderControlsVisibilitySupplier,
                        mHeaderAsOverlaySupplier,
                        mExclusiveAccessManager,
                        mDesktopWindowStateManager);
        return mWebContentsDelegateAndroid;
    }

    /**
     * Calls {@link CustomTabWebContentsDelegate#tryBringingWebApkToForeground()} without fallback.
     */
    public static boolean tryBringingWebApkToForegroundForTesting(
            WebContentsDelegateAndroid delegate) {
        return ((CustomTabWebContentsDelegate) delegate).tryBringingWebApkToForeground();
    }

    @Override
    public ExternalNavigationHandler createExternalNavigationHandler(Tab tab) {
        if (mIsOpenedByChrome) {
            mNavigationDelegate = new ExternalNavigationDelegateImpl(tab);
        } else {
            mNavigationDelegate =
                    new CustomTabNavigationDelegate(
                            tab, mVerifier, mActivityType, mIntentDataProvider, mAuthTabVerifier);
        }
        return new ExternalNavigationHandler(mNavigationDelegate);
    }

    @VisibleForTesting
    TabContextMenuItemDelegate createTabContextMenuItemDelegate(Tab tab) {
        TabModelSelector tabModelSelector = assertNonNull(mTabModelSelectorSupplier.get());
        return new TabContextMenuItemDelegate(
                mActivity,
                mActivityType,
                tab,
                tabModelSelector,
                () -> assumeNonNull(mEphemeralTabCoordinatorSupplier).get(),
                CallbackUtils.emptyRunnable(),
                mSnackbarManager,
                mBottomSheetController,
                PrintingDelegate.getInstance());
    }

    @Override
    public @Nullable ContextMenuPopulatorFactory createContextMenuPopulatorFactory(Tab tab) {
        if (!mContextMenuEnabled) return null;

        assumeNonNull(mIntentDataProvider);
        @ChromeContextMenuPopulator.ContextMenuMode
        int contextMenuMode = getContextMenuMode(mIntentDataProvider, mActivityType);
        return new ChromeContextMenuPopulatorFactory(
                createTabContextMenuItemDelegate(tab),
                mShareDelegateSupplier,
                contextMenuMode,
                mIntentDataProvider.getCustomContentActions());
    }

    @Override
    public @Nullable NativePage createNativePage(
            String url, @Nullable NativePage candidatePage, Tab tab, @Nullable PdfInfo pdfInfo) {
        // Navigation comes from user pressing "Back to safety" on an interstitial so close the tab.
        // See crbug.com/40205452
        if (getOriginalNativeNtpUrl().equals(url) && tab.isShowingErrorPage()) {
            mActivity.finish();
        }

        return NativePageFactory.createNativePageForCustomTab(
                url,
                candidatePage,
                tab,
                pdfInfo,
                mBrowserControlsManager,
                mTabModelSelectorSupplier.get(),
                mActivity);
    }

    public void setEphemeralTabCoordinatorSupplier(
            Supplier<@Nullable EphemeralTabCoordinator> supplier) {
        mEphemeralTabCoordinatorSupplier = supplier;
    }

    /**
     * @return The {@link CustomTabNavigationDelegate} in this tab. For test purpose only.
     */
    @VisibleForTesting
    @Nullable ExternalNavigationDelegateImpl getExternalNavigationDelegate() {
        return mNavigationDelegate;
    }

    public @Nullable WebContentsDelegateAndroid getWebContentsDelegate() {
        return mWebContentsDelegateAndroid;
    }

    /**
     * Gets the scope URL if the {@link BrowserServicesIntentDataProvider} is for a WebAPK. Returns
     * null otherwise.
     */
    private static @Nullable String getWebApkScopeUrl(
            BrowserServicesIntentDataProvider intentDataProvider) {
        if (!intentDataProvider.isWebApkActivity()) return null;

        WebappExtras webappExtras = intentDataProvider.getWebappExtras();
        return (webappExtras != null) ? webappExtras.scopeUrl : null;
    }

    private static boolean isWebappOrWebApk(@ActivityType int activityType) {
        return activityType == ActivityType.WEBAPP || activityType == ActivityType.WEB_APK;
    }

    private static @ChromeContextMenuPopulator.ContextMenuMode int getContextMenuMode(
            BrowserServicesIntentDataProvider intentDataProvider, @ActivityType int activityType) {
        if (intentDataProvider.hasTargetNetwork()) {
            return ChromeContextMenuPopulator.ContextMenuMode.NETWORK_BOUND_TAB;
        }
        return isWebappOrWebApk(activityType)
                ? ChromeContextMenuPopulator.ContextMenuMode.WEB_APP
                : ChromeContextMenuPopulator.ContextMenuMode.CUSTOM_TAB;
    }

    @Override
    public @TabModelType int getTabModelType() {
        return TabModelType.STANDARD;
    }

    @Override
    public boolean isCustomTab() {
        return mActivityType == ActivityType.CUSTOM_TAB
                || mActivityType == ActivityType.AUTH_TAB
                || mActivityType == ActivityType.TRUSTED_WEB_ACTIVITY;
    }

    @Override
    public boolean isTabInPwa() {
        return mActivityType == ActivityType.WEB_APK
                || mActivityType == ActivityType.TRUSTED_WEB_ACTIVITY;
    }

    @Override
    public boolean isTabInBrowser() {
        return false;
    }

    @Override
    public boolean isTabInPopup() {
        return mIntentDataProvider != null
                && mIntentDataProvider.getUiType() == CustomTabsUiType.POPUP;
    }
}
