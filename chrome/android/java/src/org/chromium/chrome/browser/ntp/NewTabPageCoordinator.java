// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.content.res.Resources;
import android.graphics.Bitmap;
import android.graphics.Point;
import android.graphics.Rect;
import android.text.Editable;
import android.view.DragEvent;
import android.view.View;
import android.view.View.OnLayoutChangeListener;
import android.view.ViewGroup;
import android.view.ViewStub;

import androidx.annotation.ColorInt;
import androidx.annotation.DrawableRes;
import androidx.annotation.StringRes;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.ApplicationStatus;
import org.chromium.base.Callback;
import org.chromium.base.CallbackController;
import org.chromium.base.DeviceInfo;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.TimeUtils;
import org.chromium.base.TraceEvent;
import org.chromium.base.TriState;
import org.chromium.base.TriStateUtils;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.build.annotations.EnsuresNonNull;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.composeplate.ComposeplateCoordinator;
import org.chromium.chrome.browser.composeplate.ComposeplateMetricsUtils;
import org.chromium.chrome.browser.composeplate.ComposeplateMetricsUtils.ComposeplateViewButtonType;
import org.chromium.chrome.browser.composeplate.ComposeplateUtils;
import org.chromium.chrome.browser.device_lock.DeviceLockActivityLauncherImpl;
import org.chromium.chrome.browser.feed.FeedStreamViewResizerUtils;
import org.chromium.chrome.browser.feed.FeedSurfaceScrollDelegate;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.lens.LensEntryPoint;
import org.chromium.chrome.browser.lens.LensMetrics;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.logo.LogoBridge.Logo;
import org.chromium.chrome.browser.logo.LogoCoordinator;
import org.chromium.chrome.browser.logo.LogoUtils;
import org.chromium.chrome.browser.magic_stack.HomeModulesConfigManager;
import org.chromium.chrome.browser.magic_stack.HomeModulesCoordinator;
import org.chromium.chrome.browser.magic_stack.ModuleDelegateHost;
import org.chromium.chrome.browser.magic_stack.ModuleRegistry;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.ntp.NewTabPage.OnSearchBoxScrollListener;
import org.chromium.chrome.browser.ntp.NewTabPageUtils.ActionChips;
import org.chromium.chrome.browser.ntp.search.NtpSearchBox;
import org.chromium.chrome.browser.ntp.search.NtpSearchBoxFactory;
import org.chromium.chrome.browser.ntp.search.SearchBoxCoordinator;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationConfigManager;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationConfigManager.HomepageStateListener;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationCoordinator;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationCoordinatorFactory;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType;
import org.chromium.chrome.browser.ntp_customization.theme.NtpCustomizationPromoManager;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorInfo;
import org.chromium.chrome.browser.ntp_customization.theme.upload_image.BackgroundImageInfo;
import org.chromium.chrome.browser.omnibox.SearchEngineService;
import org.chromium.chrome.browser.omnibox.SearchEngineService.SearchEngineIconObserver;
import org.chromium.chrome.browser.omnibox.SearchEngineService.SearchEngineNameObserver;
import org.chromium.chrome.browser.omnibox.fusebox.ComposeboxQueryControllerBridge;
import org.chromium.chrome.browser.omnibox.fusebox.InputStateUtils;
import org.chromium.chrome.browser.omnibox.status.StatusProperties.StatusIconResource;
import org.chromium.chrome.browser.page_load_metrics.ChromeNavigationInitiator;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileKeyedMap;
import org.chromium.chrome.browser.renderer_host.ChromeNavigationUiData;
import org.chromium.chrome.browser.setup_list.SetupListManager;
import org.chromium.chrome.browser.signin.SigninAndHistorySyncActivityLauncherImpl;
import org.chromium.chrome.browser.suggestions.tile.MostVisitedTilesCoordinator;
import org.chromium.chrome.browser.suggestions.tile.TileGroup;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab_ui.InvalidationAwareThumbnailProvider;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.tasks.HomeSurfaceTracker;
import org.chromium.chrome.browser.tasks.ReturnToChromeUtil;
import org.chromium.chrome.browser.ui.bottombar.BottomBarEducationCoordinator;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.native_page.TouchEnabledDelegate;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.AnchorSide;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiSpecs;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.UiUpdateRequest;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.UiUpdateRequest.UpdateReason;
import org.chromium.chrome.browser.ui.side_ui.SideUiObserver;
import org.chromium.chrome.browser.ui.side_ui.SideUiStateProvider;
import org.chromium.chrome.browser.ui.signin.signin_promo.NtpSigninPromoCoordinator;
import org.chromium.chrome.browser.url_constants.UrlConstantResolver;
import org.chromium.chrome.browser.url_constants.UrlConstantResolverFactory;
import org.chromium.chrome.browser.util.BrowserUiUtils;
import org.chromium.chrome.browser.util.BrowserUiUtils.ModuleTypeOnStartAndNtp;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.widget.displaystyle.DisplayStyleObserver;
import org.chromium.components.browser_ui.widget.displaystyle.UiConfig;
import org.chromium.components.contextual_search.InputState;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.omnibox.AutocompleteRequestType;
import org.chromium.components.omnibox.InputSourceProtoIntDef.InputSource;
import org.chromium.components.omnibox.OmniboxCapabilities;
import org.chromium.components.omnibox.OmniboxFeatures;
import org.chromium.components.omnibox.OmniboxFocusReason;
import org.chromium.components.omnibox.ToolModeProtoIntDef.ToolMode;
import org.chromium.components.search_engines.AiModeButtonUiConfig;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.MimeTypeUtils;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;
import org.chromium.ui.text.EmptyTextWatcher;
import org.chromium.url.GURL;

import java.util.function.Supplier;

/**
 * Layout for the new tab page. This positions the page elements in the correct vertical positions.
 * There are no separate phone and tablet UIs; this layout adapts based on the available space.
 */
@NullMarked
public class NewTabPageCoordinator implements ModuleDelegateHost {
    private static final String TAG = "NewTabPageLayout";
    // Counts of the number of NTPs that have been visible to users, per regular profile.
    private static final ProfileKeyedMap<int[]> sCountMap =
            new ProfileKeyedMap<>(
                    ProfileKeyedMap.ProfileSelection.REDIRECTED_TO_ORIGINAL,
                    ProfileKeyedMap.noRequiredCleanupAction());

    private final NewTabPageManager mManager;
    private final Activity mActivity;
    private final NewTabPageLayout mNewTabPageLayout;
    private final PropertyModel mModel;
    private final Tab mTab;
    private final TabModelSelector mTabModelSelector;
    private final OneshotSupplier<ModuleRegistry> mModuleRegistrySupplier;
    private final @Nullable HomeSurfaceTracker mHomeSurfaceTracker;
    private final SettableNullableObservableSupplier<Tab> mMostRecentTabSupplier =
            ObservableSuppliers.createNullable();
    private final WindowAndroid mWindowAndroid;
    private final Profile mProfile;
    private final ActivityResultTracker mActivityResultTracker;
    private final BottomSheetController mBottomSheetController;
    private final ModalDialogManager mModalDialogManager;
    private final SnackbarManager mSnackbarManager;
    private final boolean mIsLff;
    private final Supplier<Integer> mTabStripHeightSupplier;
    private final SideUiObserver mSideUiObserver;
    private final SearchEngineService mSearchEngineService;
    private final BackPressManager mBackPressManager;
    private final SearchProviderInfoDelegate mSearchProviderInfoDelegate;

    /**
     * The predefined baseline vertical scroll distance before the fake search box reaches the top
     * toolbar at which the transition animation into the omnibox begins.
     *
     * <p>Loaded from resources and excludes top insets. Increased by {@link #mTopInset} when
     * Edge-to-Edge on top is active.
     *
     * <p>Note: For runtime scroll calculations, please reference {@link
     * #mCurrentNtpFakeSearchBoxTransitionStartOffset}.
     */
    private final int mNtpSearchBoxTransitionStartOffset;

    private final int mNtpSearchBoxTopMarginWithoutLogo;
    private final int mSearchBoxMaxWidth;
    private final boolean mIsAim3pEntrypointEnabled;
    private final boolean mIsAiModeButtonRedirectEnabled;
    private final boolean mIsBesideMvtModuleEnabled;
    private final @ActionChips int mMerchandisingChipsType;

    private @Nullable LogoCoordinator mLogoCoordinator;
    private @Nullable NtpSearchBox mNtpSearchBox;
    private @Nullable MostVisitedTilesCoordinator mMostVisitedTilesCoordinator;
    private @Nullable OnSearchBoxScrollListener mSearchBoxScrollListener;
    private @Nullable UiConfig mUiConfig;
    private @Nullable DisplayStyleObserver mDisplayStyleObserver;
    private CallbackController mCallbackController = new CallbackController();
    private @Nullable SearchEngineIconObserver mSearchEngineIconObserver;
    private @Nullable SearchEngineNameObserver mSearchEngineNameObserver;
    private @Nullable NullableObservableSupplier<AiModeButtonUiConfig>
            mAiModeButtonUiConfigSupplier;
    private @Nullable Callback<@Nullable AiModeButtonUiConfig>
            mAiModeButtonUiConfigSupplierObserver;
    private @Nullable NonNullObservableSupplier<StatusIconResource> mAiModeButtonIconSupplier;
    private @Nullable Callback<StatusIconResource> mAiModeButtonIconSupplierObserver;
    private @Nullable HomeModulesCoordinator mHomeModulesCoordinator;
    private @Nullable ViewGroup mHomeModulesContainer;
    private SetupListManager.@Nullable Observer mSetupListObserver;
    private @Nullable Point mContextMenuStartPosition;
    private @Nullable NtpCustomizationCoordinator mNtpCustomizationCoordinator;
    private @Nullable SideUiStateProvider mSideUiStateProvider;

    /**
     * Whether the tiles shown in the layout have finished loading. With {@link #mHasShownView},
     * it's one of the 2 flags used to track initialization progress.
     */
    private boolean mTilesLoaded;

    /**
     * Whether the view has been shown at least once. With {@link #mTilesLoaded}, it's one of the 2
     * flags used to track initialization progress.
     */
    private boolean mHasShownView;

    private boolean mInitialized;

    private float mUrlFocusChangePercent;
    private boolean mDisableUrlFocusChangeAnimations;

    /** Flag used to request some layout changes after the next layout pass is completed. */
    private boolean mTileCountChanged;

    private boolean mSnapshotTileGridChanged;
    private boolean mSnapshotSingleTabCardChanged;
    private int mSearchBoxTwoSideMargin;

    /**
     * Vertical inset to add to the top and bottom of the search box bounds. May be 0 if no inset
     * should be applied. See {@link Rect#inset(int, int)}.
     */
    private int mSearchBoxBoundsVerticalInset;

    private @Nullable FeedSurfaceScrollDelegate mScrollDelegate;
    private @Nullable Callback<Logo> mOnLogoAvailableCallback;

    // mCanShowComposeplateButton is TriState.NOT_SET before checking whether to initialize
    // composeplate view in NewTabPageCoordinator#initialize().
    private @TriState int mCanShowComposeplateButton;
    private boolean mIsComposeplatePolicyEnabled;
    private boolean mIsComposeplateViewInitialized;
    private @Nullable ComposeplateCoordinator mComposeplateCoordinator;
    // The Composebox InputState for mProfile.
    private @Nullable InputState mComposeboxInputState;
    // Previous visibility states for metrics.
    private @TriState int mPreviousVoiceSearchButtonVisible;
    private @TriState int mPreviousLensButtonVisible;

    /**
     * The current runtime vertical scroll distance before the fake search box reaches the top
     * toolbar at which the transition animation into the omnibox begins.
     *
     * <p>Includes {@link #mTopInset} when Edge-to-Edge on top is active; otherwise equals {@link
     * #getNtpSearchBoxTransitionStartOffset(boolean)}.
     */
    private int mCurrentNtpFakeSearchBoxTransitionStartOffset;

