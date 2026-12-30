// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.history;

import static androidx.test.espresso.intent.matcher.IntentMatchers.hasAction;
import static androidx.test.espresso.matcher.ViewMatchers.assertThat;

import static org.hamcrest.Matchers.allOf;
import static org.hamcrest.Matchers.equalTo;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.animation.ValueAnimator;
import android.app.Activity;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.content.pm.PackageManager.NameNotFoundException;
import android.content.res.Resources;
import android.os.Build.VERSION_CODES;
import android.provider.Browser;
import android.view.MenuItem;
import android.view.View;
import android.view.View.MeasureSpec;
import android.view.ViewGroup;
import android.view.accessibility.AccessibilityNodeInfo;
import android.widget.EditText;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import androidx.activity.OnBackPressedDispatcher;
import androidx.lifecycle.LifecycleOwner;
import androidx.recyclerview.widget.RecyclerView;
import androidx.recyclerview.widget.RecyclerView.ViewHolder;
import androidx.test.espresso.intent.matcher.IntentMatchers;
import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.hamcrest.Matcher;
import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.ParameterizedRobolectricTestRunner;
import org.robolectric.ParameterizedRobolectricTestRunner.Parameters;
import org.robolectric.annotation.Config;

import org.chromium.base.FeatureOverrides;
import org.chromium.base.ThreadUtils;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.test.BaseRobolectricTestRule;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.app.download.home.DownloadActivity;
import org.chromium.chrome.browser.back_press.BackPressHelper;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.device_lock.DeviceLockActivityLauncherImpl;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.glic.GlicEnablingJni;
import org.chromium.chrome.browser.glic.GlicKeyedService;
import org.chromium.chrome.browser.glic.GlicKeyedServiceFactory;
import org.chromium.chrome.browser.history.FilterSheetCoordinator.FilterItem;
import org.chromium.chrome.browser.history.HistoryContentManager.ActorFilter;
import org.chromium.chrome.browser.history.HistoryProvider.TimePeriodOption;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.signin.SigninAndHistorySyncActivityLauncherImpl;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.tabmodel.document.ChromeAsyncTabLauncher;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.test.util.browser.signin.AccountManagerTestRule;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.widget.DateDividedAdapter;
import org.chromium.components.browser_ui.widget.MoreProgressButton;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.components.browser_ui.widget.selectable_list.SelectableItemViewBase;
import org.chromium.components.browser_ui.widget.selectable_list.SelectableItemViewHolder;
import org.chromium.components.browser_ui.widget.selectable_list.SelectableListLayout;
import org.chromium.components.browser_ui.widget.selectable_list.SelectableListToolbar.NavigationButton;
import org.chromium.components.browser_ui.widget.selectable_list.SelectionDelegate;
import org.chromium.components.critical_actions.ActionType;
import org.chromium.components.critical_actions.OpenConversationResult;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.favicon.LargeIconBridge;
import org.chromium.components.favicon.LargeIconBridgeJni;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.test.util.TestAccounts;
import org.chromium.components.sync.SyncService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.user_prefs.UserPrefsJni;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.DeviceInput;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collection;
import java.util.Date;
import java.util.List;
import java.util.Map;
import java.util.function.Supplier;

/**
 * Tests the History UI.
 *
 * <p>TODO(crbug.com/493130564): Revert to regular runner after
 * MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS launch.
 */
@RunWith(ParameterizedRobolectricTestRunner.class)
@DisableFeatures({
    ChromeFeatureList.APP_SPECIFIC_HISTORY,
    ChromeFeatureList.ANDROID_DESKTOP_HISTORY_LAYOUT,
    ChromeFeatureList.BROWSING_HISTORY_FILTER_BY_ACTOR,
    ChromeFeatureList.BROWSING_HISTORY_FILTER_BY_DEVICE,
    ChromeFeatureList.BROWSING_HISTORY_FILTER_BY_DOMAIN_V2,
    ChromeFeatureList.BROWSING_HISTORY_FILTER_BY_TIME,
    ChromeFeatureList.CRITICAL_ACTION_HISTORY
})
public class HistoryUiTest {
    private static final int PAGE_INCREMENT = 2;
    private static final String HISTORY_SEARCH_QUERY = "some page";

    @Rule(order = Rule.DEFAULT_ORDER - 1)
    public final BaseRobolectricTestRule mBaseRule = new BaseRobolectricTestRule();

    @Parameters(name = "{index}_isIdentityMgr={0}")
    public static Collection parameters() {
        return Arrays.asList(false, true);
    }

    @Rule public AccountManagerTestRule mAccountManagerTestRule = new AccountManagerTestRule();
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    private StubbedHistoryProvider mHistoryProvider;
    private HistoryAdapter mAdapter;
    private HistoryManager mHistoryManager;
    private final List<HistoryManager> mCreatedHistoryManagers = new ArrayList<>();
    private HistoryContentManager mContentManager;
    private RecyclerView mRecyclerView;
    private Activity mActivity;
    private UserActionTester mUserActionTester;

    private HistoryItem mItem1;
    private HistoryItem mItem2;
    private int mHeight;
    private OnBackPressedDispatcher mOnBackPressedDispatcher;
    private LifecycleOwner mLifecycleOwner;
    private BackPressManager mBackPressManager;
    private final boolean mIsIdentityManagerSourceOfAccounts;

    @Mock private WindowAndroid mWindowAndroid;
    @Mock private SnackbarManager mSnackbarManager;
    @Captor private ArgumentCaptor<Snackbar> mSnackbarCaptor;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private Supplier<ModalDialogManager> mModalDialogManagerSupplier;
    @Mock private Supplier<HistoryProvider> mHistoryProviderSupplier;
    @Mock private ActivityResultTracker mActivityResultTracker;
    @Mock private Profile mProfile;
    @Mock private Profile mIncognitoProfile;
    @Mock LargeIconBridge.Natives mMockLargeIconBridgeJni;
    @Mock private UserPrefs.Natives mUserPrefsJni;
    private final PrefService mPrefService = PrefService.createForTesting();
    @Mock private IdentityServicesProvider mIdentityService;
    @Mock private SigninManager mSigninManager;
    @Mock private IdentityManager mIdentityManager;
    @Mock private SyncService mSyncService;
    @Mock private TemplateUrlService mTemplateUrlService;
    @Mock private PackageManager mPackageManager;
    @Mock private FilterSheetCoordinator<String> mAppFilterSheet;
    @Mock private FilterSheetCoordinator<List<String>> mClientFilterSheet;
    @Mock private FilterSheetCoordinator<TimePeriodOption> mTimePeriodFilterSheet;
    @Mock private ApplicationInfo mPackageAppInfo;
    @Mock private GlicEnabling.Natives mGlicEnablingJni;
    @Mock private GlicKeyedService mGlicKeyedService;
    @Mock private BrowsingHistoryBridge.Natives mBrowsingHistoryBridgeJni;

    public static Matcher<Intent> hasData(GURL uri) {
        return IntentMatchers.hasData(uri.getSpec());
    }

    public HistoryUiTest(boolean isIdentityManagerSourceOfAccounts) {
        mIsIdentityManagerSourceOfAccounts = isIdentityManagerSourceOfAccounts;
    }

    @Before
    public void setUp() throws Exception {
        mUserActionTester = new UserActionTester();
        FeatureOverrides.overrideFlag(
                SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS,
                mIsIdentityManagerSourceOfAccounts);
        mHistoryProvider = new StubbedHistoryProvider();
        long timestamp = new Date().getTime();
        mItem1 = StubbedHistoryProvider.createHistoryItem(0, timestamp);
        mItem2 = StubbedHistoryProvider.createHistoryItem(1, timestamp);
        mHistoryProvider.addItem(mItem1);
        mHistoryProvider.addItem(mItem2);

        ProfileManager.setLastUsedProfileForTesting(mProfile);

        LargeIconBridgeJni.setInstanceForTesting(mMockLargeIconBridgeJni);
        doReturn(1L).when(mMockLargeIconBridgeJni).init();
        UserPrefsJni.setInstanceForTesting(mUserPrefsJni);
        doReturn(mProfile).when(mProfile).getOriginalProfile();
        doReturn(mPrefService).when(mUserPrefsJni).get(mProfile);
        mPrefService.setBoolean(Pref.ALLOW_DELETING_BROWSER_HISTORY, true);
        mPrefService.setBoolean(HistoryManager.HISTORY_CLUSTERS_VISIBLE_PREF, true);
        mPrefService.setBoolean(Pref.HISTORY_HOME_SHOW_INFO, true);
        IdentityServicesProvider.setInstanceForTests(mIdentityService);
        doReturn(mSigninManager).when(mIdentityService).getSigninManager(mProfile);
        doReturn(mIdentityManager).when(mIdentityService).getIdentityManager(mProfile);
        SyncServiceFactory.setInstanceForTesting(mSyncService);
        IncognitoUtils.setEnabledForTesting(true);
        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);
        // The actor filter is only shown when Glic web actuation is available for the profile.
        GlicEnablingJni.setInstanceForTesting(mGlicEnablingJni);
        doReturn(true).when(mGlicEnablingJni).isEnabledAndConsentForProfile(mProfile);
        GlicKeyedServiceFactory.setForTesting(mGlicKeyedService);
        doReturn(true).when(mGlicKeyedService).getUserEnabledActuationOnWeb();
        BrowsingHistoryBridgeJni.setInstanceForTesting(mBrowsingHistoryBridgeJni);
        doAnswer(
                        inv ->
                                ChromeFeatureList.isEnabled(
                                        ChromeFeatureList.BROWSING_HISTORY_FILTER_BY_DEVICE))
                .when(mBrowsingHistoryBridgeJni)
                .isBrowsingHistoryFilterByDeviceEnabled();
        mActivityScenarioRule
                .getScenario()
                .onActivity(
                        activity -> {
                            mActivity = activity;
                            mOnBackPressedDispatcher = activity.getOnBackPressedDispatcher();
                            mLifecycleOwner = activity;
                        });
        boolean isAppSpecificHistoryEnabled =
                ChromeFeatureList.isEnabled(ChromeFeatureList.APP_SPECIFIC_HISTORY);
        mBackPressManager = new BackPressManager();
        mHistoryManager = createHistoryManager();
        mContentManager = mHistoryManager.getContentManagerForTests();
        mAdapter = mContentManager.getAdapter();
        mRecyclerView = mContentManager.getRecyclerView();

        // Layout the recycler view with ample height so that we can measure how much height it
        // needs to fully display its initial set of items.
        mRecyclerView.measure(0, 0);
        mRecyclerView.layout(0, 0, 600, 1000);
        // Constrain the recycler view to only the height it needs and lay it out again.
        mHeight = mRecyclerView.getMeasuredHeight();
        layoutRecyclerView();

        // App-specific history always enables the privacy disclaimer header item.
        int expectedItemCount = 4 + (isAppSpecificHistoryEnabled ? 1 : 0);

        Assert.assertEquals(expectedItemCount, mAdapter.getItemCount());

