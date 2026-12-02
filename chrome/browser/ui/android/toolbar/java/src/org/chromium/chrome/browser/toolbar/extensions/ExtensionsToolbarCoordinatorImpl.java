// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.extensions;

import android.animation.Animator;
import android.app.Activity;
import android.content.ComponentCallbacks;
import android.content.Context;
import android.content.res.Configuration;
import android.graphics.Rect;
import android.os.Handler;
import android.os.Looper;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewStub;
import android.widget.LinearLayout;
import android.widget.TextView;

import org.chromium.base.Callback;
import org.chromium.base.CallbackUtils;
import org.chromium.base.lifetime.LifetimeAssert;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.annotations.ServiceImpl;
import org.chromium.chrome.browser.layouts.toolbar.ToolbarWidthConsumer;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.preferences.PrefServiceUtil;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.theme.ThemeColorProvider;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTask;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTaskFeature.InitInfo;
import org.chromium.chrome.browser.ui.extensions.ExtensionActionsBridge;
import org.chromium.chrome.browser.ui.extensions.ExtensionsToolbarBridge;
import org.chromium.chrome.browser.user_education.IphCommandBuilder;
import org.chromium.chrome.browser.user_education.UserEducationHelper;
import org.chromium.components.embedder_support.contextmenu.ContextMenuPopulatorFactory;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.selection.SelectionDropdownMenuDelegate;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.listmenu.ListMenuButton;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;
import org.chromium.ui.widget.AnchoredPopupWindow.HorizontalOrientation;

import java.util.Collection;