    private int mTopInset;
    private final boolean mSupportsEnableEdgeToEdgeOnTop;
    // A flag to use light tint on toolbar and status bar icons. The light tint isn't applied on
    // tablet mode.
    private boolean mUseLightIconTint;
    private @Nullable HomepageStateListener mHomepageStateListener;
    private @Nullable NtpCustomizationConfigManager mNtpCustomizationConfigManager;
    private @Nullable NtpCustomizationPromoManager mNtpCustomizationPromoManager;
    private @Nullable OnLayoutChangeListener mOnLayoutChangeListener;
    private @Nullable NtpSigninPromoCoordinator mSigninPromoCoordinator;

    private @TriState int mIsWhiteBackgroundOnSearchBoxApplied;
    private @TriState int mIsWhiteBackgroundOnComposeplateApplied;

    /**
     * Constructor of the NewTabPageCoordinator.
     *
     * @param manager NewTabPageManager used to perform various actions when the user interacts with
     *     the page.
     * @param activity The activity that currently owns the new tab page
     * @param newTabPageLayout The new tab page layout.
     * @param tab The {@link Tab} that contains this new tab page.
     * @param tabModelSelector {@link TabModelSelector} object.
     * @param moduleRegistrySupplier Supplier for the {@link ModuleRegistry}.
     * @param profile The {@link Profile} associated with the NTP. *
     * @param windowAndroid An instance of a {@link WindowAndroid}.
     * @param activityResultTracker Tracker of activity results.
     * @param bottomSheetController Used to interact with the bottom sheet.
     * @param modalDialogManager The instance of {@link ModalDialogManager}
     * @param snackbarManager Manages snackbars shown in the app.
     * @param isLff {@code true} if the NTP surface is on a large form factor (LFF) device.
     * @param tabStripHeightSupplier Supplier of the tab strip height.
     * @param sideUiStateProviderSupplier Supplier for the {@link SideUiStateProvider}.
     * @param homeSurfaceTracker Tracker recording whether this NTP acts as the home surface.
     * @param backPressManager Manages back press dispatching.
     * @param templateUrlService The {@link TemplateUrlService} of the current profile.
     */
    public NewTabPageCoordinator(
            NewTabPageManager manager,
            Activity activity,
            NewTabPageLayout newTabPageLayout,
            Tab tab,
            TabModelSelector tabModelSelector,
            OneshotSupplier<ModuleRegistry> moduleRegistrySupplier,
            Profile profile,
            WindowAndroid windowAndroid,
            ActivityResultTracker activityResultTracker,
            BottomSheetController bottomSheetController,
            ModalDialogManager modalDialogManager,
            SnackbarManager snackbarManager,
            boolean isLff,
            Supplier<Integer> tabStripHeightSupplier,
            OneshotSupplier<SideUiStateProvider> sideUiStateProviderSupplier,
            @Nullable HomeSurfaceTracker homeSurfaceTracker,
            BackPressManager backPressManager,
            TemplateUrlService templateUrlService) {
        mBackPressManager = backPressManager;
        mManager = manager;
        mActivity = activity;
        mNewTabPageLayout = newTabPageLayout;
        mTab = tab;
        mTabModelSelector = tabModelSelector;
        mModuleRegistrySupplier = moduleRegistrySupplier;
        mHomeSurfaceTracker = homeSurfaceTracker;
        mProfile = profile;
        mWindowAndroid = windowAndroid;
        mActivityResultTracker = activityResultTracker;
        mBottomSheetController = bottomSheetController;
        mModalDialogManager = modalDialogManager;
        mSnackbarManager = snackbarManager;
        mIsLff = isLff;
        mTabStripHeightSupplier = tabStripHeightSupplier;
        mSearchEngineService = SearchEngineService.getForProfile(mProfile);
        mSearchProviderInfoDelegate = new SearchProviderInfoDelegate(templateUrlService);

        mIsAim3pEntrypointEnabled = OmniboxFeatures.isAim3pEntrypointEnabled();
        mIsAiModeButtonRedirectEnabled = NewTabPageUtils.isAiModeButtonRedirectEnabled();
        mIsBesideMvtModuleEnabled = NewTabPageUtils.isBesideMvtModuleEnabled();
        mMerchandisingChipsType = NewTabPageUtils.getMerchandisingChipsType();

        Resources resources = mActivity.getResources();
        mNtpSearchBoxTopMarginWithoutLogo =
                resources.getDimensionPixelSize(R.dimen.ntp_search_box_top_margin_if_no_logo);
        mNtpSearchBoxTransitionStartOffset =
                resources.getDimensionPixelSize(R.dimen.ntp_search_box_transition_start_offset);
        mSearchBoxMaxWidth = resources.getDimensionPixelSize(R.dimen.ntp_search_box_max_width);

        mModel = new PropertyModel(NewTabPageLayoutProperties.ALL_KEYS);
        PropertyModelChangeProcessor.create(
                mModel, mNewTabPageLayout, NewTabPageLayoutViewBinder::bind);
        NewTabPageLayout.Delegate layoutDelegate =
                new NewTabPageLayout.Delegate() {
                    @Override
                    public void onMeasure(int width) {
                        NewTabPageCoordinator.this.onMeasure(width);
                    }

                    @Override
                    public void onAttachedToWindow() {
                        NewTabPageCoordinator.this.onAttachedToWindow();
                    }

                    @Override
                    public void updateActionButtonVisibility() {
                        NewTabPageCoordinator.this.updateActionButtonVisibility();
                    }
                };
        mModel.set(NewTabPageLayoutProperties.DELEGATE, layoutDelegate);
        sCountMap.getForProfile(mProfile, p -> new int[1])[0]++;
        ResettersForTesting.register(sCountMap::destroy);

        // TODO(crbug.com/517393491): Refactor to a reusable component to apply to other UiConfigs.
        mSideUiObserver =
                new SideUiObserver() {
                    @Override
                    public void onSideUiSpecsChangeStarted(
                            SideUiSpecs sideUiSpecs, UiUpdateRequest request) {
                        // During a live resize drag, the NTP view is only translated and keeps its
                        // width (see CompositorViewHolder), so keep the inset until the resize is
                        // committed. Updating it would relayout the NTP on every drag frame.
                        if (request.mUpdateReason == UpdateReason.RESIZE_LIVE) return;
                        updateUiConfigInsetForSideUi(sideUiSpecs);
                    }

                    @Override
                    public void onSideUiSpecsChangeCompleted(
                            SideUiSpecs sideUiSpecs, UiUpdateRequest request) {}
                };
        sideUiStateProviderSupplier.onAvailable(
                mCallbackController.makeCancelable(
                        provider -> {
                            mSideUiStateProvider = provider;
                            provider.addObserver(mSideUiObserver);
                            updateUiConfigInsetForSideUi(provider.getCurrentSideUiSpecs());
                        }));

        mSupportsEnableEdgeToEdgeOnTop =
                NtpCustomizationUtils.supportsEnableEdgeToEdgeOnTop(mWindowAndroid, mIsLff);
        // Initialize the NTP theme customization listener before setting up top inset observers so
        // that NtpCustomizationConfigManager is initialized before observers query
        // supportsEdgeToEdgeOnTop(). The listener to observe custom background changes is added in
        // all form factors as long as NTP theme customization is enabled by policy.
        if (NtpCustomizationUtils.isNtpThemeCustomizationEnabledByPolicy()) {
            initHomepageStateListener();
        }
        if (mSupportsEnableEdgeToEdgeOnTop) {
            initUseLightIconTint();
        }

        getNtpCustomizationPromoManager()
                .maybeShowHomepageCustomizationSnackbarOnRecreate(
                        mActivity, mSnackbarManager, ApplicationStatus.getTaskId(mActivity));
    }

    /**
     * Initializes the NewTabPageLayout. This must be called immediately after inflation, before is
     * object is used in any other way.
     *
     * @param tileGroupDelegate Delegate for {@link TileGroup}.
     * @param searchProviderHasLogo Whether the search provider has a logo.
     * @param searchProviderIsGoogle Whether the search provider is Google.
     * @param scrollDelegate The delegate used to obtain information about scroll state.
     * @param touchEnabledDelegate The {@link TouchEnabledDelegate} for handling whether touch
     *     events are allowed.
     * @param uiConfig UiConfig that will provide the preferred display style for NTP based on the
     *     available space.
     * @param lifecycleDispatcher Activity lifecycle dispatcher.
     */
    @Initializer
    public void initialize(
            TileGroup.Delegate tileGroupDelegate,
            boolean searchProviderHasLogo,
            boolean searchProviderIsGoogle,
            FeedSurfaceScrollDelegate scrollDelegate,
            TouchEnabledDelegate touchEnabledDelegate,
            UiConfig uiConfig,
            ActivityLifecycleDispatcher lifecycleDispatcher) {
        TraceEvent.begin(TAG + ".initialize()");
        mScrollDelegate = scrollDelegate;
        mUiConfig = uiConfig;
        mUiConfig.setHorizontalInset(getSideUiWidthDp());

        mContextMenuStartPosition =
                ReturnToChromeUtil.calculateContextMenuStartPosition(mActivity.getResources());

        if (mIsLff
                || NewTabPageUtils.getPaddingStyleForAurora()
                        != NewTabPageUtils.PaddingStyle.DEFAULT) {
            mDisplayStyleObserver = this::onDisplayStyleChanged;
            mUiConfig.addObserver(mDisplayStyleObserver);
        } else {
            // On first run, the NewTabPageLayout is initialized behind the First Run Experience,
            // meaning the UiConfig will pickup the screen layout then. However
            // onConfigurationChanged is not called on orientation changes until the FRE is
            // completed. This means that if a user starts the FRE in one orientation, changes an
            // orientation and then leaves the FRE the UiConfig will have the wrong orientation.
            // https://crbug.com/41296612.
            mUiConfig.updateDisplayStyle();
        }

        ViewStub searchBoxStub = mNewTabPageLayout.findViewById(R.id.search_box_stub);
        mNtpSearchBox =
                NtpSearchBoxFactory.createSearchBox(
                        mActivity,
                        searchBoxStub,
                        mIsLff,
                        lifecycleDispatcher,
                        mProfile.isOffTheRecord(),
                        mWindowAndroid,
                        mManager,
                        mProfile,
                        mBackPressManager);
        mModel.set(NewTabPageLayoutProperties.SEARCH_BOX_VIEW, mNtpSearchBox.getView());

        updateSearchBoxTwoSideMargin();
        initializeLogoCoordinator();
        setSearchProviderInfo(searchProviderHasLogo, searchProviderIsGoogle);
        initializeMostVisitedTilesCoordinator(
                mProfile, lifecycleDispatcher, tileGroupDelegate, touchEnabledDelegate);

        mSearchEngineIconObserver =
                (newIcon) -> assumeNonNull(mNtpSearchBox).setSearchEngineIcon(newIcon);
        mSearchEngineService.addIconObserver(mSearchEngineIconObserver);
        setSearchBoxTextAppearance();

        initializeSearchBoxTextView();

        if (mIsAim3pEntrypointEnabled) {
            mAiModeButtonUiConfigSupplier = mSearchEngineService.getAiModeButtonUiConfigSupplier();
            mAiModeButtonUiConfigSupplierObserver = this::onAiModeButtonUiConfigChanged;
            mAiModeButtonUiConfigSupplier.addObserver(
                    mAiModeButtonUiConfigSupplierObserver,
                    MonotonicObservableSupplier.NotifyBehavior.NOTIFY_ON_ADD);
            mAiModeButtonIconSupplier = mSearchEngineService.getAiModeButtonIconSupplier();
            mAiModeButtonIconSupplierObserver = this::onAiModeButtonIconChanged;
            mAiModeButtonIconSupplier.addObserver(
                    mAiModeButtonIconSupplierObserver,
                    MonotonicObservableSupplier.NotifyBehavior.NOTIFY_ON_ADD);
        }
        initializeComposeplateFlags(mProfile);
        if (mCanShowComposeplateButton == TriState.TRUE) {
            initializeComposeplate();
        }

        initializeHomeModules();

        // This should be called after both mNtpSearchBox and mComposeplateCoordinator are
        // initialized.
        onCustomizedBackgroundChanged();

        // This should called after flags of composeplate view are initialized.
        setSearchBoxHeightBoundsVerticalInset();

        updateActionButtonVisibility();
        initializeLayoutChangeListener();
        if (!OmniboxCapabilities.isDesktopPlatform()) {
            initializeSigninPromoCoordinator();
        }

        // Initialize Searchbox observers
        mSearchEngineNameObserver = this::onSearchBoxHintTextChanged;
        mSearchEngineService.addSearchEngineNameObserver(mSearchEngineNameObserver);

        mInitialized = true;

        TraceEvent.end(TAG + ".initialize()");
    }