        BackPressHelper.create(mLifecycleOwner, mOnBackPressedDispatcher, mHistoryManager);
    }

    private HistoryManager createHistoryManager() {
        return createHistoryManager(
                /* clientPackageName= */ null,
                /* launchedForApp= */ false,
                /* showAppFilter= */ ChromeFeatureList.isEnabled(
                        ChromeFeatureList.APP_SPECIFIC_HISTORY));
    }

    private HistoryManager createHistoryManager(
            String clientPackageName, boolean launchedForApp, boolean showAppFilter) {
        HistoryManager historyManager =
                new HistoryManager(
                        mProfile,
                        mWindowAndroid,
                        mActivity,
                        /* isSeparateActivity= */ true,
                        mSnackbarManager,
                        SupplierUtils.of(mBottomSheetController),
                        /* modalDialogManagerSupplier= */ mModalDialogManagerSupplier,
                        /* activityResultTracker= */ mActivityResultTracker,
                        /* tabSupplier= */ null,
                        SupplierUtils.of(mHistoryProvider),
                        new HistoryUmaRecorder(),
                        clientPackageName,
                        /* shouldShowClearData= */ true,
                        launchedForApp,
                        showAppFilter,
                        /* shouldClusterByDomain= */ false,
                        /* openHistoryItemCallback= */ null,
                        /* edgeToEdgePadAdjusterGenerator= */ null,
                        new ChromeAsyncTabLauncher(/* incognito= */ false, mActivity),
                        new ChromeAsyncTabLauncher(/* incognito= */ true, mActivity),
                        new HistoryUrlOpenerImpl(mActivity, launchedForApp),
                        CriticalActionLinkoutLauncherImpl::new,
                        SigninAndHistorySyncActivityLauncherImpl.get(),
                        DeviceLockActivityLauncherImpl.get());
        mCreatedHistoryManagers.add(historyManager);
        return historyManager;
    }

    @After
    public void tearDown() {
        for (HistoryManager historyManager : mCreatedHistoryManagers) {
            historyManager.onDestroyed();
        }
        mUserActionTester.tearDown();
    }

    @Test
    public void testRemove_SingleItem() throws Exception {
        final HistoryItemView itemView = (HistoryItemView) getItemView(2);

        itemView.getRemoveButtonForTests().performClick();

        // Check that one item was removed.
        RobolectricUtil.runAllBackgroundAndUi();
        Assert.assertEquals(1, mHistoryProvider.markItemForRemovalCallback.getCallCount());
        Assert.assertEquals(1, mHistoryProvider.removeItemsCallback.getCallCount());
        Assert.assertEquals(3, mAdapter.getItemCount());
        Assert.assertEquals(View.VISIBLE, mRecyclerView.getVisibility());
        Assert.assertEquals(View.GONE, mHistoryManager.getEmptyViewForTests().getVisibility());
    }

    @Test
    public void testIncognitoPlaceholderDefaultFocusHighlightDisabled() {
        doReturn(true).when(mProfile).isOffTheRecord();
        HistoryManager incognitoManager = createHistoryManager();
        ViewGroup placeholderView = incognitoManager.getView();
        ScrollView scrollView = (ScrollView) placeholderView.getChildAt(1);

        Assert.assertTrue(placeholderView.isFocusable());
        Assert.assertTrue(placeholderView.isFocusableInTouchMode());
        Assert.assertFalse(placeholderView.getDefaultFocusHighlightEnabled());
        Assert.assertFalse(scrollView.getDefaultFocusHighlightEnabled());
    }

    @Test
    public void testSparkVisibility() {
        // Use a timestamp older than the ones in setUp() to ensure they appear after Item 1 and 2.
        long timestamp = mItem2.getTimestamp() - 1000;

        // Item with spark (actor visit, not blocked)
        HistoryItem actorItem =
                StubbedHistoryProvider.createHistoryItem(
                        0, timestamp, /* blockedVisit= */ false, /* isActorVisit= */ true);

        // Item without spark (not actor visit)
        HistoryItem nonActorItem =
                StubbedHistoryProvider.createHistoryItem(
                        1, timestamp - 1, /* blockedVisit= */ false, /* isActorVisit= */ false);

        // Item without spark (actor visit, but blocked)
        HistoryItem blockedActorItem =
                StubbedHistoryProvider.createHistoryItem(
                        2, timestamp - 2, /* blockedVisit= */ true, /* isActorVisit= */ true);

        mHistoryProvider.addItem(actorItem);
        mHistoryProvider.addItem(nonActorItem);
        mHistoryProvider.addItem(blockedActorItem);

        mAdapter.startLoadingItems();
        RobolectricUtil.runAllBackgroundAndUi();

        // Recalculate height and layout to ensure all items are visible.
        mRecyclerView.measure(0, 0);
        mHeight = mRecyclerView.getMeasuredHeight();
        layoutRecyclerView();

        // The items are added after the initial ones in setUp().
        // setUp() adds 2 items. They are at position 2 and 3.
        // New items are at 4, 5, 6 because they have older timestamps.
        Assert.assertEquals(7, mAdapter.getItemCount());

        HistoryItemView actorView = (HistoryItemView) getItemView(4);
        Assert.assertEquals(actorItem, actorView.getItem());
        Assert.assertEquals(View.VISIBLE, actorView.getSparkContainerForTests().getVisibility());

        // Select the actor visit item and check that the spark is hidden.
        toggleItemSelection(4);
        Assert.assertEquals(View.GONE, actorView.getSparkContainerForTests().getVisibility());

        // Unselect the actor visit item and check that the spark is shown again.
        toggleItemSelection(4);
        Assert.assertEquals(View.VISIBLE, actorView.getSparkContainerForTests().getVisibility());

        HistoryItemView nonActorView = (HistoryItemView) getItemView(5);
        Assert.assertEquals(nonActorItem, nonActorView.getItem());
        Assert.assertEquals(View.GONE, nonActorView.getSparkContainerForTests().getVisibility());

        HistoryItemView blockedActorView = (HistoryItemView) getItemView(6);
        Assert.assertEquals(blockedActorItem, blockedActorView.getItem());
        Assert.assertEquals(
                View.GONE, blockedActorView.getSparkContainerForTests().getVisibility());
    }

    /**
     * Returns a new item with 2 critical actions, which is older than the items added in setUp(),
     * so that it's shown after them.
     */
    private HistoryItem createItemWithCriticalActions() {
        long timestamp = mItem2.getTimestamp() - 1000;
        GURL url = JUnitTestGURLs.URL_1;
        return new HistoryItem(
                url,
                "www.one.com",
                "Bar",
                /* appId= */ null,
                timestamp,
                Map.of(url, new long[] {timestamp * 1000}),
                /* blockedVisit= */ false,
                /* isActorVisit= */ true,
                List.of(
                        new CriticalAction("id1", 1, "Filled a form", "tooltip1"),
                        new CriticalAction("id2", 5, "Used a password", "tooltip2")));
    }

    private void loadItems() {
        mAdapter.startLoadingItems();
        RobolectricUtil.runAllBackgroundAndUi();
        mRecyclerView.measure(0, 0);
        mHeight = mRecyclerView.getMeasuredHeight();
        layoutRecyclerView();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CRITICAL_ACTION_HISTORY)
    public void testCriticalActions() {
        HistoryItem itemWithActions = createItemWithCriticalActions();
        HistoryItem itemWithoutActions =
                StubbedHistoryProvider.createHistoryItem(
                        1,
                        itemWithActions.getTimestamp() - 1,
                        /* blockedVisit= */ false,
                        /* isActorVisit= */ true);
        mHistoryProvider.addItem(itemWithActions);
        mHistoryProvider.addItem(itemWithoutActions);
        loadItems();

        // The new items come after the 2 items added in setUp() (positions 2 and 3).
        HistoryItemView view = (HistoryItemView) getItemView(4);
        Assert.assertEquals(itemWithActions, view.getItem());
        ImageView expandIcon = view.getCriticalActionsExpandIcon();
        Assert.assertEquals(View.VISIBLE, expandIcon.getVisibility());
        Assert.assertTrue(expandIcon.isClickable());
        Assert.assertEquals("2 key browsing actions", expandIcon.getContentDescription());
        // The expand icon is placed right before the remove button.
        ViewGroup row = (ViewGroup) expandIcon.getParent();
        Assert.assertEquals(
                row.indexOfChild(view.getRemoveButtonForTests()) - 1, row.indexOfChild(expandIcon));
        // The panel container is placed below the row, rather than inside it.
        ViewGroup panelContainer = view.getCriticalActionsContainer();
        Assert.assertEquals(row.getParent(), panelContainer.getParent());
        Assert.assertNotNull(
                panelContainer.findViewById(
                        org.chromium.chrome.browser.history.R.id.critical_actions_panel));
        // Collapsed by default.
        Assert.assertEquals(View.GONE, panelContainer.getVisibility());
        Assert.assertEquals(0f, expandIcon.getRotation(), 0f);
        assertClickActionLabel(expandIcon, "Expand section");
        // The row keeps its default click action, which opens the page.
        assertClickActionLabel(view, /* expectedLabel= */ null);
        layoutRecyclerView();
        int collapsedStartIconTop = view.getIconView().getTop();
        int collapsedRemoveButtonTop = view.getRemoveButtonForTests().getTop();

        // Tapping the chevron expands the list of actions.
        expandIcon.performClick();
        endCriticalActionsAnimation(view);
        layoutRecyclerView();
        Assert.assertNull(shadowOf(mActivity).peekNextStartedActivity());
        Assert.assertEquals(View.VISIBLE, panelContainer.getVisibility());
        Assert.assertEquals(180f, expandIcon.getRotation(), 0f);
        LinearLayout list =
                panelContainer.findViewById(
                        org.chromium.chrome.browser.history.R.id.critical_actions_list);
        Assert.assertNotNull(list);
        Assert.assertEquals(2, list.getChildCount());
        Assert.assertEquals(
                "Filled a form",
                ((TextView)
                                list.getChildAt(0)
                                        .findViewById(
                                                org.chromium.chrome.browser.history.R.id
                                                        .critical_action_label))
                        .getText());
        Assert.assertEquals(
                "Used a password",
                ((TextView)
                                list.getChildAt(1)
                                        .findViewById(
                                                org.chromium.chrome.browser.history.R.id
                                                        .critical_action_label))
                        .getText());
        assertClickActionLabel(expandIcon, "Collapse section");
        assertClickActionLabel(view, /* expectedLabel= */ null);
        // The favicon and the remove button stay in place when the panel is expanded below the row.
        Assert.assertEquals(collapsedStartIconTop, view.getIconView().getTop());
        Assert.assertEquals(collapsedRemoveButtonTop, view.getRemoveButtonForTests().getTop());

        // Entering selection mode hides the chevron, and tapping the row selects it rather than
        // opening the page. Exiting selection mode restores the chevron.
        toggleItemSelection(2);
        Assert.assertEquals(View.GONE, expandIcon.getVisibility());
        view.performClick();
        Assert.assertTrue(view.isChecked());
        view.performClick();
        Assert.assertFalse(view.isChecked());
        Assert.assertNull(shadowOf(mActivity).peekNextStartedActivity());
        toggleItemSelection(2);
        Assert.assertEquals(View.VISIBLE, expandIcon.getVisibility());
        assertClickActionLabel(expandIcon, "Collapse section");

        // Tapping the chevron again collapses the list.
        expandIcon.performClick();
        endCriticalActionsAnimation(view);
        layoutRecyclerView();
        Assert.assertNull(shadowOf(mActivity).peekNextStartedActivity());
        Assert.assertEquals(View.GONE, panelContainer.getVisibility());
        Assert.assertEquals(0f, expandIcon.getRotation(), 0f);
        assertClickActionLabel(expandIcon, "Expand section");

        // Expand it again, and rebind the ViewHolder to another item and back while it's being
        // expanded, as when recycled.
        expandIcon.performClick();
        Assert.assertNotNull(getCriticalActionsAnimator(view));
        ViewHolder holder = mRecyclerView.findViewHolderForAdapterPosition(4);
        Assert.assertNotNull(holder);
        mAdapter.onBindViewHolder(holder, 5);
        Assert.assertNull(getCriticalActionsAnimator(view));
        Assert.assertEquals(View.GONE, expandIcon.getVisibility());
        Assert.assertEquals(View.GONE, panelContainer.getVisibility());
        mAdapter.onBindViewHolder(holder, 4);
        // The expanded state is restored, with the icon flipped right away.
        Assert.assertEquals(View.VISIBLE, panelContainer.getVisibility());
        Assert.assertEquals(2, list.getChildCount());
        Assert.assertEquals(180f, expandIcon.getRotation(), 0f);

        // Tapping the row opens the page, and leaves the list of actions as it is.
        view.performClick();
        assertThat(
                shadowOf(mActivity).getNextStartedActivity(),
                allOf(hasAction(equalTo(Intent.ACTION_VIEW)), hasData(itemWithActions.getUrl())));
        Assert.assertEquals(View.VISIBLE, panelContainer.getVisibility());

        HistoryItemView viewWithoutActions = (HistoryItemView) getItemView(5);
        Assert.assertEquals(itemWithoutActions, viewWithoutActions.getItem());
        // The expand icon stays hidden and the panel is not inflated on rows without actions.
        Assert.assertEquals(
                View.GONE, viewWithoutActions.getCriticalActionsExpandIcon().getVisibility());
        Assert.assertEquals(0, viewWithoutActions.getCriticalActionsContainer().getChildCount());
        // Tapping them opens the page.
        viewWithoutActions.performClick();
        assertThat(
                shadowOf(mActivity).peekNextStartedActivity(),
                allOf(
                        hasAction(equalTo(Intent.ACTION_VIEW)),
                        hasData(itemWithoutActions.getUrl())));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CRITICAL_ACTION_HISTORY)
    public void testCriticalActions_DeletionDisabled_EndPadding() {
        // Deleting history is disabled by policy, so rows have no remove button.
        // Also hides the clear browsing data header, so rows start one position earlier.
        mPrefService.setBoolean(Pref.ALLOW_DELETING_BROWSER_HISTORY, false);
        mAdapter.setSelectionActive(false);
        HistoryItem itemWithActions = createItemWithCriticalActions();
        HistoryItem itemWithoutActions =
                StubbedHistoryProvider.createHistoryItem(
                        1,
                        itemWithActions.getTimestamp() - 1,
                        /* blockedVisit= */ false,
                        /* isActorVisit= */ true);
        mHistoryProvider.addItem(itemWithActions);
        mHistoryProvider.addItem(itemWithoutActions);
        loadItems();

        int defaultEndPadding =
                mActivity.getResources().getDimensionPixelSize(R.dimen.default_list_row_padding);

        // The chevron is the row's end button, so no extra end padding is added.
        HistoryItemView viewWithActions = (HistoryItemView) getItemView(3);
        Assert.assertEquals(itemWithActions, viewWithActions.getItem());
        Assert.assertEquals(View.GONE, viewWithActions.getRemoveButtonForTests().getVisibility());
        Assert.assertEquals(
                View.VISIBLE, viewWithActions.getCriticalActionsExpandIcon().getVisibility());
        Assert.assertEquals(0, getContentEndPadding(viewWithActions));

        // Without any end button, the end padding keeps the text off the edge.
        HistoryItemView viewWithoutActions = (HistoryItemView) getItemView(4);
        Assert.assertEquals(itemWithoutActions, viewWithoutActions.getItem());
        Assert.assertEquals(defaultEndPadding, getContentEndPadding(viewWithoutActions));

        // Selection mode hides the chevron, so the row has no end button and gets the padding.
        toggleItemSelection(1);
        Assert.assertEquals(View.GONE, viewWithActions.getRemoveButtonForTests().getVisibility());
        Assert.assertEquals(
                View.GONE, viewWithActions.getCriticalActionsExpandIcon().getVisibility());
        Assert.assertEquals(defaultEndPadding, getContentEndPadding(viewWithActions));

        // Leaving selection mode shows the chevron again, so the padding is removed.
        toggleItemSelection(1);
        Assert.assertEquals(
                View.VISIBLE, viewWithActions.getCriticalActionsExpandIcon().getVisibility());
        Assert.assertEquals(0, getContentEndPadding(viewWithActions));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CRITICAL_ACTION_HISTORY)
    public void testCriticalActions_Disabled() {
        HistoryItem itemWithActions = createItemWithCriticalActions();
        mHistoryProvider.addItem(itemWithActions);
        loadItems();

        HistoryItemView view = (HistoryItemView) getItemView(4);
        Assert.assertEquals(itemWithActions, view.getItem());
        Assert.assertEquals(View.GONE, view.getCriticalActionsExpandIcon().getVisibility());
        Assert.assertEquals(0, view.getCriticalActionsContainer().getChildCount());

        // When the feature flag is disabled, tapping the row opens the page normally.
        view.performClick();
        assertThat(
                shadowOf(mActivity).peekNextStartedActivity(),
                allOf(hasAction(equalTo(Intent.ACTION_VIEW)), hasData(itemWithActions.getUrl())));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CRITICAL_ACTION_HISTORY)
    public void testCriticalActionsAnimation() {
        mHistoryProvider.addItem(createItemWithCriticalActions());
        loadItems();
        HistoryItemView view = (HistoryItemView) getItemView(4);
        View expandIcon = view.getCriticalActionsExpandIcon();
        View panelContainer = view.getCriticalActionsContainer();
        int collapsedHeight = measureHeight(view);

        // Expanding starts with the panel shown, but entirely hidden below the row.
        expandIcon.performClick();
        ValueAnimator animator = getCriticalActionsAnimator(view);
        Assert.assertNotNull(animator);
        Assert.assertEquals(View.VISIBLE, panelContainer.getVisibility());
        Assert.assertEquals(collapsedHeight, measureHeight(view));

        // Then the row grows to reveal the panel, moving the rows below down.
        animator.setCurrentFraction(0.5f);
        int halfwayHeight = measureHeight(view);
        animator.end();
        int expandedHeight = measureHeight(view);
        Assert.assertTrue(collapsedHeight < halfwayHeight);
        Assert.assertTrue(halfwayHeight < expandedHeight);

        // Collapsing keeps the panel shown until the rows below have moved back up over it.
        expandIcon.performClick();
        animator = getCriticalActionsAnimator(view);
        Assert.assertNotNull(animator);
        Assert.assertEquals(expandedHeight, measureHeight(view));
        animator.setCurrentFraction(0.5f);
        Assert.assertEquals(View.VISIBLE, panelContainer.getVisibility());
        halfwayHeight = measureHeight(view);
        Assert.assertTrue(collapsedHeight < halfwayHeight);
        Assert.assertTrue(halfwayHeight < expandedHeight);
        animator.end();
        Assert.assertEquals(View.GONE, panelContainer.getVisibility());
        Assert.assertEquals(collapsedHeight, measureHeight(view));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CRITICAL_ACTION_HISTORY)
    public void testCriticalActionRows() {
        long timestamp = mItem2.getTimestamp() - 1000;
        GURL url = JUnitTestGURLs.URL_1;
        mHistoryProvider.addItem(
                new HistoryItem(
                        url,
                        "www.one.com",
                        "Bar",
                        /* appId= */ null,
                        timestamp,
                        Map.of(url, new long[] {timestamp * 1000}),
                        /* blockedVisit= */ false,
                        /* isActorVisit= */ true,
                        List.of(
                                new CriticalAction(
                                        "id1",
                                        ActionType.DOWNLOAD,
                                        "File downloaded",
                                        "Go to downloads"),
                                new CriticalAction(
                                        "id2",
                                        ActionType.WEB_MCP_TOOL,
                                        "Book flight",
                                        "See website actions"))));
        loadItems();
        ViewGroup list = expandCriticalActions(/* position= */ 4);

        // Tapping a row opens the surface where the action can be reviewed.
        View downloadRow = list.getChildAt(0);
        Assert.assertTrue(downloadRow.isClickable());
        Assert.assertNotNull(downloadRow.getBackground());
        assertClickActionLabel(downloadRow, "Go to downloads");
        try (HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "HistoryPage.CriticalAction.Click", ActionType.DOWNLOAD)) {
            downloadRow.performClick();
        }
        Intent intent = shadowOf(mActivity).getNextStartedActivity();
        Assert.assertNotNull(intent);
        Assert.assertEquals(DownloadActivity.class.getName(), intent.getComponent().getClassName());

        // WebMCP tool use has nothing to review.
        View toolRow = list.getChildAt(1);
        Assert.assertFalse(toolRow.isClickable());
        Assert.assertNull(toolRow.getBackground());
        assertClickActionLabel(toolRow, /* expectedLabel= */ null);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CRITICAL_ACTION_HISTORY)
    public void testCriticalActionsChatLinkout_EnabledSuccess() {
        mHistoryProvider.addItem(createItemWithCriticalActions());
        loadItems();
        View header = expandCriticalActionsHeader(/* position= */ 4);
        assertClickActionLabel(header, "Go to Gemini chat");
        Assert.assertNotNull(header.getBackground());

        header.performClick();

        Assert.assertEquals(
                1, mHistoryProvider.openCriticalActionConversationCallback.getCallCount());
        Assert.assertEquals("id1", mHistoryProvider.getLastOpenedCriticalActionId());
        Assert.assertTrue(
                mUserActionTester
                        .getActions()
                        .contains("Android.HistoryPage.CriticalActionsGoToGeminiChat"));
        // The standalone history activity is closed, so that Gemini is visible.
        Assert.assertTrue(mActivity.isFinishing());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CRITICAL_ACTION_HISTORY)
    public void testCriticalActionsChatLinkout_EnabledErrorShowsSnackbar() {
        mHistoryProvider.setOpenConversationResult(OpenConversationResult.ERROR_INTERNAL);
        mHistoryProvider.addItem(createItemWithCriticalActions());
        loadItems();

        expandCriticalActionsHeader(/* position= */ 4).performClick();

        Assert.assertEquals(
                1, mHistoryProvider.openCriticalActionConversationCallback.getCallCount());
        Assert.assertFalse(mActivity.isFinishing());
        verify(mSnackbarManager).showSnackbar(mSnackbarCaptor.capture());
        Assert.assertEquals(
                "Couldn't open Gemini chat", mSnackbarCaptor.getValue().getTextForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CRITICAL_ACTION_HISTORY + ":enable_chat_linkouts/false")
    public void testCriticalActionsChatLinkout_DisabledOpensGeminiActivity() {
        mHistoryProvider.addItem(createItemWithCriticalActions());
        loadItems();
        View header = expandCriticalActionsHeader(/* position= */ 4);
        assertClickActionLabel(header, "Review Gemini activity");

        header.performClick();

        Assert.assertEquals(
                0, mHistoryProvider.openCriticalActionConversationCallback.getCallCount());
        Assert.assertTrue(
                mUserActionTester
                        .getActions()
                        .contains("Android.HistoryPage.CriticalActionsReviewGeminiActivity"));
        Intent intent = shadowOf(mActivity).getNextStartedActivity();
        Assert.assertNotNull(intent);
        Assert.assertEquals(Intent.ACTION_VIEW, intent.getAction());
        Assert.assertEquals(UrlConstants.MY_ACTIVITY_GEMINI_APPS_URL, intent.getDataString());
        Assert.assertTrue(intent.getBooleanExtra(Browser.EXTRA_CREATE_NEW_TAB, false));
    }

    private static void assertClickActionLabel(View view, @Nullable String expectedLabel) {
        for (AccessibilityNodeInfo.AccessibilityAction action :
                view.createAccessibilityNodeInfo().getActionList()) {
            if (action.getId() == AccessibilityNodeInfo.ACTION_CLICK) {
                Assert.assertEquals(expectedLabel, action.getLabel());
                return;
            }
        }
        Assert.assertNull("No click action", expectedLabel);
    }

    @Test
    public void testRemove_AllItems() throws Exception {
        toggleItemSelection(2);
        toggleItemSelection(3);

        performMenuAction(R.id.selection_mode_delete_menu_id);

        // Check that all items were removed. The onChangedCallback should be called three times -
        // once for each item that is being removed and once for the removal of the header.
        Assert.assertEquals(0, mAdapter.getItemCount());
        Assert.assertEquals(2, mHistoryProvider.markItemForRemovalCallback.getCallCount());
        Assert.assertEquals(1, mHistoryProvider.removeItemsCallback.getCallCount());
        assertFalse(mHistoryManager.getSelectionDelegateForTests().isSelectionEnabled());
        Assert.assertEquals(View.GONE, mRecyclerView.getVisibility());
        Assert.assertEquals(View.VISIBLE, mHistoryManager.getEmptyViewForTests().getVisibility());
    }

    @Test
    public void testPrivacyDisclaimers_SignedOut() {
        // The user is signed out by default.
        Assert.assertEquals(1, mAdapter.getFirstGroupForTests().size());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.APP_SPECIFIC_HISTORY)
    @Config(sdk = VERSION_CODES.UPSIDE_DOWN_CAKE)
    public void testPrivacyDisclaimers_SignedOut_Ash() {
        // With ASH enabled, the header for disclaimer text is always visible.
        Assert.assertEquals(2, mAdapter.getFirstGroupForTests().size());
    }

    @Test
    public void testPrivacyDisclaimers_SignedIn() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);

        setHasOtherFormsOfBrowsingData(false);

        Assert.assertEquals(1, mAdapter.getFirstGroupForTests().size());
    }

    @Test
    public void testPrivacyDisclaimers_SignedInSynced() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);

        setHasOtherFormsOfBrowsingData(false);

        Assert.assertEquals(1, mAdapter.getFirstGroupForTests().size());
    }

    @Test
    public void testPrivacyDisclaimers_SignedInSyncedAndOtherForms() {
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);

        setHasOtherFormsOfBrowsingData(true);

        Assert.assertEquals(2, mAdapter.getFirstGroupForTests().size());
    }

    @Test
    public void testOpenItem() throws Exception {
        clickItem(2);
        assertThat(
                shadowOf(mActivity).peekNextStartedActivity(),
                allOf(hasAction(equalTo(Intent.ACTION_VIEW)), hasData(mItem1.getUrl())));
    }

    @Test
    public void testOpenSelectedItems() throws Exception {
        toggleItemSelection(2);
        toggleItemSelection(3);

        performMenuAction(R.id.selection_mode_open_in_incognito);
        Intent intent = shadowOf(mActivity).getNextStartedActivity();

        assertThat(intent, hasData(mItem1.getUrl()));
        Assert.assertEquals(
                intent.getSerializableExtra(BrowserIntentUtils.EXTRA_ADDITIONAL_URLS),
                Arrays.asList(mItem2.getUrl().getSpec()));
    }

    @Test
    public void testOpenItemIntent() {
        HistoryUrlOpenerImpl urlOpener =
                new HistoryUrlOpenerImpl(mActivity, /* launchedForApp= */ false);
        Intent intent =
                urlOpener.getOpenUrlIntent(
                        mItem1.getUrl(), /* isIncognito= */ null, /* createNewTab= */ false);
        assertEquals(mItem1.getUrl().getSpec(), intent.getDataString());
        assertFalse(intent.hasExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB));
        assertFalse(intent.hasExtra(Browser.EXTRA_CREATE_NEW_TAB));
        assertEquals(
                BrowserIntentUtils.TabOpenType.CLOBBER_CURRENT_TAB,
                intent.getIntExtra(BrowserIntentUtils.EXTRA_TAB_OPEN_TYPE, -1));
        assertEquals(
                PageTransition.AUTO_BOOKMARK,
                intent.getIntExtra(BrowserIntentUtils.EXTRA_PAGE_TRANSITION_TYPE, -1));

        intent =
                urlOpener.getOpenUrlIntent(
                        mItem2.getUrl(), /* isIncognito= */ true, /* createNewTab= */ true);
        assertEquals(mItem2.getUrl().getSpec(), intent.getDataString());
        assertTrue(intent.getBooleanExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, false));
        assertFalse(intent.hasExtra(Browser.EXTRA_CREATE_NEW_TAB));
        assertFalse(intent.hasExtra(BrowserIntentUtils.EXTRA_TAB_OPEN_TYPE));
        assertEquals(
                PageTransition.AUTO_BOOKMARK,
                intent.getIntExtra(BrowserIntentUtils.EXTRA_PAGE_TRANSITION_TYPE, -1));
    }

    @Test
    public void testOnHistoryDeleted() throws Exception {
        toggleItemSelection(2);

        mHistoryProvider.removeItem(mItem1);

        mAdapter.onHistoryDeleted();

        // The selection should be cleared and the items in the adapter should be reloaded.
        assertFalse(mHistoryManager.getSelectionDelegateForTests().isSelectionEnabled());
        Assert.assertEquals(3, mAdapter.getItemCount());
    }

    @Test
    public void testReload() {
        Assert.assertEquals(4, mAdapter.getItemCount());

        long timestamp = new Date().getTime() - 5000;
        HistoryItem newItem = StubbedHistoryProvider.createHistoryItem(4, timestamp);
        mHistoryProvider.addItem(newItem);
        mHistoryManager.reload();
        RobolectricUtil.runAllBackgroundAndUi();

        Assert.assertEquals(5, mAdapter.getItemCount());
    }

    @Test
    public void testSupervisedUser() {
        final HistoryManagerToolbar toolbar = mHistoryManager.getToolbarForTests();
        final HistoryItemView item = (HistoryItemView) getItemView(2);
        View itemRemoveButton = item.getRemoveButtonForTests();

        // First check the behaviour for non-supervised users.

        // The item's remove button is visible when there is no selection.
        Assert.assertEquals(View.VISIBLE, itemRemoveButton.getVisibility());

        toggleItemSelection(2);
        Assert.assertTrue(toolbar.getItemById(R.id.selection_mode_open_in_incognito).isVisible());
        Assert.assertTrue(toolbar.getItemById(R.id.selection_mode_open_in_incognito).isEnabled());
        Assert.assertTrue(toolbar.getItemById(R.id.selection_mode_delete_menu_id).isVisible());
        Assert.assertTrue(toolbar.getItemById(R.id.selection_mode_delete_menu_id).isEnabled());
        // The item's remove button is invisible for non-supervised users when there is a selection.
        Assert.assertEquals(View.INVISIBLE, item.getRemoveButtonForTests().getVisibility());

        // Turn selection off and check the remove button is visible.
        toggleItemSelection(2);
        assertFalse(mHistoryManager.getSelectionDelegateForTests().isSelectionEnabled());
        Assert.assertEquals(View.VISIBLE, item.getRemoveButtonForTests().getVisibility());

        // Now check the behaviour for supervised users.
        signInToSupervisedAccount();

        // The item's remove button remains visible when there is no selection.
        Assert.assertEquals(View.VISIBLE, itemRemoveButton.getVisibility());

        // Incognito is hidden.
        toggleItemSelection(2);
        Assert.assertNull(toolbar.getItemById(R.id.selection_mode_open_in_incognito));

        // History deletion behaviour is unchanged from the non-supervised case.
        Assert.assertTrue(toolbar.getItemById(R.id.selection_mode_delete_menu_id).isVisible());
        Assert.assertTrue(toolbar.getItemById(R.id.selection_mode_delete_menu_id).isEnabled());
        Assert.assertTrue(mHistoryManager.getSelectionDelegateForTests().isSelectionEnabled());
        Assert.assertEquals(View.INVISIBLE, item.getRemoveButtonForTests().getVisibility());

        // Make sure selection is no longer enabled.
        toggleItemSelection(2);
        assertFalse(mHistoryManager.getSelectionDelegateForTests().isSelectionEnabled());
        Assert.assertEquals(View.VISIBLE, item.getRemoveButtonForTests().getVisibility());

        signOut();
    }

    @Test
    public void testToolbarShadow() throws Exception {
        View toolbarShadow = mHistoryManager.getSelectableListLayout().getToolbarShadowForTests();
        Assert.assertEquals(View.GONE, toolbarShadow.getVisibility());

        toggleItemSelection(2);
        Assert.assertTrue(mHistoryManager.getSelectionDelegateForTests().isSelectionEnabled());
        Assert.assertEquals(View.GONE, toolbarShadow.getVisibility());

        toggleItemSelection(2);
        assertFalse(mHistoryManager.getSelectionDelegateForTests().isSelectionEnabled());
        Assert.assertEquals(View.GONE, toolbarShadow.getVisibility());
    }

    @Test
    public void testSearchView() throws Exception {
        final HistoryManagerToolbar toolbar = mHistoryManager.getToolbarForTests();
        View toolbarShadow = mHistoryManager.getSelectableListLayout().getToolbarShadowForTests();
        View toolbarSearchView = toolbar.getSearchViewForTests();
        Assert.assertEquals(View.GONE, toolbarShadow.getVisibility());
        Assert.assertEquals(View.GONE, toolbarSearchView.getVisibility());

        toggleItemSelection(2);
        Assert.assertTrue(mHistoryManager.getSelectionDelegateForTests().isSelectionEnabled());

        performMenuAction(R.id.search_menu_id);

        // The selection should be cleared when a search is started.
        assertFalse(mHistoryManager.getSelectionDelegateForTests().isSelectionEnabled());
        Assert.assertEquals(View.GONE, toolbarShadow.getVisibility());
        Assert.assertEquals(View.VISIBLE, toolbarSearchView.getVisibility());

        // Select an item and assert that the search view is no longer showing.
        toggleItemSelection(2);
        Assert.assertTrue(mHistoryManager.getSelectionDelegateForTests().isSelectionEnabled());
        Assert.assertEquals(View.GONE, toolbarShadow.getVisibility());
        Assert.assertEquals(View.GONE, toolbarSearchView.getVisibility());

        // Clear the selection and assert that the search view is showing again.
        toggleItemSelection(2);
        assertFalse(mHistoryManager.getSelectionDelegateForTests().isSelectionEnabled());
        Assert.assertEquals(View.GONE, toolbarShadow.getVisibility());
        Assert.assertEquals(View.VISIBLE, toolbarSearchView.getVisibility());

        // Close the search view.
        Assert.assertTrue(mHistoryManager.getHandleBackPressChangedSupplier().get());
        toolbar.onSearchNavigationBack();
        Assert.assertEquals(View.GONE, toolbarShadow.getVisibility());
        Assert.assertEquals(View.GONE, toolbarSearchView.getVisibility());
    }

    @Test
    public void testSetQuery() {
        HistoryManagerToolbar toolbar = mHistoryManager.getToolbarForTests();
        View toolbarSearchView = toolbar.getSearchViewForTests();

        Assert.assertEquals(View.GONE, toolbarSearchView.getVisibility());

        String query = "programmatic query";
        mHistoryManager.setQuery(query);

        Assert.assertEquals(View.VISIBLE, toolbarSearchView.getVisibility());

        EditText searchEditText = toolbarSearchView.findViewById(R.id.search_text);
        Assert.assertEquals(query, searchEditText.getText().toString());
    }

    @EnableFeatures(ChromeFeatureList.APP_SPECIFIC_HISTORY)
    @Config(sdk = VERSION_CODES.UPSIDE_DOWN_CAKE)
    @Test
    public void testSearch_AppFilterChipVisible() {
        mAdapter.setClearBrowsingDataButtonVisibilityForTest(false);
        DateDividedAdapter.ItemGroup headerGroup = mAdapter.getFirstGroupForTests();
        // Disclaimer header should be present.
        Assert.assertEquals(1, headerGroup.size());
        performMenuAction(R.id.search_menu_id);
        // Now only the header for 'Filter by app' chip is visible.
        Assert.assertEquals(1, headerGroup.size());
    }

    @DisableFeatures(ChromeFeatureList.APP_SPECIFIC_HISTORY)
    @EnableFeatures(ChromeFeatureList.BROWSING_HISTORY_FILTER_BY_DOMAIN_V2)
    @Test
    public void testSearch_HostFilterChipVisibleWhenAppSpecificHistoryDisabled() {
        mHistoryManager =
                createHistoryManager(
                        /* clientPackageName= */ null,
                        /* launchedForApp= */ false,
                        /* showAppFilter= */ true);
        mContentManager = mHistoryManager.getContentManagerForTests();
        mAdapter = mContentManager.getAdapter();
        mAdapter.setClearBrowsingDataButtonVisibilityForTest(false);
        performMenuAction(R.id.search_menu_id);
        Assert.assertTrue(mAdapter.hasListHeader());
        HistoryFilterChip hostFilter = mContentManager.getHostFilterForTesting();
        HistoryFilterChip appFilter = mContentManager.getAppFilterForTesting();
        Assert.assertEquals(View.VISIBLE, hostFilter.getChipViewForTesting().getVisibility());
        Assert.assertTrue(hostFilter.getChipViewForTesting().isEnabled());
        Assert.assertEquals(View.GONE, appFilter.getChipViewForTesting().getVisibility());
    }

    @EnableFeatures(ChromeFeatureList.APP_SPECIFIC_HISTORY)
    @Config(sdk = VERSION_CODES.UPSIDE_DOWN_CAKE)
    @Test
    public void testSearch_AppFilterChipEnabledWithNonEmptyAppResult() throws Exception {
        Assert.assertTrue(mHistoryProvider.isQueryAppsTriggered());
        mAdapter.setClearBrowsingDataButtonVisibilityForTest(false);
        mAdapter.setPrivacyDisclaimer();
        mContentManager.setPackageManagerForTesting(mPackageManager);
        performMenuAction(R.id.search_menu_id);

        // Verify the button starts disabled.
        assertFalse(isAppFilterButtonEnabled());

        // Verify the button remains disabled if the query app result is empty.
        var result = new ArrayList<String>();
        mAdapter.onQueryAppsComplete(result);
        assertFalse(isAppFilterButtonEnabled());

        // Verify the button remains disabled with only 1 valid app, and becomes enabled with 2.
        final String app1 = "org.chromium.chrome.Ernie";
        final String app2 = "org.chromium.chrome.Bert";
        final String app3 = "org.chromium.chrome.CookieMonster";
        result.add(app1);
        result.add(app2);
        when(mPackageManager.getApplicationInfo(eq(app1), anyInt())).thenReturn(mPackageAppInfo);
        when(mPackageManager.getApplicationInfo(eq(app2), anyInt()))
                .thenThrow(NameNotFoundException.class);
        mAdapter.onQueryAppsComplete(result);
        assertFalse(isAppFilterButtonEnabled());

        result.add(app3);
        when(mPackageManager.getApplicationInfo(eq(app3), anyInt())).thenReturn(mPackageAppInfo);
        mAdapter.onQueryAppsComplete(result);
        Assert.assertTrue(isAppFilterButtonEnabled());
    }

    private boolean isAppFilterButtonEnabled() {
        var chipView = mContentManager.getAppFilterForTesting().getChipViewForTesting();
        return mAdapter.hasListHeader()
                && chipView.getVisibility() == View.VISIBLE
                && chipView.isEnabled();
    }

    @EnableFeatures(ChromeFeatureList.APP_SPECIFIC_HISTORY)
    @Config(sdk = VERSION_CODES.UPSIDE_DOWN_CAKE)
    @Test
    public void testSearch_AppFilterSheet() {
        HistoryFilterChip<String> appFilter = mContentManager.getAppFilterForTesting();
        mContentManager.setPackageManagerForTesting(mPackageManager);
        appFilter.setFilterSheetForTesting(mAppFilterSheet);

        performMenuAction(R.id.search_menu_id);

        var result = new ArrayList<String>();
        String appId1 = "org.chromium.chrome.ernie";
        String appId2 = "org.chromium.chrome.bert";
        result.add(appId1);
        result.add(appId2);
        mAdapter.onQueryAppsComplete(result);

        appFilter.getChipViewForTesting().performClick();
        verify(mAppFilterSheet).openSheet(eq(null));
        assertEquals(1, mUserActionTester.getActionCount("Android.HistoryPage.OpenAppFilterSheet"));

        // Verify ContentManager is updated with the selected app info.
        var selected = new FilterItem<>("Ernie", null, appId1);
        appFilter.onItemSelected(selected);
        Assert.assertEquals(
                "The expected app 'Ernie' was not chosen",
                appFilter.getSelectedItemForTesting(),
                selected);
        assertEquals(1, mUserActionTester.getActionCount("Android.HistoryPage.AppFilterSelected"));

        var selected2 = new FilterItem<>("Bert", null, appId2);
        appFilter.onItemSelected(selected2);
        Assert.assertEquals(
                "The expected app 'Bert' was not chosen",
                appFilter.getSelectedItemForTesting(),
                selected2);
        assertEquals(2, mUserActionTester.getActionCount("Android.HistoryPage.AppFilterSelected"));

        // Revert to full history.
        appFilter.onItemSelected(null);
        Assert.assertEquals(
                "The history was not reverted to full",
                appFilter.getSelectedItemForTesting(),
                null);
        assertEquals(2, mUserActionTester.getActionCount("Android.HistoryPage.AppFilterSelected"));
    }

    @EnableFeatures(ChromeFeatureList.APP_SPECIFIC_HISTORY)
    @Config(sdk = VERSION_CODES.UPSIDE_DOWN_CAKE)
    @Test
    public void testSearch_AppFilterChipText() {
        // When only the app filter is enabled, the chip shows the full "Filter by app" label.
        assertEquals(
                mActivity.getString(R.string.history_filter_by_app),
                mContentManager
                        .getAppFilterForTesting()
                        .getChipViewForTesting()
                        .getPrimaryTextView()
                        .getText()
                        .toString());

        // When another filter is also enabled, the chip uses the shorter "App" label.
        FeatureOverrides.enable(ChromeFeatureList.BROWSING_HISTORY_FILTER_BY_DOMAIN_V2);
        HistoryContentManager contentManager = createHistoryManager().getContentManagerForTests();
        assertEquals(
                mActivity.getString(R.string.history_app_filter_chip_text),
                contentManager
                        .getAppFilterForTesting()
                        .getChipViewForTesting()
                        .getPrimaryTextView()
                        .getText()
                        .toString());
    }

    @EnableFeatures(ChromeFeatureList.BROWSING_HISTORY_FILTER_BY_DOMAIN_V2)
    @Test
    public void testSearch_HostFilterSheet() {
        HistoryFilterChip<String> hostFilter = mContentManager.getHostFilterForTesting();
        hostFilter.setFilterSheetForTesting(mAppFilterSheet);

        performMenuAction(R.id.search_menu_id);

        hostFilter.getChipViewForTesting().performClick();
        verify(mAppFilterSheet).openSheet(eq(null));
        assertEquals(
                1, mUserActionTester.getActionCount("Android.HistoryPage.OpenHostFilterSheet"));

        var selectedHost = new FilterItem<>("www.google.com", null, "www.google.com");
        hostFilter.onItemSelected(selectedHost);
        Assert.assertEquals(selectedHost, hostFilter.getSelectedItemForTesting());
        Assert.assertEquals("www.google.com", mAdapter.getHostNameForTest());
        assertEquals(1, mUserActionTester.getActionCount("Android.HistoryPage.HostFilterSelected"));

        hostFilter.onItemSelected(null);
        Assert.assertNull(hostFilter.getSelectedItemForTesting());
        Assert.assertNull(mAdapter.getHostNameForTest());
        assertEquals(1, mUserActionTester.getActionCount("Android.HistoryPage.HostFilterSelected"));
    }

    @DisableFeatures(ChromeFeatureList.BROWSING_HISTORY_FILTER_BY_DOMAIN_V2)
    @Test
    public void testSearch_HostFilterDisabled() {
        Assert.assertFalse(mContentManager.showHostFilter());
    }

    @EnableFeatures(ChromeFeatureList.BROWSING_HISTORY_FILTER_BY_DOMAIN_V2)
    @Test
    public void testSearch_HostFilterList() {
        long timestamp = new Date().getTime();
        HistoryItem page1 =
                new HistoryItem(
                        new GURL("https://www.example.com/page1"),
                        "www.example.com",
                        "Page 1",
                        null,
                        timestamp,
                        new long[] {timestamp},
                        false,
                        false);
        HistoryItem page2 =
                new HistoryItem(
                        new GURL("https://www.example.com/page2"),
                        "www.example.com",
                        "Page 2",
                        null,
                        timestamp,
                        new long[] {timestamp},
                        false,
                        false);
        HistoryItem other =
                new HistoryItem(
                        new GURL("https://news.other.org/"),
                        "news.other.org",
                        "Other",
                        null,
                        timestamp,
                        new long[] {timestamp},
                        false,
                        false);

        mHistoryProvider = new StubbedHistoryProvider();
        mHistoryProvider.addItem(page1);
        mHistoryProvider.addItem(page2);
        mHistoryProvider.addItem(other);

        mHistoryManager =
                createHistoryManager(
                        /* clientPackageName= */ null,
                        /* launchedForApp= */ false,
                        /* showAppFilter= */ true);
        mContentManager = mHistoryManager.getContentManagerForTests();

        // Repeated queries should not overwrite the host filter list.
        mContentManager.getAdapter().search("NonExistentQuery");

        HistoryFilterChip<String> hostFilter = mContentManager.getHostFilterForTesting();
        List<FilterItem<String>> hosts = hostFilter.getItemsForTesting();
        Assert.assertEquals(2, hosts.size());
        Assert.assertEquals("www.example.com", hosts.get(0).id);
        Assert.assertEquals("www.example.com", hosts.get(0).label.toString());
        Assert.assertEquals("news.other.org", hosts.get(1).id);
        Assert.assertEquals("news.other.org", hosts.get(1).label.toString());
        Assert.assertTrue(hostFilter.isVisible());
    }

    @EnableFeatures(ChromeFeatureList.BROWSING_HISTORY_FILTER_BY_DOMAIN_V2)
    @Test
    public void testSearch_HostFilterHiddenWithSingleHost() {
        mHistoryProvider = new StubbedHistoryProvider();
        mHistoryProvider.addItem(mItem1);

        mHistoryManager =
                createHistoryManager(
                        /* clientPackageName= */ null,
                        /* launchedForApp= */ false,
                        /* showAppFilter= */ false);
        mContentManager = mHistoryManager.getContentManagerForTests();
        mAdapter = mContentManager.getAdapter();
        mAdapter.setClearBrowsingDataButtonVisibilityForTest(false);
        performMenuAction(R.id.search_menu_id);

        Assert.assertFalse(mContentManager.getHostFilterForTesting().isVisible());
        Assert.assertFalse(mAdapter.hasListHeader());
    }

    @EnableFeatures(ChromeFeatureList.BROWSING_HISTORY_FILTER_BY_DEVICE)
    @Test
    public void testSearch_ClientFilterSheet() {
        HistoryFilterChip<List<String>> clientFilter = mContentManager.getClientFilterForTesting();
        clientFilter.setFilterSheetForTesting(mClientFilterSheet);

        performMenuAction(R.id.search_menu_id);

        var clients = new ArrayList<HistoryProvider.ClientGroup>();
        clients.add(new HistoryProvider.ClientGroup(List.of("client_1", "client_1b"), "Pixel 8"));
        clients.add(new HistoryProvider.ClientGroup(List.of("client_2"), "Chromebook"));
        mAdapter.onQueryClientsComplete(clients);

        clientFilter.getChipViewForTesting().performClick();
        verify(mClientFilterSheet).openSheet(eq(null));
        assertEquals(
                1, mUserActionTester.getActionCount("Android.HistoryPage.OpenDeviceFilterSheet"));

        // Selecting a client filters by all of its client IDs.
        var selectedClient = new FilterItem<>(List.of("client_1", "client_1b"), null, "Pixel 8");
        clientFilter.onItemSelected(selectedClient);
        Assert.assertEquals(selectedClient, clientFilter.getSelectedItemForTesting());
        Assert.assertEquals(List.of("client_1", "client_1b"), mAdapter.getClientIdsForTest());
        assertEquals(
                1, mUserActionTester.getActionCount("Android.HistoryPage.DeviceFilterSelected"));

        clientFilter.onItemSelected(null);
        Assert.assertNull(clientFilter.getSelectedItemForTesting());
        Assert.assertTrue(mAdapter.getClientIdsForTest().isEmpty());
        assertEquals(
                1, mUserActionTester.getActionCount("Android.HistoryPage.DeviceFilterSelected"));
    }

    @EnableFeatures(ChromeFeatureList.BROWSING_HISTORY_FILTER_BY_DEVICE)
    @Test
    public void testSearch_ClientFilterHiddenWithSingleClient() {
        HistoryFilterChip<List<String>> clientFilter = mContentManager.getClientFilterForTesting();
        performMenuAction(R.id.search_menu_id);

        mAdapter.onQueryClientsComplete(
                List.of(new HistoryProvider.ClientGroup(List.of("client_1"), "Pixel 8")));
        Assert.assertFalse(clientFilter.isVisible());
        Assert.assertEquals(View.GONE, clientFilter.getChipViewForTesting().getVisibility());

        mAdapter.onQueryClientsComplete(
                List.of(
                        new HistoryProvider.ClientGroup(List.of("client_1"), "Pixel 8"),
                        new HistoryProvider.ClientGroup(List.of("client_2"), "Chromebook")));
        Assert.assertTrue(clientFilter.isVisible());
        Assert.assertEquals(View.VISIBLE, clientFilter.getChipViewForTesting().getVisibility());
    }

    @EnableFeatures(ChromeFeatureList.BROWSING_HISTORY_FILTER_BY_DEVICE)
    @Test
    public void testSearch_ClientFilterVisibleWithEmptySearchResult() {
        HistoryFilterChip<List<String>> clientFilter = mContentManager.getClientFilterForTesting();
        clientFilter.setFilterSheetForTesting(mClientFilterSheet);
        performMenuAction(R.id.search_menu_id);
        mAdapter.onQueryClientsComplete(
                List.of(
                        new HistoryProvider.ClientGroup(List.of("client_1"), "Pixel 8"),
                        new HistoryProvider.ClientGroup(List.of("client_2"), "Chromebook")));

        // The client list comes from the synced devices, not from the history results, so a
        // search with zero results doesn't affect the client filter with or without a selection.
        mAdapter.onQueryHistoryComplete(new ArrayList<>(), false);
        Assert.assertTrue(clientFilter.isVisible());
        Assert.assertEquals(View.VISIBLE, clientFilter.getChipViewForTesting().getVisibility());

        clientFilter.onItemSelected(new FilterItem<>(List.of("client_1"), null, "Pixel 8"));
        mAdapter.onQueryHistoryComplete(new ArrayList<>(), false);
        Assert.assertTrue(clientFilter.isVisible());
        Assert.assertEquals(View.VISIBLE, clientFilter.getChipViewForTesting().getVisibility());
        Assert.assertEquals(List.of("client_1"), mAdapter.getClientIdsForTest());
    }

    @DisableFeatures(ChromeFeatureList.BROWSING_HISTORY_FILTER_BY_DEVICE)
    @Test
    public void testSearch_ClientFilterDisabled() {
        Assert.assertFalse(mContentManager.showClientFilter());
    }

    @EnableFeatures(ChromeFeatureList.BROWSING_HISTORY_FILTER_BY_ACTOR)
    @Test
    public void testSearch_ActorFilterSheet() {
        HistoryFilterChip<String> actorFilter = mContentManager.getActorFilterForTesting();
        actorFilter.setFilterSheetForTesting(mAppFilterSheet);

        performMenuAction(R.id.search_menu_id);

        // The actor filter has a fixed set of options and is visible right away.
        List<FilterItem<String>> actors = actorFilter.getItemsForTesting();
        Assert.assertEquals(2, actors.size());
        Assert.assertEquals(ActorFilter.USER, actors.get(0).id);
        Assert.assertEquals(ActorFilter.ACTOR, actors.get(1).id);
        Assert.assertTrue(actorFilter.isVisible());

        actorFilter.getChipViewForTesting().performClick();
        verify(mAppFilterSheet).openSheet(eq(null));
        assertEquals(
                1, mUserActionTester.getActionCount("Android.HistoryPage.OpenActorFilterSheet"));

        actorFilter.onItemSelected(actors.get(0));
        Assert.assertEquals(actors.get(0), actorFilter.getSelectedItemForTesting());
        Assert.assertEquals(ActorFilter.USER, mAdapter.getActorFilterForTest());
        assertEquals(
                1, mUserActionTester.getActionCount("Android.HistoryPage.ActorFilterSelected"));

        actorFilter.onItemSelected(actors.get(1));
        Assert.assertEquals(actors.get(1), actorFilter.getSelectedItemForTesting());
        Assert.assertEquals(ActorFilter.ACTOR, mAdapter.getActorFilterForTest());
        assertEquals(
                2, mUserActionTester.getActionCount("Android.HistoryPage.ActorFilterSelected"));

        actorFilter.onItemSelected(null);
        Assert.assertNull(actorFilter.getSelectedItemForTesting());
        Assert.assertEquals(ActorFilter.ANY, mAdapter.getActorFilterForTest());
        assertEquals(
                2, mUserActionTester.getActionCount("Android.HistoryPage.ActorFilterSelected"));
    }

    @DisableFeatures(ChromeFeatureList.BROWSING_HISTORY_FILTER_BY_ACTOR)
    @Test
    public void testSearch_ActorFilterDisabled() {
        Assert.assertFalse(mContentManager.showActorFilter());
    }

    @EnableFeatures(ChromeFeatureList.BROWSING_HISTORY_FILTER_BY_TIME)
    @Test
    public void testSearch_TimePeriodFilterSheet() {
        HistoryFilterChip<TimePeriodOption> timePeriodFilter =
                mContentManager.getTimePeriodFilterForTesting();
        timePeriodFilter.setFilterSheetForTesting(mTimePeriodFilterSheet);

        performMenuAction(R.id.search_menu_id);

        // The options are provided by the backend. The "All time" option is not offered as an
        // item since the chip's unselected state already means "all time".
        TimePeriodOption yesterday =
                new TimePeriodOption(TimePeriodOptionId.YESTERDAY, "Yesterday", 1000L, 2000L);
        TimePeriodOption lastWeek =
                new TimePeriodOption(TimePeriodOptionId.LAST_WEEK, "Last week", 3000L, 4000L);
        mAdapter.onQueryTimePeriodOptionsComplete(
                List.of(
                        new TimePeriodOption(TimePeriodOptionId.ALL_TIME, "All time", 0L, 0L),
                        yesterday,
                        lastWeek));
        List<FilterItem<TimePeriodOption>> items = timePeriodFilter.getItemsForTesting();
        Assert.assertEquals(2, items.size());
        Assert.assertEquals(yesterday, items.get(0).id);
        Assert.assertEquals("Yesterday", items.get(0).label.toString());
        Assert.assertEquals(lastWeek, items.get(1).id);
        Assert.assertEquals("Last week", items.get(1).label.toString());
        Assert.assertTrue(timePeriodFilter.isVisible());

        timePeriodFilter.getChipViewForTesting().performClick();
        verify(mTimePeriodFilterSheet).openSheet(eq(null));
        assertEquals(
                1,
                mUserActionTester.getActionCount("Android.HistoryPage.OpenTimePeriodFilterSheet"));

        // Selecting a time period restricts the query to its begin/end times.
        timePeriodFilter.onItemSelected(items.get(0));
        Assert.assertEquals(items.get(0), timePeriodFilter.getSelectedItemForTesting());
        Assert.assertEquals(yesterday, mAdapter.getTimePeriodForTest());
        Assert.assertEquals(1000L, mHistoryProvider.getLastQueryOptions().beginTimeMs);
        Assert.assertEquals(2000L, mHistoryProvider.getLastQueryOptions().endTimeMs);

        timePeriodFilter.onItemSelected(null);
        Assert.assertNull(timePeriodFilter.getSelectedItemForTesting());
        Assert.assertNull(mAdapter.getTimePeriodForTest());
        Assert.assertEquals(
                QueryOptions.UNBOUNDED_TIME_MS, mHistoryProvider.getLastQueryOptions().beginTimeMs);
        Assert.assertEquals(
                QueryOptions.UNBOUNDED_TIME_MS, mHistoryProvider.getLastQueryOptions().endTimeMs);
    }

    @EnableFeatures(ChromeFeatureList.BROWSING_HISTORY_FILTER_BY_TIME)
    @Test
    public void testSearch_TimePeriodFilterHiddenWithoutOptions() {
        HistoryFilterChip<TimePeriodOption> timePeriodFilter =
                mContentManager.getTimePeriodFilterForTesting();
        performMenuAction(R.id.search_menu_id);

        // The backend returns an empty list when the filter is disabled natively.
        mAdapter.onQueryTimePeriodOptionsComplete(List.of());
        Assert.assertFalse(timePeriodFilter.isVisible());
        Assert.assertEquals(View.GONE, timePeriodFilter.getChipViewForTesting().getVisibility());
    }

    @DisableFeatures(ChromeFeatureList.BROWSING_HISTORY_FILTER_BY_TIME)
    @Test
    public void testSearch_TimePeriodFilterDisabled() {
        Assert.assertFalse(mContentManager.showTimePeriodFilter());
        Assert.assertEquals(
                View.GONE,
                mContentManager
                        .getTimePeriodFilterForTesting()
                        .getChipViewForTesting()
                        .getVisibility());
    }

    @EnableFeatures(ChromeFeatureList.BROWSING_HISTORY_FILTER_BY_ACTOR)
    @Test
    public void testSearch_ActorFilterHiddenWhenGlicWebActuationUnavailable() {
        doReturn(false).when(mGlicEnablingJni).isEnabledAndConsentForProfile(mProfile);
        HistoryContentManager contentManager = createHistoryManager().getContentManagerForTests();

        Assert.assertFalse(contentManager.showActorFilter());
        Assert.assertEquals(
                View.GONE,
                contentManager.getActorFilterForTesting().getChipViewForTesting().getVisibility());
    }

    @EnableFeatures({
        ChromeFeatureList.BROWSING_HISTORY_FILTER_BY_DOMAIN_V2,
        ChromeFeatureList.BROWSING_HISTORY_FILTER_BY_DEVICE
    })
    @Test
    public void testSearch_ResetFiltersButton() {
        HistoryFilterChip<String> hostFilter = mContentManager.getHostFilterForTesting();
        HistoryFilterChip<List<String>> clientFilter = mContentManager.getClientFilterForTesting();
        View resetButton = mContentManager.getResetFiltersButtonForTesting();

        performMenuAction(R.id.search_menu_id);
        Assert.assertEquals(View.GONE, resetButton.getVisibility());

        var selectedHost = new FilterItem<>("www.google.com", null, "www.google.com");
        hostFilter.onItemSelected(selectedHost);
        Assert.assertEquals(View.VISIBLE, resetButton.getVisibility());

        var selectedClient = new FilterItem<>(List.of("client_1"), null, "Pixel 8");
        clientFilter.onItemSelected(selectedClient);
        Assert.assertEquals(View.VISIBLE, resetButton.getVisibility());

        // Deselecting one filter while another is still active keeps the reset button visible.
        hostFilter.onItemSelected(null);
        Assert.assertEquals(View.VISIBLE, resetButton.getVisibility());

        // Deselecting the last active filter hides the reset button.
        clientFilter.onItemSelected(null);
        Assert.assertEquals(View.GONE, resetButton.getVisibility());

        // Clicking the reset button clears all active filters and hides the button.
        hostFilter.onItemSelected(selectedHost);
        clientFilter.onItemSelected(selectedClient);
        Assert.assertEquals(View.VISIBLE, resetButton.getVisibility());

        resetButton.performClick();
        Assert.assertEquals(View.GONE, resetButton.getVisibility());
        Assert.assertNull(hostFilter.getSelectedItemForTesting());
        Assert.assertNull(clientFilter.getSelectedItemForTesting());
        Assert.assertNull(mAdapter.getHostNameForTest());
        Assert.assertTrue(mAdapter.getClientIdsForTest().isEmpty());
        assertEquals(1, mUserActionTester.getActionCount("Android.HistoryPage.ClearAllFilters"));
    }

    @EnableFeatures(ChromeFeatureList.APP_SPECIFIC_HISTORY)
    @Config(sdk = VERSION_CODES.UPSIDE_DOWN_CAKE)
    @Test
    public void testAppInfoCache() throws Exception {
        var appInfoCache = mContentManager.getAppInfoCache();
        appInfoCache.setPackageManagerForTesting(mPackageManager);
        final String app1 = "org.chromium.chrome.AwesomeApp";
        when(mPackageManager.getApplicationInfo(eq(app1), anyInt())).thenReturn(mPackageAppInfo);

        FilterItem<String> appInfo1 = appInfoCache.get(app1);
        verify(mPackageManager).getApplicationInfo(eq(app1), anyInt());
        clearInvocations(mPackageManager);

        // Get the info for the same app -> verify the cached item is returned, without
        // calling the system API again.
        Assert.assertEquals(appInfo1, appInfoCache.get(app1));
        verify(mPackageManager, never()).getApplicationInfo(eq(app1), anyInt());
        clearInvocations(mPackageManager);

        // Verify that a call with a non-existent app ID returns null.
        final String app2 = "org.chromium.chrome.UninstalledApp";
        when(mPackageManager.getApplicationInfo(eq(app2), anyInt()))
                .thenThrow(NameNotFoundException.class);
        FilterItem<String> appInfo2 = appInfoCache.get(app2);
        assertNull("Bad appId should return null AppInfo", appInfo2);
        clearInvocations(mPackageManager);

        // Verify that a call with the same non-exisitent app ID won't invoke the system API again.
        appInfo2 = appInfoCache.get(app2);
        verify(mPackageManager, never()).getApplicationInfo(eq(app2), anyInt());
        assertNull("Bad appID should return null AppInfo again", appInfo2);
    }

    @Test
    public void testSearchViewDismissedByBackPress() {
        final HistoryManagerToolbar toolbar = mHistoryManager.getToolbarForTests();
        View toolbarShadow = mHistoryManager.getSelectableListLayout().getToolbarShadowForTests();
        View toolbarSearchView = toolbar.getSearchViewForTests();
        Assert.assertEquals(View.GONE, toolbarShadow.getVisibility());
        Assert.assertEquals(View.GONE, toolbarSearchView.getVisibility());

        performMenuAction(R.id.search_menu_id);

        // Select an item and assert that the search view is still not showing.
        toggleItemSelection(2);
        Assert.assertTrue(mHistoryManager.getSelectionDelegateForTests().isSelectionEnabled());
        Assert.assertEquals(View.GONE, toolbarShadow.getVisibility());
        Assert.assertEquals(View.GONE, toolbarSearchView.getVisibility());

        // Press back press to unselect item and the search view is showing again.
        Assert.assertTrue(mHistoryManager.getHandleBackPressChangedSupplier().get());
        ThreadUtils.runOnUiThreadBlocking(mOnBackPressedDispatcher::onBackPressed);
        assertFalse(mHistoryManager.getSelectionDelegateForTests().isSelectionEnabled());
        Assert.assertEquals(View.GONE, toolbarShadow.getVisibility());
        Assert.assertEquals(View.VISIBLE, toolbarSearchView.getVisibility());

        // Press back to close the search view.
        Assert.assertTrue(mHistoryManager.getHandleBackPressChangedSupplier().get());
        ThreadUtils.runOnUiThreadBlocking(mOnBackPressedDispatcher::onBackPressed);
        Assert.assertEquals(View.GONE, toolbarShadow.getVisibility());
        Assert.assertEquals(View.GONE, toolbarSearchView.getVisibility());
    }

    @Test
    public void testToggleInfoMenuItem() {
        final HistoryManagerToolbar toolbar = mHistoryManager.getToolbarForTests();
        final MenuItem infoMenuItem = toolbar.getItemById(R.id.info_menu_id);

        // Not signed in
        assertFalse(infoMenuItem.isVisible());
        DateDividedAdapter.ItemGroup headerGroup = mAdapter.getFirstGroupForTests();
        Assert.assertTrue(mAdapter.hasListHeader());
        Assert.assertEquals(1, headerGroup.size());

        // Signed in but not synced and history has items. The info button should be hidden.
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        setHasOtherFormsOfBrowsingData(false);
        toolbar.onSignInStateChange();
        assertFalse(infoMenuItem.isVisible());

        // Signed in, synced, has other forms and has items
        // Privacy disclaimers should be shown by default
        setHasOtherFormsOfBrowsingData(true);
        Assert.assertTrue(infoMenuItem.isVisible());
        headerGroup = mAdapter.getFirstGroupForTests();
        Assert.assertTrue(mAdapter.hasListHeader());
        Assert.assertEquals(2, headerGroup.size());

        // Toggle Info Menu Item to off
        mHistoryManager.onMenuItemClick(infoMenuItem);
        headerGroup = mAdapter.getFirstGroupForTests();
        Assert.assertTrue(mAdapter.hasListHeader());
        Assert.assertEquals(1, headerGroup.size());
        assertFalse(mPrefService.getBoolean(Pref.HISTORY_HOME_SHOW_INFO));

        // Toggle Info Menu Item to on
        mHistoryManager.onMenuItemClick(infoMenuItem);
        headerGroup = mAdapter.getFirstGroupForTests();
        Assert.assertTrue(mAdapter.hasListHeader());
        Assert.assertEquals(2, headerGroup.size());
        assertTrue(mPrefService.getBoolean(Pref.HISTORY_HOME_SHOW_INFO));
    }

    @Test
    public void testInfoIcon_OtherFormsOfBrowsingData() {
        final HistoryManagerToolbar toolbar = mHistoryManager.getToolbarForTests();
        final MenuItem infoMenuItem = toolbar.getItemById(R.id.info_menu_id);
        setHasOtherFormsOfBrowsingData(true);
        Assert.assertTrue("Info icon should be visible.", infoMenuItem.isVisible());

        // Hide disclaimers to simulate setup for https://crbug.com/40685124.
        mHistoryManager.onMenuItemClick(infoMenuItem);
        assertFalse(
                "Privacy disclaimers should be hidden.",
                mHistoryManager
                        .getContentManagerForTests()
                        .getShouldShowPrivacyDisclaimersIfAvailable());

        // Simulate call indicating there are not other forms of browsing data.
        setHasOtherFormsOfBrowsingData(false);
        layoutRecyclerView();
        assertFalse("Info menu item should be hidden.", infoMenuItem.isVisible());

        // Simulate call indicating there are other forms of browsing data.
        setHasOtherFormsOfBrowsingData(true);
        Assert.assertTrue("Info menu item should bre visible.", infoMenuItem.isVisible());
    }

    @Test
    public void testInfoHeaderInSearchMode() {
        final HistoryManagerToolbar toolbar = mHistoryManager.getToolbarForTests();
        final MenuItem infoMenuItem = toolbar.getItemById(R.id.info_menu_id);

        // Sign in and set has other forms of browsing data to true.
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        setHasOtherFormsOfBrowsingData(true);

        toolbar.onSignInStateChange();
        mAdapter.onSignInStateChange();

        RobolectricUtil.runAllBackgroundAndUi();
        DateDividedAdapter.ItemGroup firstGroup = mAdapter.getFirstGroupForTests();
        Assert.assertTrue(infoMenuItem.isVisible());
        Assert.assertTrue(mAdapter.hasListHeader());
        Assert.assertEquals(2, firstGroup.size());

        // Enter search mode
        performMenuAction(R.id.search_menu_id);

        RobolectricUtil.runAllBackgroundAndUi();
        firstGroup = mAdapter.getFirstGroupForTests();
        assertFalse(infoMenuItem.isVisible());
        // The first group should be the history item group from SetUp()
        assertFalse(mAdapter.hasListHeader());
        Assert.assertEquals(3, firstGroup.size());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void testInfoHeaderInSearchModeOnLFFDevice() {
        DeviceInput.setSupportsKeyboardForTesting(true);
        mHistoryManager =
                createHistoryManager(
                        /* clientPackageName= */ null,
                        /* launchedForApp= */ false,
                        /* showAppFilter= */ true);
        mContentManager = mHistoryManager.getContentManagerForTests();
        mAdapter = mContentManager.getAdapter();
        mRecyclerView = mContentManager.getRecyclerView();

        final HistoryManagerToolbar toolbar = mHistoryManager.getToolbarForTests();

        // Sign in and set has other forms of browsing data to true.
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        setHasOtherFormsOfBrowsingData(true);

        RobolectricUtil.runAllBackgroundAndUi();
        DateDividedAdapter.ItemGroup firstGroup = mAdapter.getFirstGroupForTests();
        Assert.assertNull(toolbar.getItemById(R.id.search_menu_id));
        Assert.assertTrue(mAdapter.hasListHeader());
        Assert.assertEquals(2, firstGroup.size());
    }

    @Test
    public void testSearch_NotFound() {
        final HistoryManagerToolbar toolbar = mHistoryManager.getToolbarForTests();

        // Enter search mode
        performMenuAction(R.id.search_menu_id);
        EditText searchText = toolbar.findViewById(R.id.search_text);
        searchText.setText(HISTORY_SEARCH_QUERY);
        layoutRecyclerView();

        TextView emptyText =
                mHistoryManager.getSelectableListLayout().findViewById(R.id.empty_state_text_title);
        assertTrue(emptyText.getText().toString().startsWith("Can’t find that page."));
        assertNotNull(
                mHistoryManager.getSelectableListLayout().findViewById(R.id.empty_state_icon));
    }

    @Test
    public void testAppSpecificToolbar() throws Exception {
        final String appId = "org.chromium.app.AwesomeApp";
        when(mPackageManager.getApplicationInfo(eq(appId), anyInt())).thenReturn(mPackageAppInfo);
        mHistoryManager =
                createHistoryManager(
                        /* clientPackageName= */ appId,
                        /* launchedForApp= */ true,
                        /* showAppFilter= */ false);

        final HistoryManagerToolbar toolbar = mHistoryManager.getToolbarForTests();
        Assert.assertNull(toolbar.getItemById(R.id.close_menu_id));
        Assert.assertEquals(
                NavigationButton.NORMAL_VIEW_BACK, toolbar.getNavigationButtonForTests());

        Resources res = mActivity.getResources();
        Assert.assertEquals(
                "Open in new Chrome text menu is wrong",
                toolbar.getItemById(R.id.selection_mode_open_in_new_tab).getTitle(),
                res.getString(R.string.history_open_in_chrome));
        Assert.assertEquals(
                "Open in new Incognito Chrome menu text is wrong",
                toolbar.getItemById(R.id.selection_mode_open_in_incognito).getTitle(),
                res.getString(R.string.history_open_in_incognito_chrome));
    }

    @Test
    public void testAppSpecificToolbarHeaderStateNotPersisted() throws Exception {
        final String appId = "org.chromium.app.AwesomeApp";
        when(mPackageManager.getApplicationInfo(eq(appId), anyInt())).thenReturn(mPackageAppInfo);
        mHistoryManager =
                createHistoryManager(
                        /* clientPackageName= */ appId,
                        /* launchedForApp= */ true,
                        /* showAppFilter= */ false);
        // The info header is shown the first time, and marked as seen.
        assertTrue(
                mHistoryManager
                        .getContentManagerForTests()
                        .getShouldShowPrivacyDisclaimersIfAvailable());
        assertTrue(mPrefService.getBoolean(Pref.HISTORY_APP_SPECIFIC_INFO_SEEN));
        InfoHeaderPref headerPref = mHistoryManager.getInfoHeaderPrefForTests();
        assertFalse(headerPref.isVisible());
        HistoryManagerToolbar toolbar = mHistoryManager.getToolbarForTests();
        MenuItem infoMenuItem = toolbar.getItemById(R.id.info_menu_id);
        mHistoryManager.onMenuItemClick(infoMenuItem);

        // Verify that the toggled state is not persisted to preference storage.
        assertFalse(headerPref.isVisible());
    }

    @Test
    public void testInvisibleHeader() {
        Assert.assertTrue(mAdapter.hasListHeader());

        // Not sign in and set clear browsing data button to invisible
        mAdapter.setClearBrowsingDataButtonVisibilityForTest(false);
        mAdapter.setPrivacyDisclaimer();

        DateDividedAdapter.ItemGroup firstGroup = mAdapter.getFirstGroupForTests();
        assertFalse(mAdapter.hasListHeader());
        Assert.assertEquals(3, firstGroup.size());
    }

    @Test
    public void testCopyLink() {
        final ClipboardManager clipboardManager =
                (ClipboardManager) mActivity.getSystemService(Context.CLIPBOARD_SERVICE);
        Assert.assertNotNull(clipboardManager);
        clipboardManager.setPrimaryClip(ClipData.newPlainText(null, ""));
        // Clear the clipboard to make sure we start with a clean state.

        final HistoryManagerToolbar toolbar = mHistoryManager.getToolbarForTests();

        // Check that the copy link item is visible when one item is selected.
        toggleItemSelection(2);
        Assert.assertTrue(toolbar.getItemById(R.id.selection_mode_copy_link).isVisible());

        // Check that link is copied to the clipboard.
        performMenuAction(R.id.selection_mode_copy_link);
        Assert.assertEquals(mItem1.getUrl().getSpec(), clipboardManager.getText());

        // Check that the copy link item is not visible when more than one item is selected.
        toggleItemSelection(2);
        toggleItemSelection(3);
        assertFalse(toolbar.getItemById(R.id.selection_mode_copy_link).isVisible());
    }

    @Test
    public void testScrollToLoadEnabled() {
        // Reduce the height available to the recycler view to less than it needs so that scrolling
        // has an effect.
        mHeight--;
        layoutRecyclerView();

        mHistoryProvider.setPaging(PAGE_INCREMENT);
        long timestamp = new Date().getTime();
        mHistoryProvider.addItem(StubbedHistoryProvider.createHistoryItem(2, --timestamp));
        mHistoryProvider.addItem(StubbedHistoryProvider.createHistoryItem(3, --timestamp));
        mHistoryProvider.addItem(StubbedHistoryProvider.createHistoryItem(4, --timestamp));
        mHistoryProvider.addItem(StubbedHistoryProvider.createHistoryItem(5, --timestamp));
        int itemCount = mAdapter.getItemCount();
        // Trigger a reload of items so that the adapter sees that there are now more to load.
        mAdapter.startLoadingItems();

        scrollRecyclerViewToBottom();

        Assert.assertEquals(
                PAGE_INCREMENT + " more Items should be loaded",
                mAdapter.getItemCount(),
                itemCount + PAGE_INCREMENT);
        itemCount = mAdapter.getItemCount();

        scrollRecyclerViewToBottom();
        Assert.assertEquals(
                PAGE_INCREMENT + " more Items should be loaded",
                mAdapter.getItemCount(),
                itemCount + PAGE_INCREMENT);
    }

    @Test
    public void testScrollToLoadDisabled() throws Exception {
        mHistoryProvider.setPaging(PAGE_INCREMENT);
        HistoryContentManager.setScrollToLoadDisabledForTesting(true);
        mHistoryProvider.addItem(StubbedHistoryProvider.createHistoryItem(2, new Date().getTime()));
        mHistoryProvider.addItem(
                StubbedHistoryProvider.createHistoryItem(3, new Date().getTime() - 1));
        mHistoryProvider.addItem(
                StubbedHistoryProvider.createHistoryItem(4, new Date().getTime() - 2));
        mAdapter.startLoadingItems();
        int itemCount = mAdapter.getItemCount();
        scrollRecyclerViewToBottom();

        Assert.assertEquals(
                "Should not load more items into view after scroll",
                mAdapter.getItemCount(),
                itemCount);
        Assert.assertTrue(
                "Footer should be added to the end of the view", mAdapter.hasListFooter());
        Assert.assertEquals(
                "Footer group should contain one item", 1, mAdapter.getLastGroupForTests().size());

        // Verify the button is correctly displayed
        DateDividedAdapter.TimedItem item = mAdapter.getLastGroupForTests().getItemAt(0);
        MoreProgressButton button =
                (MoreProgressButton) ((DateDividedAdapter.FooterItem) item).getView();
        Assert.assertSame(
                "FooterItem view should be MoreProgressButton",
                mAdapter.getMoreProgressButtonForTest(),
                button);
        Assert.assertEquals(
                "State for the MPB should be button",
                MoreProgressButton.State.BUTTON,
                button.getStateForTest());

        // Test click, should load more items
        button.findViewById(R.id.action_button).performClick();

        Assert.assertEquals(
                PAGE_INCREMENT + " more Items should be loaded",
                mAdapter.getItemCount(),
                itemCount + PAGE_INCREMENT);
    }

    @Test
    public void testScrollToLoadEnabled_ShortPageLoadsMoreWithoutScrolling() {
        // A page of visits can merge into only a few entries. The next page should load after
        // layout, without the user scrolling.
        mHistoryProvider.setPaging(PAGE_INCREMENT);
        long timestamp = mItem2.getTimestamp();
        mHistoryProvider.addItem(StubbedHistoryProvider.createHistoryItem(2, --timestamp));
        mHistoryProvider.addItem(StubbedHistoryProvider.createHistoryItem(3, --timestamp));
        mAdapter.startLoadingItems();
        int itemCount = mAdapter.getItemCount();

        // Lay out the list without scrolling, and run the check posted after layout.
        layoutRecyclerView();
        RobolectricUtil.runAllBackgroundAndUi();

        Assert.assertEquals(
                PAGE_INCREMENT + " more items should be loaded without scrolling",
                itemCount + PAGE_INCREMENT,
                mAdapter.getItemCount());
    }

    @Test
    public void testScrollToLoadDisabled_ShortPageDoesNotLoadMoreAfterLayout() {
        // When scroll to load is disabled, more items are only loaded from the footer button.
        HistoryContentManager.setScrollToLoadDisabledForTesting(true);
        mHistoryProvider.setPaging(PAGE_INCREMENT);
        long timestamp = mItem2.getTimestamp();
        mHistoryProvider.addItem(StubbedHistoryProvider.createHistoryItem(2, --timestamp));
        mHistoryProvider.addItem(StubbedHistoryProvider.createHistoryItem(3, --timestamp));
        mAdapter.startLoadingItems();
        int itemCount = mAdapter.getItemCount();

        layoutRecyclerView();
        RobolectricUtil.runAllBackgroundAndUi();

        Assert.assertEquals(
                "Should not load more items after layout", itemCount, mAdapter.getItemCount());
    }

    @Test
    public void testBackPress_clearsSelection() {
        BackPressHandler testHandler =
                new BackPressHandler() {
                    @Override
                    public @BackPressResult int handleBackPress() {
                        return mHistoryManager.handleBackPress();
                    }

                    @Override
                    public NonNullObservableSupplier<Boolean> getHandleBackPressChangedSupplier() {
                        return mHistoryManager.getHandleBackPressChangedSupplier();
                    }
                };
        BackPressHelper.create(mLifecycleOwner, mOnBackPressedDispatcher, testHandler);

        assertFalse(mHistoryManager.getSelectionDelegateForTests().isSelectionEnabled());
        toggleItemSelection(2);
        assertTrue(mHistoryManager.getSelectionDelegateForTests().isSelectionEnabled());
        assertTrue(mHistoryManager.getHandleBackPressChangedSupplier().get());

        ThreadUtils.runOnUiThreadBlocking(mOnBackPressedDispatcher::onBackPressed);

        assertFalse(mHistoryManager.getSelectionDelegateForTests().isSelectionEnabled());
    }

    @Test
    @Config(qualifiers = "sw600dp") // Simulate a tablet screen width.
    public void testBackPress_onTabletInSearch_clearsText() {
        // Arrange 1: Re-initialize HistoryManager in a tablet-with-keyboard configuration.
        DeviceInput.setSupportsKeyboardForTesting(true);
        HistoryManager historyManager =
                createHistoryManager(
                        /* clientPackageName= */ null,
                        /* launchedForApp= */ false,
                        /* showAppFilter= */ false);

        // Arrange 2: Create a test-only handler that delegates to THIS specific historyManager.
        BackPressHandler testHandler =
                new BackPressHandler() {
                    @Override
                    public @BackPressResult int handleBackPress() {
                        return historyManager.handleBackPress();
                    }

                    @Override
                    public NonNullObservableSupplier<Boolean> getHandleBackPressChangedSupplier() {
                        return historyManager.getHandleBackPressChangedSupplier();
                    }
                };
        BackPressHelper.create(mLifecycleOwner, mOnBackPressedDispatcher, testHandler);

        HistoryManagerToolbar toolbar = historyManager.getToolbarForTests();
        EditText searchText = toolbar.getSearchTextForTest();
        assertNotNull(searchText);

        // Act 1 & Assert 1: Search mode is automatic. Type text and verify handler is enabled.
        assertEquals(
                "Search box should be visible on tablet startup.",
                View.VISIBLE,
                searchText.getVisibility());
        ThreadUtils.runOnUiThreadBlocking(() -> searchText.setText("query"));
        assertTrue(
                "Handler should be enabled when search bar has text.",
                historyManager.getHandleBackPressChangedSupplier().get());

        // Act 2: Trigger a back press.
        ThreadUtils.runOnUiThreadBlocking(mOnBackPressedDispatcher::onBackPressed);

        // Assert 2: Text is cleared, view is visible, and handler is now disabled.
        assertTrue(
                "Search text should be empty after back press.",
                searchText.getText().toString().isEmpty());
        assertEquals(
                "Search box should be visible after back press.",
                View.VISIBLE,
                searchText.getVisibility());
        assertFalse(
                "Handler should be disabled when search bar is empty.",
                historyManager.getHandleBackPressChangedSupplier().get());
    }

    @Test
    public void testIncognito_doesNotCreateHistoryProviderOrReadUserPrefs() {
        clearInvocations(mUserPrefsJni);
        when(mIncognitoProfile.isOffTheRecord()).thenReturn(true);

        HistoryManager incognitoHistoryManager =
                new HistoryManager(
                        mIncognitoProfile,
                        mWindowAndroid,
                        mActivity,
                        /* isSeparateActivity= */ true,
                        mSnackbarManager,
                        SupplierUtils.of(mBottomSheetController),
                        mModalDialogManagerSupplier,
                        mActivityResultTracker,
                        /* tabSupplier= */ null,
                        mHistoryProviderSupplier,
                        new HistoryUmaRecorder(),
                        /* clientPackageName= */ null,
                        /* shouldShowClearData= */ true,
                        /* launchedForApp= */ false,
                        /* showAppFilter= */ false,
                        /* shouldClusterByDomain= */ false,
                        /* openHistoryItemCallback= */ null,
                        /* edgeToEdgePadAdjusterGenerator= */ null,
                        new ChromeAsyncTabLauncher(/* incognito= */ false, mActivity),
                        new ChromeAsyncTabLauncher(/* incognito= */ true, mActivity),
                        new HistoryUrlOpenerImpl(mActivity, /* launchedForApp= */ false),
                        CriticalActionLinkoutLauncherImpl::new,
                        SigninAndHistorySyncActivityLauncherImpl.get(),
                        DeviceLockActivityLauncherImpl.get());

        assertNotNull(
                incognitoHistoryManager
                        .getView()
                        .findViewById(R.id.close_history_placeholder_button));
        assertNotNull(incognitoHistoryManager.getView().findViewById(R.id.incognito_history_image));
        assertNull(incognitoHistoryManager.getContentManagerForTests());
        assertNull(incognitoHistoryManager.getSelectableListLayout());
        assertNull(incognitoHistoryManager.getToolbarForTests());

        incognitoHistoryManager.onDestroyed();

        verify(mHistoryProviderSupplier, never()).get();
        verify(mUserPrefsJni, never()).get(any());
    }

    @Test
    public void testOnDestroyed_UnregistersSelectionObserver() {
        SelectionDelegate<HistoryItem> selectionDelegate =
                mHistoryManager.getSelectionDelegateForTests();
        HistoryItemView itemView = (HistoryItemView) getItemView(2);
        assertNotNull(selectionDelegate);
        assertEquals(View.VISIBLE, itemView.getRemoveButtonForTests().getVisibility());

        mHistoryManager.onDestroyed();
        mCreatedHistoryManagers.remove(mHistoryManager);

        // SelectionDelegate notifications after teardown must not reach the destroyed manager.
        selectionDelegate.toggleSelectionForItem(mItem1);
        assertEquals(View.VISIBLE, itemView.getRemoveButtonForTests().getVisibility());
    }

    @Test
    public void testOnDestroyed_UnregistersBackPressObserver() {
        SelectableListLayout<HistoryItem> selectableListLayout =
                mHistoryManager.getSelectableListLayout();
        SelectionDelegate<HistoryItem> selectionDelegate =
                mHistoryManager.getSelectionDelegateForTests();
        assertNotNull(selectableListLayout);
        assertNotNull(selectionDelegate);
        assertFalse(mHistoryManager.getHandleBackPressChangedSupplier().get());

        mHistoryManager.onDestroyed();
        mCreatedHistoryManagers.remove(mHistoryManager);

        // Back-press supplier updates from SelectableListLayout after teardown must not propagate
        // to the destroyed manager.
        selectionDelegate.toggleSelectionForItem(mItem1);
        selectableListLayout.onSelectionStateChange(selectionDelegate.getSelectedItemsAsList());
        assertTrue(selectableListLayout.getHandleBackPressChangedSupplier().get());
        assertFalse(mHistoryManager.getHandleBackPressChangedSupplier().get());
    }

    private @Nullable ValueAnimator getCriticalActionsAnimator(HistoryItemView view) {
        CriticalActionsCoordinator coordinator =
                mAdapter.getCriticalActionsCoordinatorForTests(view);
        Assert.assertNotNull(coordinator);
        return coordinator.getExpansionAnimatorForTesting();
    }

    /** Finishes expanding or collapsing the critical actions of the given view. */
    private void endCriticalActionsAnimation(HistoryItemView view) {
        ValueAnimator animator = getCriticalActionsAnimator(view);
        Assert.assertNotNull(animator);
        animator.end();
    }

    /** Expands the critical actions of the item at the given position and returns their header. */
    private View expandCriticalActionsHeader(int position) {
        View list = expandCriticalActions(position);
        return ((View) list.getParent())
                .findViewById(org.chromium.chrome.browser.history.R.id.critical_actions_header);
    }

    /** Expands the critical actions of the item at the given position and returns their list. */
    private ViewGroup expandCriticalActions(int position) {
        HistoryItemView view = (HistoryItemView) getItemView(position);
        view.getCriticalActionsExpandIcon().performClick();
        endCriticalActionsAnimation(view);
        return view.getCriticalActionsContainer()
                .findViewById(org.chromium.chrome.browser.history.R.id.critical_actions_list);
    }

    private int measureHeight(View view) {
        view.measure(
                MeasureSpec.makeMeasureSpec(mRecyclerView.getWidth(), MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(0, MeasureSpec.UNSPECIFIED));
        return view.getMeasuredHeight();
    }

    private static int getContentEndPadding(HistoryItemView view) {
        return view.findViewById(R.id.content).getPaddingEnd();
    }

    private void toggleItemSelection(int position) {
        final SelectableItemViewBase<HistoryItem> itemView = getItemView(position);
        itemView.performLongClick();
        layoutRecyclerView();
    }

    private void clickItem(int position) {
        getItemView(position).performClick();
    }

    @SuppressWarnings("unchecked")
    private SelectableItemViewBase<HistoryItem> getItemView(int position) {
        ViewHolder mostRecentHolder = mRecyclerView.findViewHolderForAdapterPosition(position);
        Assert.assertTrue(
                mostRecentHolder + " should be instance of SelectableItemViewHolder",
                mostRecentHolder instanceof SelectableItemViewHolder);
        return ((SelectableItemViewHolder<HistoryItem>) mostRecentHolder).getItemView();
    }

    private void setHasOtherFormsOfBrowsingData(final boolean hasOtherForms) {
        mAdapter.hasOtherFormsOfBrowsingData(hasOtherForms);
    }

    private void signInToSupervisedAccount() {
        // Sign in to account. Note that if supervised user is set before sign in, the supervised
        // user setting will be reset.
        mAccountManagerTestRule.addAccount(TestAccounts.ACCOUNT1);
        doReturn(true).when(mProfile).isChild();
        mPrefService.setString(Pref.SUPERVISED_USER_ID, "ChildAccountSUID");
        IncognitoUtils.setEnabledForTesting(false);
        mHistoryManager.getContentManagerForTests().onPreferenceChange();
        layoutRecyclerView();
    }

    private void signOut() {
        // Clear supervised user id.
        mPrefService.setString(Pref.SUPERVISED_USER_ID, "");
        mAccountManagerTestRule.removeAccount(TestAccounts.ACCOUNT1.getId());
    }

    private void performMenuAction(int menuItemId) {
        mHistoryManager.getToolbarForTests().getMenu().performIdentifierAction(menuItemId, 0);
        layoutRecyclerView();
    }

    private void layoutRecyclerView() {
        mRecyclerView.measure(0, 0);
        mRecyclerView.layout(0, 0, 600, mHeight);
    }

    private void scrollRecyclerViewToBottom() {
        mRecyclerView.scrollBy(0, mHeight);
    }
}