/** The implementation of {@link extensionsToolbarCoordinator}. */
@NullMarked
@ServiceImpl(ExtensionsToolbarCoordinator.class)
public class ExtensionsToolbarCoordinatorImpl
        implements ExtensionsToolbarCoordinator, ComponentCallbacks {
    private static final int COMPACT_WINDOW_THRESHOLD_DP = 600;
    private final @Nullable LifetimeAssert mLifetimeAssert = LifetimeAssert.create(this);

    // TODO(crbug.com/473396591): Remove once {link ExtensionActionsBridge} is deprecated.
    private ExtensionActionsBridge mBridge;

    private LinearLayout mContainer;
    private ExtensionsToolbarBridge mExtensionsToolbarBridge;
    private ExtensionActionListCoordinator mExtensionActionListCoordinator;
    private ExtensionsMenuCoordinator mExtensionsMenuCoordinator;
    private ExtensionAccessControlButtonCoordinator mExtensionAccessControlButtonCoordinator;
    private PropertyModel mToolbarModel;
    private PropertyModelChangeProcessor mMenuButtonChangeProcessor;

    private final MenuButtonWidthConsumer mMenuButtonWidthConsumer = new MenuButtonWidthConsumer();
    private final RequestAccessButtonWidthConsumer mRequestAccessButtonWidthConsumer =
            new RequestAccessButtonWidthConsumer();
    private final ActionListWidthConsumer mActionListWidthConsumer = new ActionListWidthConsumer();
    private final PoppedOutActionWidthConsumer mPoppedOutActionWidthConsumer =
            new PoppedOutActionWidthConsumer();

    private boolean mCanShowMenuIcon = true;
    private boolean mShowExtensionsMenuPending;
    private boolean mIsDestroyed;
    private @Nullable UserEducationHelper mManageSiteAccessIphHelper;
    private @Nullable String mManageSiteAccessIphExtensionId;
    private final Callback<@Nullable Tab> mCurrentTabObserver =
            (tab) -> maybeDismissManageSiteAccessIph(tab != null ? tab.getWebContents() : null);
    private final ExtensionsToolbarBridge.Observer mExtensionsToolbarBridgeObserver =
            new ExtensionsToolbarBridge.Observer() {
                @Override
                public void onActionRemoved(String actionId) {
                    if (actionId.equals(mManageSiteAccessIphExtensionId)) {
                        dismissManageSiteAccessIph();
                    }
                }

                @Override
                public void onActionUpdated(String actionId) {
                    if (actionId.equals(mManageSiteAccessIphExtensionId)) {
                        maybeDismissManageSiteAccessIphForCurrentTab();
                    }
                }

                @Override
                public void onActiveWebContentsChanged(@Nullable WebContents webContents) {
                    maybeDismissManageSiteAccessIph(webContents);
                }

                @Override
                public void onToolbarControlStateUpdated() {
                    maybeDismissManageSiteAccessIphForCurrentTab();
                }

                @Override
                public void showManageExtensionsIPH() {
                    showIphInternal();
                }

                @Override
                public void showManageSiteAccessIPH(String extensionId, String extensionName) {
                    showManageSiteAccessIphInternal(extensionId, extensionName);
                }

                @Override
                public void showPinnedByDefaultIPH(String extensionId) {
                    showPinnedByDefaultIphInternal(extensionId);
                }
            };
    private final MenuButtonPinningDelegate mMenuButtonPinningDelegate =
            new MenuButtonPinningDelegate();
    private View.@Nullable OnLayoutChangeListener mLayoutChangeListener;
    private boolean mWasWindowCompact;
    private WindowAndroid mWindowAndroid;
    private Profile mProfile;
    private PrefService mPrefService;
    private PrefChangeRegistrar mPrefChangeRegistrar;
    private @Nullable NullableObservableSupplier<Tab> mCurrentTabSupplier;
    private int mLastDensityDpi;
    private int mLastIconWidthPx;
    private @Nullable Runnable mOnFeatureRemoved;
    private boolean mIsWebApp;

    @Override
    public void initializeWithNative(
            Context context,
            ViewStub extensionsToolbarStub,
            WindowAndroid windowAndroid,
            ChromeAndroidTask task,
            Profile profile,
            NullableObservableSupplier<Tab> currentTabSupplier,
            TabCreator tabCreator,
            ThemeColorProvider themeColorProvider,
            ViewGroup rootView,
            @Nullable ContextMenuPopulatorFactory contextMenuPopulatorFactory,
            @Nullable SelectionDropdownMenuDelegate selectionDropdownMenuDelegate,
            TabModelSelector tabModelSelector,
            ModalDialogManager modalDialogManager,
            @Nullable Runnable onFeatureRemoved,
            Runnable clearOmniboxFocus,
            boolean isWebApp) {
        mIsWebApp = isWebApp;
        mBridge = new ExtensionActionsBridge(task, profile);
        mWindowAndroid = windowAndroid;
        mProfile = profile;
        mCurrentTabSupplier = currentTabSupplier;
        mCurrentTabSupplier.addSyncObserver(mCurrentTabObserver);
        mOnFeatureRemoved = onFeatureRemoved;

        extensionsToolbarStub.setLayoutResource(R.layout.extensions_toolbar_container);
        mContainer = (LinearLayout) extensionsToolbarStub.inflate();

        mExtensionsToolbarBridge = new ExtensionsToolbarBridge(task, profile);
        mExtensionsToolbarBridge.addObserver(mExtensionsToolbarBridgeObserver);

        mPrefService = UserPrefs.get(profile);

        mExtensionActionListCoordinator =
                new ExtensionActionListCoordinator(
                        context,
                        mContainer.findViewById(R.id.extension_action_list),
                        windowAndroid,
                        task,
                        profile,
                        currentTabSupplier,
                        mExtensionsToolbarBridge,
                        themeColorProvider,
                        rootView,
                        contextMenuPopulatorFactory,
                        selectionDropdownMenuDelegate,
                        tabModelSelector,
                        modalDialogManager,
                        clearOmniboxFocus);
        mToolbarModel = new PropertyModel.Builder(ExtensionsToolbarProperties.ALL_KEYS).build();
        mMenuButtonChangeProcessor =
                PropertyModelChangeProcessor.create(
                        mToolbarModel,
                        mContainer.findViewById(R.id.extensions_menu_button),
                        ExtensionsMenuButtonViewBinder::bind);

        mExtensionsMenuCoordinator =
                new ExtensionsMenuCoordinator(
                        context,
                        mContainer.findViewById(R.id.extensions_menu_button),
                        themeColorProvider,
                        task,
                        windowAndroid,
                        profile,
                        currentTabSupplier,
                        tabCreator,
                        mExtensionsToolbarBridge,
                        mMenuButtonPinningDelegate,
                        modalDialogManager,
                        clearOmniboxFocus,
                        mIsWebApp);

        mExtensionAccessControlButtonCoordinator =
                new ExtensionAccessControlButtonCoordinator(
                        mToolbarModel,
                        currentTabSupplier,
                        mExtensionsToolbarBridge,
                        themeColorProvider,
                        (TextView) mContainer.findViewById(R.id.extensions_request_access_button),
                        CallbackUtils.emptyCallback(),
                        () ->
                                mContainer.getResources().getConfiguration().screenWidthDp
                                        < COMPACT_WINDOW_THRESHOLD_DP,
                        clearOmniboxFocus);
        mPrefChangeRegistrar = PrefServiceUtil.createFor(profile);
        mPrefChangeRegistrar.addObserver(
                Pref.PIN_EXTENSIONS_MENU_BUTTON, this::updateMenuButtonPinState);
        context.registerComponentCallbacks(this);
        mWasWindowCompact =
                context.getResources().getConfiguration().screenWidthDp
                        < COMPACT_WINDOW_THRESHOLD_DP;
        mLastDensityDpi = context.getResources().getConfiguration().densityDpi;
        mLastIconWidthPx =
                context.getResources()
                        .getDimensionPixelSize(R.dimen.extension_action_icon_canvas_width);
        updateMenuIconVisibility();
    }

    @Override
    public void onAddedToTask(InitInfo initInfo) {
        // Usually the native side of a {@code ChromeAndroidTaskFeature} should be
        // initialized here (e.g., using {@code initInfo.nativeBrowserWindowPtr} to
        // obtain a native `BrowserWindowInterface` pointer).
        //
        // However, initializing {@code ExtensionsToolbarCoordinator} requires various
        // Activity and Toolbar UI dependencies (views, suppliers, dialog managers,
        // etc.) that are created and owned by {@code ToolbarManager} and are not
        // accessible via {@code InitInfo}. Therefore, initialization is performed
        // explicitly via {@code initializeWithNative()} when {@code ToolbarManager}
        // instantiates this feature, while its teardown lifecycle remains
        // managed by {@code ChromeAndroidTask}.
    }

    @Override
    public void onFeatureRemoved() {
        if (mOnFeatureRemoved != null) {
            mOnFeatureRemoved.run();
        }
        destroy();
    }

    @Override
    public void destroy() {
        if (mIsDestroyed) {
            return;
        }
        mIsDestroyed = true;

        dismissManageSiteAccessIph();

        if (mLayoutChangeListener != null && mContainer != null) {
            View anchorView = mContainer.findViewById(R.id.extensions_menu_button);
            if (anchorView != null) {
                anchorView.removeOnLayoutChangeListener(mLayoutChangeListener);
            }
            mLayoutChangeListener = null;
        }

        mMenuButtonChangeProcessor.destroy();

        if (mPrefChangeRegistrar != null) {
            mPrefChangeRegistrar.removeObserver(Pref.PIN_EXTENSIONS_MENU_BUTTON);
            mPrefChangeRegistrar.destroy();
        }
        if (mContainer != null && mContainer.getContext() != null) {
            mContainer.getContext().unregisterComponentCallbacks(this);
        }
        if (mCurrentTabSupplier != null) {
            mCurrentTabSupplier.removeObserver(mCurrentTabObserver);
        }

        mExtensionsToolbarBridge.removeObserver(mExtensionsToolbarBridgeObserver);
        mExtensionAccessControlButtonCoordinator.destroy();
        mExtensionsMenuCoordinator.destroy();
        mExtensionActionListCoordinator.destroy();
        mExtensionsToolbarBridge.destroy();
        mBridge.destroy();
        mCurrentTabSupplier = null;

        LifetimeAssert.setSafeToGc(mLifetimeAssert, true);
    }

    @Override
    public void onConfigurationChanged(Configuration newConfig) {
        boolean isWindowCompact = newConfig.screenWidthDp < COMPACT_WINDOW_THRESHOLD_DP;
        if (isWindowCompact != mWasWindowCompact) {
            mWasWindowCompact = isWindowCompact;
            mExtensionAccessControlButtonCoordinator.requestVisibilityUpdate();
        }

        int densityDpi = newConfig.densityDpi;
        int iconWidthPx =
                mContainer
                        .getContext()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.extension_action_icon_canvas_width);
        if (densityDpi != mLastDensityDpi || iconWidthPx != mLastIconWidthPx) {
            mLastDensityDpi = densityDpi;
            mLastIconWidthPx = iconWidthPx;
            if (mCurrentTabSupplier != null) {
                Tab currentTab = mCurrentTabSupplier.get();
                if (currentTab != null && currentTab.getWebContents() != null) {
                    mExtensionActionListCoordinator.updateAllIcons(currentTab.getWebContents());
                }
            }
        }
        // Force layout refresh to pick up new dimensions if density changed.
        ViewUtils.requestLayout(
                mContainer, "ExtensionsToolbarCoordinatorImpl.onConfigurationChanged");
    }

    @Override
    public void onLowMemory() {}

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        // Filter out events we are not interested in before calling into JNI.
        if (event.getAction() != KeyEvent.ACTION_DOWN || event.getRepeatCount() > 0) {
            return false;
        }

        return mExtensionsToolbarBridge.handleKeyDownEvent(event);
    }

    @Override
    public void updateMenuButtonBackground(int backgroundResource) {
        mToolbarModel.set(
                ExtensionsToolbarProperties.EXTENSIONS_MENU_BUTTON_DEFAULT_BACKGROUND,
                backgroundResource);
    }

    @Override
    public void showExtensionsMenu() {
        dismissManageSiteAccessIph();
        mShowExtensionsMenuPending = true;
        updateMenuIconVisibility();

        ListMenuButton extensionsMenuButton = mContainer.findViewById(R.id.extensions_menu_button);
        assert extensionsMenuButton != null;

        // Post to click after the layout pass.
        extensionsMenuButton.post(
                () -> {
                    extensionsMenuButton.performClick();
                });
    }

    private void showIphInternal() {
        if (mProfile.shutdownStarted()) return;

        Activity activity = mWindowAndroid.getActivity().get();
        if (activity == null) return;

        View anchorView = mContainer.findViewById(R.id.extensions_menu_button);
        if (anchorView == null) return;

        Handler handler = new Handler(Looper.getMainLooper());

        if (anchorView.isShown()) {
            showIphInternalHelper(activity, anchorView, handler);
        } else {
            if (mLayoutChangeListener != null) {
                anchorView.removeOnLayoutChangeListener(mLayoutChangeListener);
            }
            mLayoutChangeListener =
                    new View.OnLayoutChangeListener() {
                        @Override
                        public void onLayoutChange(
                                View v,
                                int left,
                                int top,
                                int right,
                                int bottom,
                                int oldLeft,
                                int oldTop,
                                int oldRight,
                                int oldBottom) {
                            if (v.isShown()) {
                                v.removeOnLayoutChangeListener(this);
                                mLayoutChangeListener = null;
                                showIphInternalHelper(activity, v, handler);
                            }
                        }
                    };
            anchorView.addOnLayoutChangeListener(mLayoutChangeListener);
        }
    }

    private void showIphInternalHelper(Activity activity, View anchorView, Handler handler) {
        UserEducationHelper userEducationHelper =
                new UserEducationHelper(activity, mProfile, handler);

        userEducationHelper.requestShowIph(
                new IphCommandBuilder(
                                anchorView.getContext().getResources(),
                                FeatureConstants.IPH_EXTENSIONS_MANAGE_TOOLBAR_FEATURE,
                                R.string.extensions_menu_manage_toolbar_iph,
                                R.string.extensions_menu_manage_toolbar_iph)
                        .setAnchorView(anchorView)
                        .setPreferredHorizontalOrientation(
                                HorizontalOrientation.MAX_AVAILABLE_SPACE)
                        .setHorizontalOverlapAnchor(true)
                        .setRemoveArrow(true)
                        .setInsetRect(new Rect())
                        .build());
    }

    private void showPinnedByDefaultIphInternal(String extensionId) {
        if (mProfile.shutdownStarted()) {
            return;
        }

        Activity activity = mWindowAndroid.getActivity().get();
        if (activity == null) {
            return;
        }

        View anchorView = mExtensionActionListCoordinator.getButtonViewForId(extensionId);
        if (anchorView == null) {
            return;
        }

        Handler handler = new Handler(Looper.getMainLooper());

        if (anchorView.isShown()) {
            showPinnedByDefaultIphInternalHelper(activity, anchorView, handler);
        } else {
            // Wait for it to be laid out and visible.
            final View finalAnchor = anchorView;
            anchorView.addOnLayoutChangeListener(
                    new View.OnLayoutChangeListener() {
                        @Override
                        public void onLayoutChange(
                                View v,
                                int left,
                                int top,
                                int right,
                                int bottom,
                                int oldLeft,
                                int oldTop,
                                int oldRight,
                                int oldBottom) {
                            if (v.isShown()) {
                                v.removeOnLayoutChangeListener(this);
                                showPinnedByDefaultIphInternalHelper(
                                        activity, finalAnchor, handler);
                            }
                        }
                    });
        }
    }

    private void showPinnedByDefaultIphInternalHelper(
            Activity activity, View anchorView, Handler handler) {
        UserEducationHelper userEducationHelper =
                new UserEducationHelper(activity, mProfile, handler);

        userEducationHelper.requestShowIph(
                new IphCommandBuilder(
                                anchorView.getContext().getResources(),
                                FeatureConstants.IPH_EXTENSIONS_PINNED_BY_DEFAULT_FEATURE,
                                R.string.extensions_pinned_by_default_iph_body,
                                R.string.extensions_pinned_by_default_iph_body)
                        .setAnchorView(anchorView)
                        .setPreferredHorizontalOrientation(
                                HorizontalOrientation.MAX_AVAILABLE_SPACE)
                        .setHorizontalOverlapAnchor(true)
                        .setInsetRect(new Rect())
                        .build());
    }

    private void showManageSiteAccessIphInternal(String extensionId, String extensionName) {
        if (mIsDestroyed
                || mProfile.shutdownStarted()
                || !mWindowAndroid.isTopResumedActivity()
                || mExtensionsMenuCoordinator.isExtensionsMenuOpen()
                || mManageSiteAccessIphHelper != null) {
            return;
        }

        Activity activity = mWindowAndroid.getActivity().get();
        if (activity == null) {
            return;
        }

        View anchorView = mContainer.findViewById(R.id.extensions_menu_button);
        if (anchorView == null || !anchorView.isShown()) {
            return;
        }

        Object[] stringArgs = new Object[] {extensionName};
        UserEducationHelper helper =
                new UserEducationHelper(activity, mProfile, new Handler(Looper.getMainLooper()));
        mManageSiteAccessIphHelper = helper;
        mManageSiteAccessIphExtensionId = extensionId;
        helper.requestShowIph(
                new IphCommandBuilder(
                                anchorView.getContext().getResources(),
                                FeatureConstants.IPH_EXTENSIONS_MANAGE_SITE_ACCESS_TUTORIAL,
                                R.string.extensions_manage_site_access_iph,
                                stringArgs,
                                R.string.extensions_manage_site_access_iph,
                                stringArgs)
                        .setAnchorView(anchorView)
                        .setPreferredHorizontalOrientation(
                                HorizontalOrientation.MAX_AVAILABLE_SPACE)
                        .setHorizontalOverlapAnchor(true)
                        .setInsetRect(new Rect())
                        .setOnShowCallback(
                                () -> {
                                    if (mManageSiteAccessIphHelper != helper || mIsDestroyed) {
                                        helper.dismissTextBubble();
                                    }
                                })
                        .setOnNotShownCallback(
                                () -> {
                                    if (mManageSiteAccessIphHelper == helper) {
                                        mManageSiteAccessIphHelper = null;
                                        mManageSiteAccessIphExtensionId = null;
                                    }
                                })
                        .setOnDismissCallback(
                                () -> {
                                    if (mManageSiteAccessIphHelper == helper) {
                                        mManageSiteAccessIphHelper = null;
                                        mManageSiteAccessIphExtensionId = null;
                                    }
                                })
                        .build());
    }

    private void maybeDismissManageSiteAccessIph(@Nullable WebContents webContents) {
        if (mManageSiteAccessIphHelper == null || mManageSiteAccessIphExtensionId == null) {
            return;
        }
        if (!mExtensionsToolbarBridge.isExtensionEligibleForManageSiteAccessIPH(
                mManageSiteAccessIphExtensionId, webContents)) {
            dismissManageSiteAccessIph();
        }
    }

    private void maybeDismissManageSiteAccessIphForCurrentTab() {
        if (mManageSiteAccessIphHelper == null) {
            return;
        }
        Tab currentTab = mCurrentTabSupplier != null ? mCurrentTabSupplier.get() : null;
        maybeDismissManageSiteAccessIph(currentTab != null ? currentTab.getWebContents() : null);
    }

    private void dismissManageSiteAccessIph() {
        if (mManageSiteAccessIphHelper == null) {
            return;
        }
        UserEducationHelper helper = mManageSiteAccessIphHelper;
        mManageSiteAccessIphHelper = null;
        mManageSiteAccessIphExtensionId = null;
        helper.dismissTextBubble();
    }

    private void saveMenuButtonPinState(boolean pinned) {
        mPrefService.setBoolean(Pref.PIN_EXTENSIONS_MENU_BUTTON, pinned);
        updateMenuButtonPinState();
    }

    private void updateMenuButtonPinState() {
        if (mExtensionsMenuCoordinator.isExtensionsMenuOpen()) {
            mExtensionsMenuCoordinator.setMenuButtonPinned(isMenuButtonPinned());
        }

        // Trigger layout and wait for the toolbar to provide us with width allocation.
        ViewUtils.requestLayout(
                mContainer, "ExtensionsToolbarCoordinatorImpl.updateMenuButtonPinState()");
    }

    private boolean isMenuButtonPinned() {
        if (mIsWebApp) {
            return false;
        }
        if (mProfile.shutdownStarted()) {
            // TODO(crbug.com/459079170): This is to prevent tests from breaking. {@code
            // ExtensionsToolbarCoordinatorImpl} should ideally be destroyed following {@code
            // ChromeAndroidTask}'s destruction, and it is currently being worked on.
            return true;
        }
        return mPrefService.getBoolean(Pref.PIN_EXTENSIONS_MENU_BUTTON);
    }

    private void updateMenuIconVisibility() {
        int visibility = shouldShowMenuIcon() ? View.VISIBLE : View.GONE;
        mContainer.findViewById(R.id.extensions_menu_button).setVisibility(visibility);
        if (visibility != View.VISIBLE) {
            dismissManageSiteAccessIph();
        }
    }

    private boolean shouldShowMenuIcon() {
        return mExtensionsMenuCoordinator.isExtensionsMenuOpen()
                || mShowExtensionsMenuPending
                || (mCanShowMenuIcon && isMenuButtonPinned());
    }

    public class MenuButtonPinningDelegate {
        void setMenuButtonPinned(boolean pinned) {
            ExtensionsToolbarCoordinatorImpl.this.saveMenuButtonPinState(pinned);
        }

        boolean isMenuButtonPinned() {
            return ExtensionsToolbarCoordinatorImpl.this.isMenuButtonPinned();
        }

        void requestLayoutWithViewUtils() {
            mShowExtensionsMenuPending = false;
            updateMenuIconVisibility();
            // Trigger layout and wait for the toolbar to provide us with width allocation.
            ViewUtils.requestLayout(
                    mContainer, "ExtensionsToolbarCoordinatorImpl.requestLayoutWithViewUtils()");
        }
    }

    @Override
    public ToolbarWidthConsumer getPoppedOutActionWidthConsumer() {
        return mPoppedOutActionWidthConsumer;
    }

    @Override
    public ToolbarWidthConsumer getMenuButtonWidthConsumer() {
        return mMenuButtonWidthConsumer;
    }

    @Override
    public ToolbarWidthConsumer getRequestAccessButtonWidthConsumer() {
        return mRequestAccessButtonWidthConsumer;
    }

    @Override
    public ToolbarWidthConsumer getActionListWidthConsumer() {
        return mActionListWidthConsumer;
    }

    private class PoppedOutActionWidthConsumer implements ToolbarWidthConsumer {
        private boolean mHasSpaceToShow;

        @Override
        public boolean isVisible() {
            return mExtensionActionListCoordinator.hasPoppedOutAction();
        }

        @Override
        public boolean hasSpaceToShow() {
            return mHasSpaceToShow;
        }

        @Override
        public int updateVisibility(int availableWidth) {
            // Do not update the UI here just yet. We will leave that to {@link
            // ActionListWidthConsumer}, which will be called but later because it has lower
            // priority.
            int width = mExtensionActionListCoordinator.setCanShowPoppedOutAction(availableWidth);
            mHasSpaceToShow = mExtensionActionListCoordinator.canShowPoppedOutAction();
            return width;
        }

        @Override
        public int updateVisibilityWithAnimation(
                int availableWidth, Collection<Animator> animators) {
            return updateVisibility(availableWidth);
        }
    }

    private class RequestAccessButtonWidthConsumer implements ToolbarWidthConsumer {
        private boolean mHasSpaceToShow;

        @Override
        public boolean isVisible() {
            return mToolbarModel.get(ExtensionsToolbarProperties.IS_REQUEST_ACCESS_BUTTON_VISIBLE);
        }

        @Override
        public boolean hasSpaceToShow() {
            return mHasSpaceToShow;
        }

        private void setHasSpaceToShow(boolean hasSpaceToShow) {
            mHasSpaceToShow = hasSpaceToShow;
            int visibility = hasSpaceToShow ? View.VISIBLE : View.GONE;
            mContainer
                    .findViewById(R.id.extensions_request_access_button)
                    .setVisibility(visibility);
        }

        @Override
        public int updateVisibility(int availableWidth) {
            boolean isWindowCompact =
                    mContainer.getResources().getConfiguration().screenWidthDp
                            < COMPACT_WINDOW_THRESHOLD_DP;

            if (!isVisible()) {
                setHasSpaceToShow(false);
                return 0;
            }

            TextView requestAccessButton =
                    mContainer.findViewById(R.id.extensions_request_access_button);

            int heightSpec;
            if (mContainer.getHeight() > 0) {
                heightSpec =
                        View.MeasureSpec.makeMeasureSpec(
                                mContainer.getHeight(), View.MeasureSpec.EXACTLY);
            } else {
                int expectedHeight =
                        mContainer
                                .getResources()
                                .getDimensionPixelSize(R.dimen.toolbar_button_height);
                heightSpec =
                        View.MeasureSpec.makeMeasureSpec(expectedHeight, View.MeasureSpec.EXACTLY);
            }
            requestAccessButton.measure(
                    View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED), heightSpec);
            int buttonWidth = requestAccessButton.getMeasuredWidth();

            boolean hasSpaceToShow = !isWindowCompact && buttonWidth <= availableWidth;
            setHasSpaceToShow(hasSpaceToShow);

            return Math.min(availableWidth, buttonWidth);
        }

        @Override
        public int updateVisibilityWithAnimation(
                int availableWidth, Collection<Animator> animators) {
            return updateVisibility(availableWidth);
        }
    }

    private class MenuButtonWidthConsumer implements ToolbarWidthConsumer {
        @Override
        public boolean isVisible() {
            // This return value is used to determine whether to show the icon row in the app menu.
            // Since the extensions menu should not affect that behavior, we always return true
            // here.
            return true;
        }

        @Override
        public boolean hasSpaceToShow() {
            return mCanShowMenuIcon;
        }

        @Override
        public int updateVisibility(int availableWidth) {
            int puzzleButtonWidth =
                    mContainer.getResources().getDimensionPixelSize(R.dimen.toolbar_button_width);
            mCanShowMenuIcon = puzzleButtonWidth <= availableWidth;

            updateMenuIconVisibility();

            return shouldShowMenuIcon() ? puzzleButtonWidth : 0;
        }

        @Override
        public int updateVisibilityWithAnimation(
                int availableWidth, Collection<Animator> animators) {
            return updateVisibility(availableWidth);
        }
    }

    private class ActionListWidthConsumer implements ToolbarWidthConsumer {
        private boolean mHasSpaceToShow;

        @Override
        public boolean isVisible() {
            return mContainer.findViewById(R.id.extension_action_list).getVisibility()
                    == View.VISIBLE;
        }

        @Override
        public boolean hasSpaceToShow() {
            return mHasSpaceToShow;
        }

        @Override
        public int updateVisibility(int availableWidth) {
            int width = mExtensionActionListCoordinator.fitActionsWithinWidth(availableWidth);
            mHasSpaceToShow = width > 0;
            return width;
        }

        @Override
        public int updateVisibilityWithAnimation(
                int availableWidth, Collection<Animator> animators) {
            return updateVisibility(availableWidth);
        }
    }
}