    /** Sets the height of the search box and mSearchBoxBoundsVerticalInset. */
    private void setSearchBoxHeightBoundsVerticalInset() {
        Resources resources = mActivity.getResources();
        int searchBoxHeight =
                NtpCustomizationUtils.getSearchBoxHeight(
                        resources, mCanShowComposeplateButton == TriState.TRUE);
        if (mNtpSearchBox != null) {
            mNtpSearchBox.setHeight(searchBoxHeight);
        }

        mSearchBoxBoundsVerticalInset =
                Math.round(
                        (searchBoxHeight
                                        - resources.getDimensionPixelSize(
                                                R.dimen.toolbar_height_no_shadow))
                                / 2f);
    }

    public void reload() {
        // TODO(crbug.com/41487877): Add handler in Magic Stack and dispatcher.
    }

    public void enableSearchBoxEditText(boolean enable) {
        if (mNtpSearchBox != null) {
            mNtpSearchBox.enableSearchBoxEditText(enable);
        }
    }

    /**
     * @return The {@link FeedSurfaceScrollDelegate} for this class.
     */
    @Nullable FeedSurfaceScrollDelegate getScrollDelegate() {
        return mScrollDelegate;
    }

    /** Sets up the hint text and event handlers for the search box text view. */
    private void initializeSearchBoxTextView() {
        TraceEvent.begin(TAG + ".initializeSearchBoxTextView()");

        assumeNonNull(mNtpSearchBox);

        // @TODO(crbug.com/41492572): Add test case for search box OnDragListener.
        mNtpSearchBox.setSearchBoxDragListener(
                (View _, DragEvent dragEvent) -> {
                    // Disable search box EditText when browser content is dropped, its
                    // re-enabled in {@link ChromeTabbedOnDragListener}, since a disabled view
                    // will stop receiving further drag events. Given the child-first drag event
                    // dispatch, disabling the TextView at ACTION_DRAG_STARTED is necessary to
                    // prevent it from registering as a drop target and consuming the
                    // ACTION_DROP event, thereby ensuring {@link ChromeTabbedOnDragListener}
                    // receives it.
                    if (MimeTypeUtils.clipDescriptionHasBrowserContent(
                                    dragEvent.getClipDescription())
                            && dragEvent.getAction() == DragEvent.ACTION_DRAG_STARTED) {
                        enableSearchBoxEditText(false);
                    }
                    return false;
                });

        mNtpSearchBox.setSearchBoxTextWatcher(
                new EmptyTextWatcher() {
                    @Override
                    public void afterTextChanged(Editable s) {
                        if (s.length() == 0 || mNtpSearchBox == null) return;
                        mManager.focusSearchBox(
                                /* beginVoiceSearch= */ false,
                                AutocompleteRequestType.SEARCH,
                                OmniboxFocusReason.FAKE_BOX_LONG_PRESS,
                                s.toString());
                        mNtpSearchBox.setSearchText("");
                    }
                });
        TraceEvent.end(TAG + ".initializeSearchBoxTextView()");
    }

    public void onSearchBoxHintTextChanged() {
        if (mNtpSearchBox != null) {
            mNtpSearchBox.setSearchBoxHintText(mSearchEngineService.getNtpHintText(mActivity));
        }
    }

    @VisibleForTesting
    void setSearchBoxTextAppearance() {
        if (mNtpSearchBox == null) return;

        if (shouldApplyWhiteBackgroundOnSearchBox()) {
            mNtpSearchBox.setSearchBoxTextAppearance(
                    R.style.TextAppearance_FakeSearchBoxTextMediumDark);
        } else {
            mNtpSearchBox.setSearchBoxTextAppearance(
                    R.style.TextAppearance_FakeSearchBoxTextMedium);
        }
    }

    @VisibleForTesting
    boolean shouldApplyWhiteBackgroundOnSearchBox() {
        return NtpCustomizationUtils.shouldApplyWhiteBackgroundOnSearchBox()
                || OmniboxCapabilities.isDesktopPlatform();
    }

    private void initializeComposeplateFlags(Profile profile) {
        mCanShowComposeplateButton = TriStateUtils.from(canShowAiModeButtonOnNtp());
        mIsComposeplatePolicyEnabled =
                mCanShowComposeplateButton == TriState.TRUE
                        && ComposeplateUtils.isEnabledByPolicy(profile);
    }

    /** Returns whether the AI Mode button can be shown on NTPs. */
    private boolean canShowAiModeButtonOnNtp() {
        // Returning false here disables the entire composeplate row, hiding all of its buttons.
        if (NewTabPageUtils.isComposeplateRemovedInAuroraV2()) return false;

        // In the default layout (when not placed beside the MVT), the AI Mode button shares a row
        // with the Incognito chip, unless the add image chip takes its place. Consequently, the
        // row is hidden when Incognito mode is disabled and the Incognito chip would be part of
        // it. However, in the layout where the AI Mode section is positioned beside the MVT, the
        // AI Mode button must remain visible even if Incognito mode is disabled.
        if (!mIsBesideMvtModuleEnabled
                && shouldShowIncognitoButton()
                && !IncognitoUtils.isIncognitoModeEnabled(mProfile)) {
            return false;
        }

        if (!mIsAim3pEntrypointEnabled) {
            return mSearchProviderInfoDelegate.getSearchProviderIsGoogle()
                    && ComposeplateUtils.canShowComposeplateButtonOnNtp(mProfile);
        }

        return ComposeplateUtils.canShowComposeplateButtonOnNtp(
                mSearchProviderInfoDelegate.hasAiModeEntryPoint());
    }

    @VisibleForTesting
    void initializeComposeplate() {
        if (mIsComposeplateViewInitialized) return;

        mIsComposeplateViewInitialized = true;

        ViewGroup composeplateView;
        if (mIsBesideMvtModuleEnabled) {
            composeplateView = mNewTabPageLayout.findViewById(R.id.composeplate_view);
            alignAiModeCardPaddingWithMvt(composeplateView);
        } else {
            ViewStub composeplateViewStub =
                    mNewTabPageLayout.findViewById(R.id.composeplate_view_stub);
            composeplateView = (ViewGroup) composeplateViewStub.inflate();
        }
        mComposeplateCoordinator =
                new ComposeplateCoordinator(
                        composeplateView, mIsLff, assertNonNull(mUiConfig).getHorizontalInset());
        // Don't log click metrics in this listener, since the mComposeplateCoordinator will
        // log.
        mComposeplateCoordinator.setComposeplateButtonClickListener(
                this::onComposeplateButtonClicked);

        updateComposeplateBackground();

        // A new NTP receives the AiModeButtonUiConfig and its icon during #initialize(), before the
        // composeplate exists, so apply them now rather than leaving the layout's defaults.
        maybeUpdateAiModeButton();
        if (mAiModeButtonIconSupplier != null) {
            onAiModeButtonIconChanged(mAiModeButtonIconSupplier.get());
        }

        updateComposeplateButtons();
    }

    /**
     * Aligns the vertical paddings of the beside-MVT AI Mode card with those of the MVT container,
     * so that the AI Mode icon and title line up with the MVT tiles' icons and titles.
     *
     * @param composeplateView The inflated beside-MVT AI Mode card.
     */
    private void alignAiModeCardPaddingWithMvt(View composeplateView) {
        // TODO(crbug.com/534357676): Once NTP Aurora V1 is launched, move the logic in this
        // method to XML.
        View mvTilesContainer = mNewTabPageLayout.findViewById(R.id.mv_tiles_container);
        View aiModeButton = composeplateView.findViewById(R.id.composeplate_button);
        if (mvTilesContainer == null || aiModeButton == null) return;

        // The AI Mode card's XML top padding mirrors the top margin of each MVT tile's icon, so
        // add the MVT container's top padding on top of it.
        aiModeButton.setPaddingRelative(
                aiModeButton.getPaddingStart(),
                aiModeButton.getPaddingTop() + mvTilesContainer.getPaddingTop(),
                aiModeButton.getPaddingEnd(),
                mvTilesContainer.getPaddingBottom());
    }

    private void onComposeplateButtonClicked(View view) {
        // Devices that don't support the fusebox (e.g. automotive) can't host the AI Mode omnibox,
        // so they always navigate to the AI Mode SRP instead.
        if (OmniboxCapabilities.isFuseboxSupportedDeviceType()
                && ((mIsAiModeButtonRedirectEnabled
                                && mSearchProviderInfoDelegate.getSearchProviderIsGoogle())
                        || (OmniboxFeatures.isMultimodalInputEnabled(mActivity)
                                && OmniboxFeatures.sRedirectComposeplateButton.getValue()
                                && !mIsLff))
                && mIsComposeplatePolicyEnabled) {
            mManager.focusSearchBox(
                    /* beginVoiceSearch= */ false,
                    AutocompleteRequestType.AI_MODE,
                    OmniboxFocusReason.NTP_AI_MODE,
                    /* pastedText= */ null);
            return;
        }

        GURL composeplateUrl = mSearchProviderInfoDelegate.getComposeplateUrl();
        if (composeplateUrl == null) return;

        LoadUrlParams loadUrlParams = new LoadUrlParams(composeplateUrl);
        ChromeNavigationUiData.getOrCreate(loadUrlParams)
                .setNavigationInitiator(ChromeNavigationInitiator.NEW_TAB_PAGE_AI_MODE);
        mManager.loadUrl(loadUrlParams, /* incognito= */ false);
    }

    private void onCreateButtonClicked(View view) {
        mManager.focusSearchBox(
                /* beginVoiceSearch= */ false,
                AutocompleteRequestType.IMAGE_GENERATION,
                OmniboxFocusReason.NTP_AI_MODE,
                /* pastedText= */ null);
    }

    private void onAddImageButtonClicked(View view) {
        mManager.focusSearchBox(
                /* beginVoiceSearch= */ false,
                AutocompleteRequestType.AI_MODE,
                OmniboxFocusReason.NTP_GALLERY_CHIP_CLICKED,
                /* pastedText= */ null);
    }

    private void onIncognitoButtonClicked(View view) {
        // Whether the chip is shown is decided when the composeplate flags are initialized, so
        // check the current value in case incognito mode was disabled after that.
        if (!IncognitoUtils.isIncognitoModeEnabled(mProfile)) return;

        UrlConstantResolver resolver = UrlConstantResolverFactory.getForProfile(mProfile);
        mManager.loadUrl(new LoadUrlParams(resolver.getNtpUrl()), /* incognito= */ true);
    }

    @VisibleForTesting
    void initializeLayoutChangeListener() {
        TraceEvent.begin(TAG + ".initializeLayoutChangeListener()");
        mOnLayoutChangeListener = this::onLayoutChanged;
        mModel.set(NewTabPageLayoutProperties.ON_LAYOUT_CHANGE_LISTENER, mOnLayoutChangeListener);
        TraceEvent.end(TAG + ".initializeLayoutChangeListener()");
    }

    private void onLayoutChanged(
            View view,
            int left,
            int top,
            int right,
            int bottom,
            int oldLeft,
            int oldTop,
            int oldRight,
            int oldBottom) {
        int oldHeight = oldBottom - oldTop;
        int newHeight = bottom - top;

        if (oldHeight == newHeight && !mTileCountChanged) return;
        mTileCountChanged = false;

        // Re-apply the url focus change amount after a rotation to ensure the views are
        // correctly placed with their new layout configurations.
        onUrlFocusAnimationChanged();
        updateSearchBoxOnScroll();

        // The positioning of elements may have been changed (since the elements expand
        // to fill the available vertical space), so adjust the scroll.
        if (mScrollDelegate != null && mScrollDelegate.isScrollViewInitialized()) {
            mScrollDelegate.snapScroll();
        }
    }

    private void initializeLogoCoordinator() {
        Callback<LoadUrlParams> logoClickedCallback =
                mCallbackController.makeCancelable(
                        (urlParams) -> {
                            mManager.loadUrl(urlParams, /* incognito= */ false);
                            BrowserUiUtils.recordModuleClickHistogram(
                                    ModuleTypeOnStartAndNtp.DOODLE);
                        });
        mOnLogoAvailableCallback =
                mCallbackController.makeCancelable(
                        (logo) -> {
                            mSnapshotTileGridChanged = true;
                            mSearchProviderInfoDelegate.setShowingNonStandardGoogleLogo(
                                    logo != null
                                            && mSearchProviderInfoDelegate
                                                    .getSearchProviderIsGoogle());
                            NtpCustomizationConfigManager.getInstance()
                                    .setDefaultSearchEngineLogoBitmap(
                                            logo == null ? null : logo.image);
                        });

        mLogoCoordinator =
                new LogoCoordinator(
                        mActivity,
                        logoClickedCallback,
                        mNewTabPageLayout,
                        mOnLogoAvailableCallback,
                        /* visibilityObserver= */ null,
                        () -> MultiWindowUtils.getInstance().isInMultiWindowMode(mActivity));
        mLogoCoordinator.initWithNative(mProfile);
    }

    private void initializeMostVisitedTilesCoordinator(
            Profile profile,
            ActivityLifecycleDispatcher activityLifecycleDispatcher,
            TileGroup.Delegate tileGroupDelegate,
            TouchEnabledDelegate touchEnabledDelegate) {
        View mvTilesContainerLayout = mNewTabPageLayout.findViewById(R.id.mv_tiles_container);
        assert mvTilesContainerLayout != null;

        mMostVisitedTilesCoordinator =
                new MostVisitedTilesCoordinator(
                        mActivity,
                        activityLifecycleDispatcher,
                        mvTilesContainerLayout,
                        assertNonNull(mUiConfig),
                        () -> mSnapshotTileGridChanged = true,
                        () -> {
                            if (mUrlFocusChangePercent == 1f) mTileCountChanged = true;
                        });

        mMostVisitedTilesCoordinator.initWithNative(
                profile, mManager, tileGroupDelegate, touchEnabledDelegate);
        mMostVisitedTilesCoordinator.updateMvtVisibility();
    }

    private void initializeSigninPromoCoordinator() {
        ViewStub signinPromoViewContainerStub =
                mNewTabPageLayout.findViewById(R.id.signin_promo_view_container_stub);
        mSigninPromoCoordinator =
                new NtpSigninPromoCoordinator(
                        mWindowAndroid,
                        mActivity,
                        mProfile,
                        mActivityResultTracker,
                        SigninAndHistorySyncActivityLauncherImpl.get(),
                        mBottomSheetController,
                        mModalDialogManager,
                        mSnackbarManager,
                        DeviceLockActivityLauncherImpl.get(),
                        signinPromoViewContainerStub);
    }

    /** Updates the search box when the parent view's scroll position is changed. */
    void updateSearchBoxOnScroll() {
        if (mDisableUrlFocusChangeAnimations || mNtpSearchBox == null) return;

        // When the page changes (tab switching or new page loading), it is possible that events
        // (e.g. delayed view change notifications) trigger calls to these methods after
        // the current page changes. We check it again to make sure we don't attempt to update the
        // wrong page.
        if (!mManager.isCurrentPage()) return;

        if (mSearchBoxScrollListener != null) {
            mSearchBoxScrollListener.onNtpScrollChanged(getToolbarTransitionPercentage());
        }
    }

    /**
     * Calculates the percentage (between 0 and 1) of the transition from the search box to the
     * omnibox at the top of the New Tab Page, which is determined by the amount of scrolling and
     * the position of the search box.
     *
     * @return the transition percentage
     */
    float getToolbarTransitionPercentage() {
        if (mNtpSearchBox == null || mScrollDelegate == null) return 0f;

        return mNtpSearchBox.getToolbarTransitionPercentage(
                mScrollDelegate,
                mTabStripHeightSupplier,
                mCurrentNtpFakeSearchBoxTransitionStartOffset);
    }

    /**
     * @return The fake search box view.
     */
    public View getSearchBoxView() {
        return assumeNonNull(mNtpSearchBox).getView();
    }

    public void onSwitchToForeground() {
        if (mMostVisitedTilesCoordinator != null) {
            mMostVisitedTilesCoordinator.onSwitchToForeground();
        }
    }

    /**
     * Should be called every time one of the flags used to track initialization progress changes.
     * Finalizes initialization once all the preliminary steps are complete.
     *
     * @see #mHasShownView
     * @see #mTilesLoaded
     */
    private void onInitializationProgressChanged() {
        if (!hasLoadCompleted()) return;

        mManager.onLoadingComplete();

        // Load the logo after everything else is finished, since it's lower priority.
        if (mLogoCoordinator != null) mLogoCoordinator.loadSearchProviderLogoWithAnimation();
        if (mNtpSearchBox != null) {
            mNtpSearchBox.maybeStartHintAnimation();
        }
    }

    /**
     * To be called to notify that the tiles have finished loading. Will do nothing if a load was
     * previously completed.
     */
    public void onTilesLoaded() {
        if (mTilesLoaded) return;
        mTilesLoaded = true;

        onInitializationProgressChanged();
    }

    /**
     * Changes the layout depending on whether the selected search provider (e.g. Google, Bing) has
     * a logo.
     *
     * @param hasLogo Whether the search provider has a logo.
     * @param isGoogle Whether the search provider is Google.
     */
    void setSearchProviderInfo(boolean hasLogo, boolean isGoogle) {
        boolean isSearchProviderIsGoogleChanged =
                mSearchProviderInfoDelegate.getSearchProviderIsGoogle() != isGoogle;
        // Always calls mSearchProviderInfoDelegate.setSearchProviderInfo() as the first one to
        // prevent it is being skipped.
        if (!mSearchProviderInfoDelegate.setSearchProviderInfo(hasLogo, isGoogle) && mInitialized) {
            return;
        }

        setSearchProviderTopMargin();
        setLogoViewBottomMargin();

        updateTilesLayoutMargins();

        // Hide or show the views above the most visited tiles as needed, e.g, spacers. The
        // visibility of Logo is handled by LogoCoordinator.
        setSearchBoxTextAppearance();

        // Whether the composeplate can be shown depends on whether the search provider is Google
        // even when the third party AI Mode entry point is enabled, since the add image chip,
        // which takes the place of the incognito chip, is only shown for Google.
        updateComposeplate(isSearchProviderIsGoogleChanged);

        onUrlFocusAnimationChanged();

        mSnapshotTileGridChanged = true;
    }

    /**
     * @param isSearchProviderIsGoogleChanged: Whether the default search engine is Google is
     *     changed.
     */
    private void updateComposeplate(boolean isSearchProviderIsGoogleChanged) {
        // Skips if the flag hasn't been initialized since the initialization of the following
        // components will be called again in #initialize().
        if (mCanShowComposeplateButton == TriState.NOT_SET || !isSearchProviderIsGoogleChanged) {
            return;
        }

        // When search engine is changed, the visibility of the composeplate button and
        // mCanShowComposeplateButton might be changed too, recalculate its value.
        int previousCanShowComposeplateButton = mCanShowComposeplateButton;
        initializeComposeplateFlags(mProfile);
        if (previousCanShowComposeplateButton != TriState.TRUE
                && mCanShowComposeplateButton == TriState.TRUE
                && mComposeplateCoordinator == null) {
            // If the composeplate view is enabled while mComposeplateCoordinator hasn't
            // been initialized yet, initialize it now.
            initializeComposeplate();
        } else if (mCanShowComposeplateButton == TriState.TRUE) {
            // The add image and create image chips are only shown for Google, so update the
            // buttons even if the composeplate's visibility doesn't change.
            updateComposeplateButtons();
        }

        if (previousCanShowComposeplateButton != mCanShowComposeplateButton) {
            // When the AI mode button's visibility is changed, the height of search box might be
            // changed.
            setSearchBoxHeightBoundsVerticalInset();
            // Updates the composeplate view's visibility.
            updateActionButtonVisibility();
        }
    }

    /** Called when the default search engine's AiModeButtonUiConfig is changed. */
    private void onAiModeButtonUiConfigChanged(
            @Nullable AiModeButtonUiConfig aiModeButtonUiConfig) {
        // The config must be cached before any early return below, since
        // #initializeComposeplateFlags() relies on it.
        if (!mSearchProviderInfoDelegate.setAiModeButtonUiConfig(aiModeButtonUiConfig)) return;

        // Skips if the flag hasn't been initialized since the initialization of the following
        // components will be called again in #initialize().
        if (mCanShowComposeplateButton == TriState.NOT_SET) return;

        // When search engine is changed, the visibility of the composeplate button and
        // mCanShowComposeplateButton might be changed too, recalculate its value.
        int previousCanShowComposeplateButton = mCanShowComposeplateButton;
        initializeComposeplateFlags(mProfile);
        if (previousCanShowComposeplateButton != TriState.TRUE
                && mCanShowComposeplateButton == TriState.TRUE) {
            if (mComposeplateCoordinator == null) {
                // If the composeplate view is enabled while mComposeplateCoordinator hasn't
                // been initialized yet, initialize it now.
                initializeComposeplate();
            } else {
                // Updates the buttons in case #setSearchProviderInfo() ran while the
                // composeplate was hidden (e.g., before Google's AiModeButtonUiConfig arrived).
                updateComposeplateButtons();
            }
        }

        maybeUpdateAiModeButton();

        if (previousCanShowComposeplateButton != mCanShowComposeplateButton) {
            // When the AI mode button's visibility is changed, the height of search box might be
            // changed.
            setSearchBoxHeightBoundsVerticalInset();
            // Updates the composeplate view's visibility.
            updateActionButtonVisibility();
        }
    }

    /**
     * Updates the icon and text for AI Mode button, if the third party AI Mode entry point is
     * enabled and the default search engine offers an AI Mode entry point.
     */
    private void maybeUpdateAiModeButton() {
        // The config is applied even while the AI Mode button is hidden. Whether the button can be
        // shown also depends on the search provider info, which is updated separately, and the
        // supplier doesn't notify observers of an unchanged config. An update dropped here
        // wouldn't be sent again when the button is shown later, leaving stale strings.
        if (!mIsAim3pEntrypointEnabled
                || mComposeplateCoordinator == null
                || !mSearchProviderInfoDelegate.hasAiModeEntryPoint()) {
            return;
        }

        mComposeplateCoordinator.updateAiModeButtonUiConfig(
                assumeNonNull(mSearchProviderInfoDelegate.getAiModeButtonUiConfig()));
    }

    /** Called when the default search engine's AI Mode button icon is changed. */
    private void onAiModeButtonIconChanged(@Nullable StatusIconResource newIcon) {
        // The icon is applied even while the AI Mode button is hidden. The supplier doesn't notify
        // observers of an unchanged value, so an update dropped here wouldn't be sent again when
        // the button is shown later, leaving a stale icon.
        if (!mIsAim3pEntrypointEnabled || mComposeplateCoordinator == null || newIcon == null) {
            return;
        }

        // Only resource icons (e.g. the loupe) are monochrome and match the other composeplate
        // icons when tinted. A fetched favicon is a full color bitmap, which tinting would render
        // as a solid silhouette.
        mComposeplateCoordinator.updateAiModeButtonIcon(
                newIcon.getDrawable(mActivity), /* shouldTint= */ newIcon.getIconRes() != 0);
    }

    /** Updates the margins for the most visited tiles layout based on what is shown above it. */
    @VisibleForTesting
    void updateTilesLayoutMargins() {
        if (mMostVisitedTilesCoordinator == null) return;

        mMostVisitedTilesCoordinator.updateTilesLayoutMargins(shouldShowLogo(), mIsLff);
    }

    /**
     * Updates whether the NewTabPage should animate on URL focus changes.
     *
     * @param disable Whether to disable the animations.
     */
    void setUrlFocusAnimationsDisabled(boolean disable) {
        if (disable == mDisableUrlFocusChangeAnimations) return;
        if (disable) {
            // Force reset layout translation Y to prevent elements from staying stuck off-screen.
            mModel.set(NewTabPageLayoutProperties.TRANSITION_Y, 0f);
            // Force restore fake search box and logo alphas to fully visible (1.f).
            setSearchBoxAlpha(1.f);
            setSearchProviderLogoAlpha(1.f);
        }
        mDisableUrlFocusChangeAnimations = disable;
        if (!disable) onUrlFocusAnimationChanged();
    }

    /**
     * @return Whether URL focus animations are currently disabled.
     */
    boolean urlFocusAnimationsDisabled() {
        return mDisableUrlFocusChangeAnimations;
    }

    /**
     * Specifies the percentage the URL is focused during an animation. 1.0 specifies that the URL
     * bar has focus and has completed the focus animation. 0 is when the URL bar is does not have
     * any focus.
     *
     * @param percent The percentage of the URL bar focus animation.
     */
    void setUrlFocusChangeAnimationPercent(float percent) {
        mUrlFocusChangePercent = percent;
        onUrlFocusAnimationChanged();
    }

    /**
     * @return The percentage that the URL bar is focused during an animation.
     */
    @VisibleForTesting
    float getUrlFocusChangeAnimationPercent() {
        return mUrlFocusChangePercent;
    }

    void onUrlFocusAnimationChanged() {
        /*
         * Avoid Y-translation when animation is disabled, view is moving or on tablet form-factor.
         * Context for tablets - Unlike phones, this method is not called on tablets during URL
         * focus post NTP load. However when physical keyboard is present, we try to auto-focus URL
         * during page load causing this method to be called. Disabling this for all cases on this
         * form-factor since this translation does not WAI. (see crbug.com/40910640)
         */
        if (mDisableUrlFocusChangeAnimations
                || mIsLff
                || mNtpSearchBox == null
                || mScrollDelegate == null) {
            return;
        }

        // Translate so that the search box is at the top, but only upwards.
        int basePosition =
                mScrollDelegate.getVerticalScrollOffset() + mNewTabPageLayout.getPaddingTop();
        int target =
                Math.max(
                        basePosition,
                        getSearchBoxView().getBottom()
                                - getSearchBoxView().getPaddingBottom()
                                - mSearchBoxBoundsVerticalInset);

        float translationY = mUrlFocusChangePercent * (basePosition - target);
        mModel.set(NewTabPageLayoutProperties.TRANSITION_Y, translationY);
    }

    /**
     * Updates the opacity of the search box when scrolling.
     *
     * @param alpha opacity (alpha) value to use.
     */
    public void setSearchBoxAlpha(float alpha) {
        if (mDisableUrlFocusChangeAnimations) return;

        if (mNtpSearchBox != null) {
            mNtpSearchBox.setAlpha(alpha);
        }
    }

    /**
     * Updates the opacity of the search provider logo when scrolling.
     *
     * @param alpha opacity (alpha) value to use.
     */
    public void setSearchProviderLogoAlpha(float alpha) {
        if (mDisableUrlFocusChangeAnimations) return;

        if (mLogoCoordinator != null) mLogoCoordinator.setAlpha(alpha);
    }

    /**
     * Get the bounds of the search box in relation to the top level {@code parentView}.
     *
     * @param bounds The current drawing location of the search box.
     * @param translation The translation applied to the search box by the parent view hierarchy up
     *     to the {@code parentView}.
     * @param parentView The top level parent view used to translate search box bounds.
     */
    void getSearchBoxBounds(Rect bounds, Point translation, View parentView) {
        if (mNtpSearchBox != null && mScrollDelegate != null) {
            mNtpSearchBox.getSearchBoxBounds(
                    bounds,
                    translation,
                    parentView,
                    mScrollDelegate,
                    mSearchBoxBoundsVerticalInset);
        }
    }

    /**
     * Calculates and returns the baseline static fake search box transition start offset (excluding
     * top insets).
     *
     * <p>On Large Form Factor (LFF) devices where the default search engine does not provide a
     * logo, this returns {@code 0} to prevent the fake search box alpha from becoming transparent.
     * Otherwise, it returns the static {@link #mNtpSearchBoxTransitionStartOffset} dimension from
     * resources.
     *
     * <p>Note: This baseline value excludes top insets. When Edge-to-Edge at top is enabled,
     * callers should reference {@link #getCurrentNtpFakeSearchBoxTransitionStartOffset()} instead.
     *
     * @param showFakeSearchBoxWithoutLogo Whether the fake search box is displayed without a logo.
     * @return The baseline transition start offset in pixels, excluding top insets.
     */
    private int getNtpSearchBoxTransitionStartOffset(boolean showFakeSearchBoxWithoutLogo) {
        if (mIsLff && showFakeSearchBoxWithoutLogo) {
            // On large form factor (LFF) devices, it is possible to show fake search box if DSE
            // doesn't have logo if DSE mobile parity v2 is enabled. The
            // mNTPFakeSearchBoxTransitionStartOffset is used to calculate scrolling percentage in
            // getToolbarTransitionPercentage(). Reset to 0 when no doodle is shown for 3p DSE to
            // prevent the alpha of fake search box being set to 0 (transparent) by
            // ToolbarTablet#updateNtp().
            return 0;
        } else {
            return mNtpSearchBoxTransitionStartOffset;
        }
    }

    /**
     * Returns the current runtime transition start offset of the fake search box, which represents
     * the vertical scroll distance before the fake search box reaches the toolbar where the visual
     * morphing animation into the top omnibox begins.
     *
     * <p>When Edge-to-Edge at top is enabled (e.g. with a customized NTP background), this offset
     * includes {@link #mTopInset} to compensate for the top padding added to {@link
     * NewTabPageLayout}, ensuring that both the visual transition and the snap scroll region align
     * at the same scroll position.
     *
     * @return The current transition start offset in pixels, including top insets when Edge-to-Edge
     *     at top is active.
     */
    public int getCurrentNtpFakeSearchBoxTransitionStartOffset() {
        return mCurrentNtpFakeSearchBoxTransitionStartOffset;
    }

    @VisibleForTesting
    void setSearchProviderTopMargin() {
        boolean showFakeSearchBoxWithoutLogo =
                !mSearchProviderInfoDelegate.getSearchProviderHasLogo();
        mCurrentNtpFakeSearchBoxTransitionStartOffset =
                getNtpSearchBoxTransitionStartOffset(showFakeSearchBoxWithoutLogo) + mTopInset;

        if (mNtpSearchBox != null) {
            int topMargin = showFakeSearchBoxWithoutLogo ? mNtpSearchBoxTopMarginWithoutLogo : 0;
            mNtpSearchBox.setTopMargin(topMargin);
        }

        setLogoTopMargin();
    }

    void setLogoTopMargin() {
        if (mLogoCoordinator != null) {
            mLogoCoordinator.setTopMargin(getLogoTopMargin());
        }
    }

    @VisibleForTesting
    void setLogoViewBottomMargin() {
        if (mLogoCoordinator == null) return;

        int logoViewBottomMarginPx =
                NtpCustomizationUtils.getLogoViewBottomMarginPx(mActivity.getResources());
        mLogoCoordinator.setBottomMargin(logoViewBottomMarginPx);
    }

    private int getLogoTopMargin() {
        Resources resources = mActivity.getResources();

        if (mSearchProviderInfoDelegate.getShowingNonStandardGoogleLogo()
                && mSearchProviderInfoDelegate.getSearchProviderHasLogo()) {
            return LogoUtils.getTopMarginForDoodle(resources);
        }

        return LogoUtils.getTopMarginForLogo(resources);
    }

    /**
     * Sets the listener for search box scroll changes.
     *
     * @param listener The listener to be notified on changes.
     */
    void setSearchBoxScrollListener(@Nullable OnSearchBoxScrollListener listener) {
        mSearchBoxScrollListener = listener;
        if (mSearchBoxScrollListener != null) updateSearchBoxOnScroll();
    }

    // NewTabPageLayout.Delegate implementations.
    public void onMeasure(int width) {
        unifyElementWidths(width);
    }

    public void onAttachedToWindow() {
        if (!mHasShownView) {
            mHasShownView = true;
            onInitializationProgressChanged();
            maybeTriggerCustomizationBottomSheet();
            TraceEvent.instant("NewTabPageSearchAvailable");
        }
    }

    /**
     * Shows the NTP theme tip bottom sheet when it can trigger, unless bottom bar education has
     * shown this session. The tip is only marked as shown when it actually shows, so education
     * defers it instead of dropping it.
     */
    void maybeTriggerCustomizationBottomSheet() {
        int[] entry = sCountMap.getForProfile(mProfile);
        int count = entry != null ? entry[0] : 0;
        if (!BottomBarEducationCoordinator.hasEducationShownThisSession(mProfile)
                && getNtpCustomizationPromoManager()
                        .canTriggerCustomizationBottomSheet(mWindowAndroid, mIsLff, count)) {
            triggerCustomizationBottomSheet();
        }
    }

    /** Update the visibility of the action buttons. */
    public void updateActionButtonVisibility() {
        if (mNtpSearchBox == null) return;

        boolean shouldShowVoiceSearchButton = mManager.isVoiceSearchEnabled();
        boolean shouldShowLensButton = mNtpSearchBox.isLensEnabled(LensEntryPoint.NEW_TAB_PAGE);

        // Skips now if the composeplate flag hasn't been initialized. This prevents logging the
        // impression metrics incorrectly due to the status of whether to show the composeplate
        // button hasn't been initialized.
        if (mCanShowComposeplateButton == TriState.NOT_SET) return;

        mNtpSearchBox.setVoiceSearchButtonVisibility(shouldShowVoiceSearchButton);
        mNtpSearchBox.setLensButtonVisibility(shouldShowLensButton);
        // As long as mComposeplateCoordinator has been initialized, we should update its
        // visibility.
        if (mComposeplateCoordinator != null) {
            mComposeplateCoordinator.setVisibility(mCanShowComposeplateButton == TriState.TRUE);
        }
        updatePreviousButtonVisibilityAndRecordMetrics(
                shouldShowVoiceSearchButton, shouldShowLensButton);
    }

    /**
     * Updates the chips shown on the composeplate's optional and trailing buttons. The trailing
     * button is always visible. It shows the incognito chip, the add image chip when only the add
     * image chip is shown, or the create image chip when both image chips are shown. The optional
     * button is visible only when the create image chip is shown: it shows the create image chip
     * before the incognito chip, or the add image chip before the create image chip.
     */
    private void updateComposeplateButtons() {
        if (mComposeplateCoordinator == null) return;

        boolean hasAddImageChip = hasAddImageChip(mMerchandisingChipsType);
        boolean hasCreateImageChip = hasCreateImageChip(mMerchandisingChipsType);
        // For a 3p DSE, canShowImageChips is false, so the incognito button is shown instead.
        boolean canShowImageChips = canShowImageChips();
        // Fetched lazily, and only for Google, since no Composebox session can be created with
        // another default search engine.
        if (mComposeboxInputState == null
                && canShowImageChips
                && (hasAddImageChip || hasCreateImageChip)) {
            mComposeboxInputState = fetchComposeboxInputState();
        }

        boolean isAddImageChipVisible = hasAddImageChip && canShowImageChips;
        boolean isCreateImageChipVisible =
                hasCreateImageChip
                        && canShowImageChips
                        && isImageGenToolAllowed(mComposeboxInputState);
        if (isAddImageChipVisible && isCreateImageChipVisible) {
            setComposeplateButton(
                    /* isTrailingButton= */ false, ComposeplateViewButtonType.ADD_IMAGE);
            setComposeplateButton(
                    /* isTrailingButton= */ true, ComposeplateViewButtonType.CREATE_IMAGE);
        } else if (isCreateImageChipVisible) {
            setComposeplateButton(
                    /* isTrailingButton= */ false, ComposeplateViewButtonType.CREATE_IMAGE);
            setComposeplateButton(
                    /* isTrailingButton= */ true, ComposeplateViewButtonType.INCOGNITO);
        } else {
            // For a 3p DSE, isAddImageChipVisible is false, so the incognito button will replace
            // the add image button.
            setComposeplateButton(
                    /* isTrailingButton= */ true,
                    isAddImageChipVisible
                            ? ComposeplateViewButtonType.ADD_IMAGE
                            : ComposeplateViewButtonType.INCOGNITO);
        }

        mComposeplateCoordinator.setOptionalButtonVisibility(isCreateImageChipVisible);
    }

    /**
     * Shows a chip on the composeplate's optional or trailing button, by setting the button's click
     * listener, icon, text and content description.
     *
     * @param isTrailingButton Whether to show the chip on the trailing button, rather than on the
     *     optional button.
     * @param buttonType The {@link ComposeplateViewButtonType} of the chip to show.
     */
    private void setComposeplateButton(
            boolean isTrailingButton, @ComposeplateViewButtonType int buttonType) {
        View.OnClickListener clickListener;
        @DrawableRes int iconResId;
        @StringRes int textResId;
        @StringRes int contentDescriptionResId;
        switch (buttonType) {
            case ComposeplateViewButtonType.INCOGNITO -> {
                clickListener = this::onIncognitoButtonClicked;
                iconResId = R.drawable.ic_incognito;
                textResId = R.string.notification_category_incognito;
                contentDescriptionResId = R.string.accessibility_new_incognito_tab_page;
            }
            case ComposeplateViewButtonType.CREATE_IMAGE -> {
                clickListener = this::onCreateButtonClicked;
                iconResId =
                        InputStateUtils.resolveToolIconRes(
                                mComposeboxInputState,
                                ToolMode.TOOL_MODE_IMAGE_GEN,
                                R.drawable.image_create_24dp);
                textResId = R.string.ntp_action_chip_create_image;
                contentDescriptionResId = R.string.ntp_action_chip_create_image_accessibility;
            }
            case ComposeplateViewButtonType.ADD_IMAGE -> {
                clickListener = this::onAddImageButtonClicked;
                iconResId =
                        InputStateUtils.resolveInputIconRes(
                                mComposeboxInputState,
                                InputSource.INPUT_SOURCE_GALLERY,
                                R.drawable.add_photo_alternate_24dp,
                                /* shouldRecordFallback= */ false);
                textResId = R.string.omnibox_navattach_add_images;
                contentDescriptionResId = R.string.ntp_action_chip_add_image_accessibility;
            }
            default -> throw new IllegalArgumentException("Unsupported button type: " + buttonType);
        }

        ComposeplateCoordinator composeplateCoordinator = assumeNonNull(mComposeplateCoordinator);
        String text = mActivity.getString(textResId);
        String contentDescription = mActivity.getString(contentDescriptionResId);
        if (isTrailingButton) {
            composeplateCoordinator.setTrailingButtonClickListener(clickListener, buttonType);
            composeplateCoordinator.setTrailingButtonIcon(iconResId);
            composeplateCoordinator.setTrailingButtonText(text);
            composeplateCoordinator.setTrailingButtonContentDescription(contentDescription);
        } else {
            composeplateCoordinator.setOptionalButtonClickListener(clickListener, buttonType);
            composeplateCoordinator.setOptionalButtonIcon(iconResId);
            composeplateCoordinator.setOptionalButtonText(text);
            composeplateCoordinator.setOptionalButtonContentDescription(contentDescription);
        }
    }

    /**
     * Returns whether the add image and create image chips can be shown on the composeplate, i.e.,
     * the DSE is Google and the device supports the fusebox. The create image chip also requires
     * image generation to be an allowed tool for the current profile, see {@link
     * #isImageGenToolAllowed(InputState)}.
     */
    private boolean canShowImageChips() {
        return mSearchProviderInfoDelegate.getSearchProviderIsGoogle()
                && OmniboxCapabilities.isFuseboxSupportedDeviceType();
    }

    /**
     * Returns whether the incognito chip should be shown on the composeplate. It is shown when: 1)
     * the configured {@link ActionChips} doesn't include the add image chip (i.e., DEFAULT,
     * INCOGNITO, or CREATE_IMAGE), or 2) the image chips cannot be shown (e.g., for a non-Google
     * DSE or on a device that doesn't support the fusebox).
     */
    private boolean shouldShowIncognitoButton() {
        return !hasAddImageChip(mMerchandisingChipsType) || !canShowImageChips();
    }

    /** Returns whether {@code chipType} includes the add image chip. */
    private static boolean hasAddImageChip(@ActionChips int chipType) {
        return chipType == ActionChips.ADD_IMAGE
                || chipType == ActionChips.ADD_IMAGE_AND_CREATE_IMAGE;
    }

    /** Returns whether {@code chipType} includes the create image chip. */
    private static boolean hasCreateImageChip(@ActionChips int chipType) {
        return chipType == ActionChips.CREATE_IMAGE
                || chipType == ActionChips.ADD_IMAGE_AND_CREATE_IMAGE;
    }

    /** Returns whether the image generation tool is allowed in {@code inputState}. */
    private static boolean isImageGenToolAllowed(@Nullable InputState inputState) {
        return inputState != null && inputState.allowedTools.contains(ToolMode.TOOL_MODE_IMAGE_GEN);
    }

    /**
     * Returns the {@link InputState} for the current profile, or null if no Composebox
     * session can be created. This starts a short-lived Composebox session to read its initial
     * {@link InputState}, then immediately closes it.
     */
    private @Nullable InputState fetchComposeboxInputState() {
        ComposeboxQueryControllerBridge bridge =
                ComposeboxQueryControllerBridge.create(mProfile, /* webContents= */ null);
        // No session can be created if, e.g., AIM is ineligible or disabled by policy; no tools
        // are available in that case.
        if (bridge == null) return null;
        try {
            // The initial input state is delivered synchronously while the session is created.
            return bridge.getInputStateSupplier().get();
        } finally {
            bridge.destroy();
        }
    }

    /**
     * Updates the previous visibility state of the voice search and lens buttons and records
     * metrics if their visibility has changed on the current page.
     *
     * @param isVoiceSearchButtonVisible The new visibility state of the voice search button.
     * @param isLensButtonVisible The new visibility state of the lens button.
     */
    private void updatePreviousButtonVisibilityAndRecordMetrics(
            boolean isVoiceSearchButtonVisible, boolean isLensButtonVisible) {
        int voiceSearchVisibleState = TriStateUtils.from(isVoiceSearchButtonVisible);
        int lensVisibleState = TriStateUtils.from(isLensButtonVisible);
        if (!mManager.isCurrentPage()
                || (mPreviousVoiceSearchButtonVisible == voiceSearchVisibleState
                        && mPreviousLensButtonVisible == lensVisibleState)) {
            return;
        }

        if (mPreviousLensButtonVisible != lensVisibleState) {
            LensMetrics.recordShown(LensEntryPoint.NEW_TAB_PAGE, isLensButtonVisible);
        }

        ComposeplateMetricsUtils.recordFakeSearchBoxImpression2();

        mPreviousVoiceSearchButtonVisible = voiceSearchVisibleState;
        mPreviousLensButtonVisible = lensVisibleState;
    }

    /**
     * @see InvalidationAwareThumbnailProvider#shouldCaptureThumbnail()
     */
    public boolean shouldCaptureThumbnail() {
        return mSnapshotTileGridChanged || mSnapshotSingleTabCardChanged;
    }

    /**
     * Should be called before a thumbnail of the parent view is captured.
     *
     * @see InvalidationAwareThumbnailProvider#captureThumbnail(Canvas)
     */
    public void onPreCaptureThumbnail() {
        if (mLogoCoordinator != null) mLogoCoordinator.endFadeAnimation();
        mSnapshotTileGridChanged = false;
        mSnapshotSingleTabCardChanged = false;
    }

    private boolean shouldShowLogo() {
        return mSearchProviderInfoDelegate.getSearchProviderHasLogo();
    }

    private boolean hasLoadCompleted() {
        return mHasShownView && mTilesLoaded;
    }

    /** Initialize the magic stack on NTP. */
    @VisibleForTesting
    void initializeHomeModules() {
        boolean isTrackingTabReady =
                mHomeSurfaceTracker != null && mHomeSurfaceTracker.isHomeSurfaceTab(mTab);
        // The magic stack is shown on every NTP. There are three cases:
        // 1) on any normal NewTabPage. Initialize the magic stack here.
        // 2) The home surface NewTabPage which is created via back operations. Initialize the
        // magic stack here, and re-show the single Tab card with the previously tracked Tab.
        // 3) The home surface NewTabPage which is created at startup. The magic stack will be
        // initialized later since its tracking Tab hasn't been available yet.
        // The launch type of a home surface NTP is TabLaunchType.FROM_STARTUP.
        if (isTrackingTabReady) {
            assumeNonNull(mHomeSurfaceTracker);
            // Case 2) on home surface NTP via back operations.
            showHomeSurfaceUiOnNtp(mHomeSurfaceTracker.getLastActiveTabToTrack());
        } else if (mTab.getLaunchType() != TabLaunchType.FROM_STARTUP) {
            // Case 1) on normal NTP.
            showHomeSurfaceUiOnNtp(null);
        }

        if (isTrackingTabReady) {
            ReturnToChromeUtil.recordHomeSurfaceShown();
        }
    }

    /**
     * Called to update the home modules.
     *
     * @param isLoaded Whether the host surface has been loaded.
     */
    void maybeUpdateHomeModules(boolean isLoaded) {
        if (isLoaded && mHomeModulesCoordinator != null) {
            mHomeModulesCoordinator.updateModules();
        }
    }

    /**
     * Shows the magic stack with the last active Tab if exists on the home surface NTP.
     *
     * @param mostRecentTab The last shown Tab if exists. It is non null for NTP home surface only.
     */
    public void showHomeSurfaceUiOnNtp(@Nullable Tab mostRecentTab) {
        if (mModuleRegistrySupplier.get() == null) {
            return;
        }

        if (mostRecentTab != null && !UrlUtilities.isNtpUrl(mostRecentTab.getUrl())) {
            mMostRecentTabSupplier.set(mostRecentTab);
        }

        Profile profile = mProfile;
        if (profile != null) {
            SetupListManager.getInstance().maybePrimeCompletionStatus(profile.getOriginalProfile());
        }

        if (!DeviceInfo.isDesktop() && mHomeModulesCoordinator == null) {
            initializeHomeModulesImpl();
        }
        if (mHomeModulesCoordinator != null) {
            mHomeModulesCoordinator.show(this::onHomeModulesShown);
        }
    }

    /**
     * Initializes the magic stack to show home modules on the current new tab page which is used as
     * the home surface.
     */
    @EnsuresNonNull({"mHomeModulesContainer", "mHomeModulesCoordinator"})
    private void initializeHomeModulesImpl() {
        mHomeModulesContainer =
                (ViewGroup)
                        ((ViewStub)
                                        mNewTabPageLayout.findViewById(
                                                R.id.home_modules_recycler_view_stub))
                                .inflate();
        mHomeModulesCoordinator =
                new HomeModulesCoordinator(
                        mActivity,
                        this,
                        mNewTabPageLayout,
                        HomeModulesConfigManager.getForProfile(mProfile),
                        mProfile,
                        assumeNonNull(mModuleRegistrySupplier.get()));

        if (SetupListManager.getInstance().isSetupListActive()) {
            mSetupListObserver =
                    () -> {
                        if (mHomeModulesCoordinator != null) {
                            mHomeModulesCoordinator.refreshModules();
                        }
                    };
            SetupListManager.getInstance().addObserver(mSetupListObserver);
        }
    }

    @VisibleForTesting
    void onHomeModulesShown(boolean isVisible) {
        assumeNonNull(mHomeModulesContainer);
        mHomeModulesContainer.setVisibility(isVisible ? View.VISIBLE : View.GONE);
    }

    private void onTabClicked(int tabId) {
        TabModelUtils.selectTabById(mTabModelSelector, tabId, TabSelectionType.FROM_USER);

        mTabModelSelector
                .getModel(false)
                .getTabRemover()
                .closeTabs(
                        TabClosureParams.closeTab(mTab).allowUndo(false).build(),
                        /* allowDialog= */ false);
        if (mHomeSurfaceTracker != null) {
            // Updates the mHomeSurfaceTracker since the Tab of the NTP is closed.
            mHomeSurfaceTracker.updateHomeSurfaceAndTrackingTabs(null, null);
        }
    }

    /** Shows the NTP theme tip bottom sheet. */
    void triggerCustomizationBottomSheet() {
        mNtpCustomizationCoordinator =
                NtpCustomizationCoordinatorFactory.getInstance()
                        .create(
                                mActivity,
                                mBottomSheetController,
                                mTab::getProfile,
                                NtpCustomizationCoordinator.BottomSheetType.THEME_TIP,
                                mWindowAndroid,
                                mModuleRegistrySupplier.get(),
                                mSnackbarManager);
        mNtpCustomizationCoordinator.showBottomSheet();
        NtpCustomizationUtils.setThemeTipBottomSheetShownTimestamp(
                mProfile, TimeUtils.currentTimeMillis());
    }

    // ModuleDelegateHost implementation

    @Override
    public @Nullable Point getContextMenuStartPoint() {
        return mContextMenuStartPosition;
    }

    @Override
    public @Nullable UiConfig getUiConfig() {
        return mIsLff ? mUiConfig : null;
    }

    @Override
    public void onUrlClicked(GURL gurl) {
        mTab.loadUrl(new LoadUrlParams(gurl));
    }

    @Override
    public void onTabSelected(int tabId) {
        onTabClicked(tabId);
    }

    @Override
    public void onCaptureThumbnailStatusChanged() {
        mSnapshotSingleTabCardChanged = true;
    }

    @Override
    public void customizeSettings() {
        NtpCustomizationCoordinatorFactory.getInstance()
                .create(
                        mActivity,
                        mBottomSheetController,
                        mTab::getProfile,
                        NtpCustomizationCoordinator.BottomSheetType.NTP_CARDS,
                        mWindowAndroid,
                        mModuleRegistrySupplier.get(),
                        mSnackbarManager)
                .showBottomSheet();
    }

    @Override
    public int getStartMargin() {
        boolean isInNarrowWindowOnLff =
                mIsLff
                        && NtpCustomizationUtils.isInNarrowWindowOnLff(
                                mIsLff, assumeNonNull(mUiConfig));
        int marginResourceId =
                isInNarrowWindowOnLff
                        ? R.dimen.ntp_search_box_lateral_margin_narrow_window_tablet
                        : R.dimen.mvt_container_lateral_margin;
        return mActivity.getResources().getDimensionPixelSize(marginResourceId);
    }

    @Override
    public @Nullable Tab getTrackingTab() {
        return mMostRecentTabSupplier.get();
    }

    @Override
    public boolean isHomeSurface() {
        // Can only show a local tab to resume if we we have a tracked tab. The presence of the
        // local tab to resume module is effectively what being a home surface is.
        return mMostRecentTabSupplier.get() != null;
    }

    @SuppressWarnings("NullAway")
    public void destroy() {
        if (mNtpCustomizationCoordinator != null) {
            mNtpCustomizationCoordinator.destroy();
            mNtpCustomizationCoordinator = null;
        }

        mMostRecentTabSupplier.set(null);

        if (mSearchEngineNameObserver != null) {
            mSearchEngineService.removeSearchEngineNameObserver(mSearchEngineNameObserver);
            mSearchEngineNameObserver = null;
        }

        if (mSearchEngineIconObserver != null) {
            mSearchEngineService.removeIconObserver(mSearchEngineIconObserver);
            mSearchEngineIconObserver = null;
        }

        if (mAiModeButtonUiConfigSupplier != null
                && mAiModeButtonUiConfigSupplierObserver != null) {
            mAiModeButtonUiConfigSupplier.removeObserver(mAiModeButtonUiConfigSupplierObserver);
            mAiModeButtonUiConfigSupplier = null;
            mAiModeButtonUiConfigSupplierObserver = null;
        }

        if (mAiModeButtonIconSupplier != null && mAiModeButtonIconSupplierObserver != null) {
            mAiModeButtonIconSupplier.removeObserver(mAiModeButtonIconSupplierObserver);
            mAiModeButtonIconSupplier = null;
            mAiModeButtonIconSupplierObserver = null;
        }

        if (mSigninPromoCoordinator != null) {
            mSigninPromoCoordinator.destroy();
            mSigninPromoCoordinator = null;
        }

        mModel.set(NewTabPageLayoutProperties.ON_LAYOUT_CHANGE_LISTENER, null);
        mOnLayoutChangeListener = null;

        if (mSetupListObserver != null) {
            SetupListManager.getInstance().removeObserver(mSetupListObserver);
            mSetupListObserver = null;
        }

        if (mHomeModulesCoordinator != null) {
            mHomeModulesCoordinator.destroy();
            mHomeModulesCoordinator = null;
        }

        if (mHomeModulesContainer != null) {
            mHomeModulesContainer = null;
        }

        if (mComposeplateCoordinator != null) {
            mComposeplateCoordinator.destroy();
            mComposeplateCoordinator = null;
        }

        if (mNtpSearchBox != null) {
            mModel.set(NewTabPageLayoutProperties.SEARCH_BOX_VIEW, null);
            mNtpSearchBox.destroy();
            mNtpSearchBox = null;
        }

        if (mMostVisitedTilesCoordinator != null) {
            mMostVisitedTilesCoordinator.destroy();
            mMostVisitedTilesCoordinator = null;
        }

        if (mLogoCoordinator != null) {
            mLogoCoordinator.destroy();
            mLogoCoordinator = null;
        }

        if (mOnLogoAvailableCallback != null) {
            mOnLogoAvailableCallback = null;
        }

        if (mDisplayStyleObserver != null) {
            if (mUiConfig != null) {
                mUiConfig.removeObserver(mDisplayStyleObserver);
            }
            mDisplayStyleObserver = null;
        }
        mUiConfig = null;

        if (mSideUiStateProvider != null) {
            mSideUiStateProvider.removeObserver(mSideUiObserver);
            mSideUiStateProvider = null;
        }

        if (mNtpCustomizationConfigManager != null && mHomepageStateListener != null) {
            mNtpCustomizationConfigManager.removeListener(mHomepageStateListener);
            mHomepageStateListener = null;
        }
        mNtpCustomizationConfigManager = null;

        mModel.set(NewTabPageLayoutProperties.DELEGATE, null);

        mSearchBoxScrollListener = null;
        mScrollDelegate = null;

        if (mCallbackController != null) {
            mCallbackController.destroy();
            mCallbackController = null;
        }
    }

    /**
     * Records UMA for the NTP being shown. This includes a fresh page load or being brought to the
     * foreground.
     */
    void recordNtpShown() {
        if (mComposeplateCoordinator != null) {
            mComposeplateCoordinator.recordButtonsImpression();
        }
    }

    /**
     * Calculates the lateral margin to apply to the MVT container to match the Feed card bounds.
     *
     * <p>NewTabPageLayout (inside the Discover Feed scroll container) may be assigned negative
     * lateral margins so that other container Views can keep their margin / padding settings.
     *
     * <p>Meanwhile, Feeds exists outside of NewTabPageLayout. So for a View inside NewTabPageLayout
     * to align with Feeds, we'd need to compensate for the negative margin by subtracing it. This
     * approach should work for all phone orientations, wide screens, and tablet configurations.
     *
     * @return The lateral margin, in pixels.
     */
    @VisibleForTesting
    int getLateralMarginToMatchFeeds() {
        // Value is non-negative, since the compensation margin is non-positive.
        return -FeedStreamViewResizerUtils.getFeedNtpCompensationMargin(
                mActivity.getResources(), assertNonNull(mUiConfig));
    }

    /** Unifies the layout widths of the New Tab Page elements. */
    private void unifyElementWidths(int width) {
        // Search Provider Logo spans the full available width to properly support wide doodles.
        if (mLogoCoordinator != null) {
            mLogoCoordinator.setLayoutWidth(width);
        }

        int searchBoxWidth = Math.min(width - mSearchBoxTwoSideMargin, mSearchBoxMaxWidth);

        // Search Box always receives a capped layout width to maintain central focus.
        if (mNtpSearchBox != null) {
            mNtpSearchBox.setLayoutWidth(searchBoxWidth);
        }

        int mvtWidth = mIsLff ? (width - getLateralMarginToMatchFeeds() * 2) : searchBoxWidth;
        if (mIsBesideMvtModuleEnabled) {
            mModel.set(
                    NewTabPageLayoutProperties.COMPOSEPLATE_AND_MVT_CONTAINER_WIDTH_PX, mvtWidth);
        } else {
            // Composeplate is capped to align perfectly with the Search Box.
            if (mComposeplateCoordinator != null) {
                mComposeplateCoordinator.setLayoutWidth(searchBoxWidth);
            }

            // Most Visited Tiles: Match Feeds width on Tablet, and Search Box on Phone.
            if (mMostVisitedTilesCoordinator != null) {
                mMostVisitedTilesCoordinator.updateMvtWidth(width, mvtWidth);
            }
        }

        if (mSigninPromoCoordinator != null) {
            mSigninPromoCoordinator.setLateralMargins(getStartMargin());
        }

        mContextMenuStartPosition = null;
    }

    LogoCoordinator getLogoCoordinatorForTesting() {
        return assertNonNull(mLogoCoordinator);
    }

    public boolean isMagicStackVisibleForTesting() {
        if (mHomeModulesContainer == null) return false;

        return mHomeModulesContainer.getVisibility() == View.VISIBLE;
    }

    public boolean getSnapshotSingleTabCardChangedForTesting() {
        return mSnapshotSingleTabCardChanged;
    }

    public int getSearchBoxTwoSideMarginForTesting() {
        return mSearchBoxTwoSideMargin;
    }

    private void onDisplayStyleChanged(UiConfig.DisplayStyle newDisplayStyle) {
        if (!mIsLff) {
            // Logo and Doodle have different top margin on landscape and portrait modes on phones,
            // update when the screen rotates.
            setLogoTopMargin();
            setComposeplateButtonSpacing();
            return;
        }

        updateDoodleOnTablet();
        // The search box margins and the composeplate layout change at window widths that don't
        // match any display style. They are still updated here, since UiConfig notifies its
        // observers on every configuration change, size change and horizontal inset change, even
        // if the display style stays the same.
        updateSearchBoxTwoSideMargin();
        if (mComposeplateCoordinator != null) {
            mComposeplateCoordinator.updateIsInNarrowWindow(
                    assertNonNull(mUiConfig).getHorizontalInset());
        }
        // Request a layout pass to trigger onMeasure(), which acts as the single source of
        // truth to calculate and uniformly apply the bounded widths to all NTP elements.
        ViewUtils.requestLayout(mNewTabPageLayout, "NewTabPageCoordinator.onDisplayStyleChanged");
    }

    /**
     * Updates the spacing of the composeplate buttons, which depends on the available window width
     * on phones, e.g., after a screen rotation or a split-screen resize.
     */
    private void setComposeplateButtonSpacing() {
        if (mComposeplateCoordinator == null) return;

        mComposeplateCoordinator.onDisplayStyleChanged();
    }

    private int getSideUiWidthDp() {
        if (mSideUiStateProvider == null) return 0;
        return getSideUiWidthDp(mSideUiStateProvider.getCurrentSideUiSpecs());
    }

    private int getSideUiWidthDp(SideUiSpecs sideUiSpecs) {
        int sideUiWidthPx =
                sideUiSpecs.getReservedWidth(AnchorSide.LEFT)
                        + sideUiSpecs.getReservedWidth(AnchorSide.RIGHT);
        float density = mActivity.getResources().getDisplayMetrics().density;
        return Math.round(sideUiWidthPx / density);
    }

    /**
     * Updates the {@link UiConfig}'s horizontal inset to account for the given {@link SideUiSpecs}.
     *
     * @param sideUiSpecs The {@link SideUiSpecs} to apply.
     */
    private void updateUiConfigInsetForSideUi(SideUiSpecs sideUiSpecs) {
        if (mUiConfig != null) {
            mUiConfig.setHorizontalInset(getSideUiWidthDp(sideUiSpecs));
        }
    }

    /**
     * Adjusts the doodle size while the tablet transitions to or from a multi-screen layout,
     * ensuring the change occurs post-logo initialization.
     */
    private void updateDoodleOnTablet() {
        if (!mIsLff || mLogoCoordinator == null) return;

        mLogoCoordinator.updateDoodleOnTablet(
                mSearchProviderInfoDelegate.getShowingNonStandardGoogleLogo());
    }

    private void updateSearchBoxTwoSideMargin() {
        mSearchBoxTwoSideMargin =
                NtpCustomizationUtils.getSearchBoxTwoSideMargin(
                        mActivity.getResources(), assertNonNull(mUiConfig), mIsLff);
    }

    /**
     * Called when the layout changes between edge-to-edge and standard.
     *
     * @param systemTopInset The system's top inset, i.e., the height of the Status bar. It is
     *     always bigger than 0.
     * @param supportsEdgeToEdgeOnTop Determines if the NTP should consume this top inset, extending
     *     itself to the Status bar area.
     */
    void onToEdgeChange(int systemTopInset, boolean supportsEdgeToEdgeOnTop) {
        // Exits early if the NTP's top padding doesn't require adjustment.
        if (NtpCustomizationUtils.shouldSkipTopInsetsChange(
                mTopInset, systemTopInset, supportsEdgeToEdgeOnTop)) {
            return;
        }

        mTopInset = supportsEdgeToEdgeOnTop ? systemTopInset : 0;
        mCurrentNtpFakeSearchBoxTransitionStartOffset =
                getNtpSearchBoxTransitionStartOffset(
                                !mSearchProviderInfoDelegate.getSearchProviderHasLogo())
                        + mTopInset;

        int toolbarHeightNoShadow =
                mActivity.getResources().getDimensionPixelSize(R.dimen.toolbar_height_no_shadow);
        // Top padding is applied to the NTP layout, ensuring all UI components remain in their
        // original positions after Status bar is hidden.
        mModel.set(NewTabPageLayoutProperties.TOP_INSET_PX, toolbarHeightNoShadow + mTopInset);
    }

    /** Called when a customized background image is selected or deselected. */
    void onCustomizedBackgroundChanged() {
        // If composeplate view flags haven't been initialized yet or the fake search box hasn't
        // been initialized, returns now.
        // It is fine to skip applyWhiteBackground() on the search box
        // because applyWhiteBackground() will be called immediately after the mNtpSearchBox
        // is initialized.
        if (mCanShowComposeplateButton == TriState.NOT_SET || mNtpSearchBox == null) {
            return;
        }

        updateSearchBoxBackground();
        updateComposeplateBackground();
    }

    private void updateSearchBoxBackground() {
        boolean desiredState = shouldApplyWhiteBackgroundOnSearchBox();
        if (shouldUpdateBackground(desiredState, mIsWhiteBackgroundOnSearchBoxApplied)) {
            mIsWhiteBackgroundOnSearchBoxApplied = TriStateUtils.from(desiredState);
            assertNonNull(mNtpSearchBox);
            mNtpSearchBox.applyWhiteBackground(desiredState);
        }
    }

    private void updateComposeplateBackground() {
        if (mComposeplateCoordinator == null || mIsBesideMvtModuleEnabled) return;

        boolean desiredState = NtpCustomizationUtils.shouldApplyWhiteBackgroundOnComposeplate();
        if (shouldUpdateBackground(desiredState, mIsWhiteBackgroundOnComposeplateApplied)) {
            mIsWhiteBackgroundOnComposeplateApplied = TriStateUtils.from(desiredState);
            mComposeplateCoordinator.applyWhiteBackground(desiredState);
        }
    }

    private boolean shouldUpdateBackground(boolean desiredState, @TriState int currentState) {
        // On initial creation, update the background if a customized image is selected or if
        // NTP Aurora is enabled to configure the dynamic background and shadow on startup.
        if (currentState == TriState.NOT_SET) {
            // When NTP Aurora is launched, remove `|| NewTabPageUtils.isNtpAuroraEnabled()` here
            // and change the default background in the layout XML directly.
            return desiredState || NewTabPageUtils.isNtpAuroraEnabled();
        }
        // If the background has been updated before and it should remain the same, returns false.
        return TriStateUtils.from(desiredState) != currentState;
    }

    private NtpCustomizationConfigManager getNtpCustomizationConfigManager() {
        if (mNtpCustomizationConfigManager == null) {
            mNtpCustomizationConfigManager = NtpCustomizationConfigManager.getInstance();
        }
        return mNtpCustomizationConfigManager;
    }

    private NtpCustomizationPromoManager getNtpCustomizationPromoManager() {
        if (mNtpCustomizationPromoManager == null) {
            mNtpCustomizationPromoManager = NtpCustomizationPromoManager.getForProfile(mProfile);
        }
        return mNtpCustomizationPromoManager;
    }

    // Called when NTP theme customization is enabled to add a HomepageStateListener.
    private void initHomepageStateListener() {
        mHomepageStateListener =
                new HomepageStateListener() {
                    @Override
                    public void onBackgroundImageChanged(
                            Bitmap originalBitmap,
                            BackgroundImageInfo backgroundImageInfo,
                            boolean fromInitialization,
                            @NtpBackgroundType int oldType,
                            @NtpBackgroundType int newType) {
                        onBackgroundChangedImpl(/* applyWhiteBackgroundOnSearchBox= */ true);
                    }

                    @Override
                    public void onBackgroundColorChanged(
                            @Nullable NtpThemeColorInfo ntpThemeColorInfo,
                            @ColorInt int backgroundColor,
                            boolean fromInitialization,
                            @NtpBackgroundType int oldType,
                            @NtpBackgroundType int newType) {
                        onBackgroundChangedImpl(/* applyWhiteBackgroundOnSearchBox= */ false);
                    }

                    @Override
                    public void onBackgroundReset(@NtpBackgroundType int oldType) {
                        onBackgroundChangedImpl(/* applyWhiteBackgroundOnSearchBox= */ false);
                    }
                };
        getNtpCustomizationConfigManager()
                .addListener(mHomepageStateListener, mActivity, /* skipNotify= */ false);
    }

    private void onBackgroundChangedImpl(boolean applyWhiteBackgroundOnSearchBox) {
        if (!mIsLff) {
            mUseLightIconTint = applyWhiteBackgroundOnSearchBox;
        }
        onCustomizedBackgroundChanged();
    }

    /** Initializes whether to use a light tint color on icons of toolbar and status bar. */
    private void initUseLightIconTint() {
        if (mIsLff) return;

        @NtpBackgroundType int imageType = getNtpCustomizationConfigManager().getBackgroundType();
        mUseLightIconTint =
                imageType == NtpBackgroundType.IMAGE_FROM_DISK
                        || imageType == NtpBackgroundType.THEME_COLLECTION;
    }

    /** Returns whether this NTP is eligible for top edge-to-edge customization. */
    boolean supportsEnableEdgeToEdgeOnTop() {
        return mSupportsEnableEdgeToEdgeOnTop;
    }

    /** Returns whether this NTP currently draws edge-to-edge into the top system bar area. */
    boolean supportsEdgeToEdgeOnTop() {
        return mSupportsEnableEdgeToEdgeOnTop
                && getNtpCustomizationConfigManager().getBackgroundType()
                        != NtpBackgroundType.DEFAULT;
    }

    /** Returns whether toolbar and status bar icons should use a light tint on this NTP. */
    boolean useLightIconTint() {
        return mUseLightIconTint;
    }

    /** Returns the top inset of the NTP. */
    int getTopInset() {
        return mTopInset;
    }

    /** Returns the vertical inset applied to search box bounds. */
    int getSearchBoxBoundsVerticalInset() {
        return mSearchBoxBoundsVerticalInset;
    }

    NewTabPageLayout getNewTabPageLayout() {
        return mNewTabPageLayout;
    }

    public @Nullable HomeModulesCoordinator getHomeModulesCoordinatorForTesting() {
        return mHomeModulesCoordinator;
    }

    public PropertyModel getModelForTesting() {
        return mModel;
    }

    public @Nullable ViewGroup getHomeModulesContainerForTesting() {
        return mHomeModulesContainer;
    }

    public static void setCountForTesting(Profile profile, int count) {
        sCountMap.getForProfile(profile, p -> new int[1])[0] = count;
        ResettersForTesting.register(sCountMap::destroy);
    }

    void setSearchBoxCoordinatorForTesting(SearchBoxCoordinator searchBoxCoordinator) {
        mNtpSearchBox = searchBoxCoordinator;
    }

    void setLogoCoordinatorForTesting(LogoCoordinator logoCoordinator) {
        mLogoCoordinator = logoCoordinator;
    }

    void setMostVisitedTilesCoordinatorForTesting(
            MostVisitedTilesCoordinator mostVisitedTilesCoordinator) {
        mMostVisitedTilesCoordinator = mostVisitedTilesCoordinator;
    }

    void setComposeplateCoordinatorForTesting(ComposeplateCoordinator composeplateCoordinator) {
        mComposeplateCoordinator = composeplateCoordinator;
    }

    void setIsComposeplateEnabledForTesting(@TriState int enabled) {
        mCanShowComposeplateButton = enabled;
    }

    @TriState
    int getIsComposeplateEnabledForTesting() {
        return mCanShowComposeplateButton;
    }

    @Nullable ComposeplateCoordinator getComposeplateCoordinatorForTesting() {
        return mComposeplateCoordinator;
    }

    void setIsWhiteBackgroundOnSearchBoxApplied(@TriState int applied) {
        mIsWhiteBackgroundOnSearchBoxApplied = applied;
    }

    void setIsWhiteBackgroundOnComposeplateApplied(@TriState int applied) {
        mIsWhiteBackgroundOnComposeplateApplied = applied;
    }

    SearchProviderInfoDelegate getSearchProviderInfoDelegateForTesting() {
        return mSearchProviderInfoDelegate;
    }
}
