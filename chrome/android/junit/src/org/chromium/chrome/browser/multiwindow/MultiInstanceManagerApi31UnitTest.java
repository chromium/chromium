// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.multiwindow;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.argThat;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.reset;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.multiwindow.MultiWindowUtils.INVALID_TASK_ID;
import static org.chromium.chrome.browser.tabwindow.TabWindowManager.INVALID_WINDOW_ID;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.ActivityManager.AppTask;
import android.app.ActivityManager.RecentTaskInfo;
import android.app.Dialog;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.Intent;
import android.text.TextUtils;
import android.util.Pair;
import android.util.SparseBooleanArray;

import androidx.test.core.app.ApplicationProvider;

import com.google.android.material.textfield.TextInputEditText;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.stubbing.Answer;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.shadow.api.Shadow;
import org.robolectric.shadows.ShadowActivity;
import org.robolectric.shadows.ShadowContextImpl;
import org.robolectric.shadows.ShadowDialog;
import org.robolectric.shadows.ShadowToast;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.DeviceInfo;
import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.TestChromeTabbedActivity;
import org.chromium.chrome.browser.app.tabmodel.TabModelOrchestrator;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.multiwindow.MultiInstanceDataProto.InstanceData;
import org.chromium.chrome.browser.multiwindow.MultiInstanceDataProto.MultiInstanceData;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.AllocatedIdInfo;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.CloseWindowAppSource;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.InstanceAllocationType;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.NewWindowAppSource;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.PersistedInstanceType;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.SessionStartupPolicy;
import org.chromium.chrome.browser.multiwindow.UiUtils.NameWindowDialogSource;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedEntriesManagerTracker;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedEntriesManagerTrackerFactory;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeatures;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeaturesJni;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tabmodel.MismatchedIndicesHandler;
import org.chromium.chrome.browser.tabmodel.SupportedProfileType;
import org.chromium.chrome.browser.tabmodel.TabClosingSource;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorBase;
import org.chromium.components.browser_ui.desktop_windowing.AppHeaderState;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager;
import org.chromium.components.browser_ui.widget.MenuOrKeyboardActionController;
import org.chromium.components.messages.DismissReason;
import org.chromium.components.messages.MessageBannerProperties;
import org.chromium.components.messages.MessageDispatcher;
import org.chromium.components.messages.MessageIdentifier;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.test.util.MockitoHelper;
import org.chromium.ui.widget.ToastManager;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import java.util.function.Supplier;
import java.util.stream.Collectors;

/** Unit tests for {@link MultiInstanceManagerApi31}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = {ShadowToast.class})
@EnableFeatures({
    ChromeFeatureList.SESSION_RESTORE_AFTER_CRASH,
    ChromeFeatureList.INCOGNITO_AS_WINDOW_FULL_SCREEN
})
public class MultiInstanceManagerApi31UnitTest {
    // Activity#getTaskId() has no setter in Robolectric and returns 0; this test subclass allows
    // assigning unique task IDs.
    private static class TestActivity extends Activity {
        private int mTaskId;
        private List<Activity> mFinishedActivitiesSink;

        @Override
        public int getTaskId() {
            return mTaskId;
        }

        @Override
        public void finishAndRemoveTask() {
            super.finishAndRemoveTask();
            if (mFinishedActivitiesSink != null) {
                mFinishedActivitiesSink.add(this);
            }
        }
    }

    private static class TestMultiInstanceManagerApi31 extends MultiInstanceManagerApi31 {
        // Running tasks containing Chrome activity ~ ActivityManager.getAppTasks()
        private final Set<Integer> mAppTaskIds = new HashSet<>();

        private Activity mAdjacentInstance;

        // To save instances info, if desired by the test.
        protected boolean mTestBuildInstancesList;
        private final List<InstanceInfo> mTestInstanceInfos = new ArrayList<>();

        private TestMultiInstanceManagerApi31(
                Activity activity,
                MonotonicObservableSupplier<TabModelOrchestrator> tabModelOrchestratorSupplier,
                MultiWindowModeStateDispatcher multiWindowModeStateDispatcher,
                ActivityLifecycleDispatcher activityLifecycleDispatcher,
                NonNullObservableSupplier<ModalDialogManager> modalDialogManagerSupplier,
                MenuOrKeyboardActionController menuOrKeyboardActionController,
                Supplier<DesktopWindowStateManager> desktopWindowStateManagerSupplier) {
            super(
                    activity,
                    tabModelOrchestratorSupplier,
                    multiWindowModeStateDispatcher,
                    activityLifecycleDispatcher,
                    modalDialogManagerSupplier,
                    menuOrKeyboardActionController,
                    desktopWindowStateManagerSupplier);
            MultiWindowUtils.setAppTaskIdsForTesting(mAppTaskIds);
        }

        private void createInstance(int instanceId, Activity activity) {
            ChromeMultiInstancePersistentStore.writeActiveTabUrl(
                    instanceId, "https://id-" + instanceId + ".com");
            ApplicationStatus.onStateChangeForTesting(activity, ActivityState.CREATED);
            updateTasksWithoutDestroyingActivity(instanceId, activity);
            addInstanceInfo(instanceId, activity.getTaskId());
        }

        private void setAdjacentInstance(Activity activity) {
            mAdjacentInstance = activity;
        }

        private void addInstanceInfo(int instanceId, int taskId) {
            ChromeMultiInstancePersistentStore.writeLastAccessedTime(instanceId);
            ChromeMultiInstancePersistentStore.writeProfileType(
                    instanceId, SupportedProfileType.REGULAR);
            if (mTestBuildInstancesList) {
                int numberOfInstances = mTestInstanceInfos.size();
                int type =
                        (numberOfInstances == 0)
                                ? InstanceInfo.Type.CURRENT
                                : InstanceInfo.Type.ADJACENT;
                mTestInstanceInfos.add(
                        new InstanceInfo(
                                instanceId,
                                taskId,
                                type,
                                ChromeMultiInstancePersistentStore.readActiveTabUrl(instanceId),
                                /* title= */ "",
                                /* customTitle= */ null,
                                /* tabCount= */ 0,
                                /* incognitoTabCount= */ 0,
                                /* isIncognitoSelected= */ false,
                                ChromeMultiInstancePersistentStore.readLastAccessedTime(instanceId),
                                ChromeMultiInstancePersistentStore.readClosureTime(instanceId)));
            }
        }

        private void updateTasksWithoutDestroyingActivity(int instanceId, Activity activity) {
            if (instanceId == INVALID_WINDOW_ID) {
                mAppTaskIds.remove(activity.getTaskId());
            } else {
                mAppTaskIds.add(activity.getTaskId());
            }
        }

        @Override
        protected boolean isRunningInAdjacentWindow(
                SparseBooleanArray visibleTasks, Activity activity) {
            return activity == mAdjacentInstance;
        }

        @Override
        protected void installTabModelObserver() {}

        @Override
        public List<InstanceInfo> getInstanceInfo(
                @PersistedInstanceType int persistedInstanceType) {
            if (mTestBuildInstancesList) {
                return mTestInstanceInfos;
            }
            return super.getInstanceInfo(persistedInstanceType);
        }
    }

    private static final int INSTANCE_ID_1 = 1;
    private static final int INSTANCE_ID_2 = 2;
    private static final int PASSED_ID_2 = 2;
    private static final int PASSED_ID_INVALID = INVALID_WINDOW_ID;
    private static final int TASK_ID_56 = 56;
    private static final int TASK_ID_57 = 57;
    private static final int TASK_ID_58 = 58;
    private static final int TASK_ID_59 = 59;
    private static final int TASK_ID_60 = 60;
    private static final int TASK_ID_61 = 61;
    private static final int TASK_ID_62 = 62;
    private static final int TASK_ID_63 = 63;

    private static final String TITLE1 = "title1";
    private static final String TITLE2 = "title2";
    private static final String TITLE3 = "title3";
    private static final GURL URL1 = JUnitTestGURLs.URL_1;
    private static final GURL URL2 = JUnitTestGURLs.URL_2;
    private static final GURL URL3 = JUnitTestGURLs.URL_3;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Rule public FakeTimeTestRule mFakeTimeTestRule = new FakeTimeTestRule();

    @Mock private MultiWindowModeStateDispatcher mMultiWindowModeStateDispatcher;
    @Mock private TabModelOrchestrator mTabModelOrchestrator;
    @Mock private ActivityManager mActivityManager;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private ActivityLifecycleDispatcher mActivityLifecycleDispatcher;
    @Mock private MenuOrKeyboardActionController mMenuOrKeyboardActionController;
    @Mock private Supplier<DesktopWindowStateManager> mDesktopWindowStateManagerSupplier;
    @Mock private DesktopWindowStateManager mDesktopWindowStateManager;
    @Mock private AppHeaderState mAppHeaderState;
    @Mock private TabReparentingDelegate mTabReparentingDelegate;

    @Mock private TabGroupSyncFeatures.Natives mTabGroupSyncFeaturesJniMock;
    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private Profile mProfile;
    @Mock private Profile mIncognitoProfile;
    @Mock private ProfileProvider mProfileProvider;
    @Mock private MismatchedIndicesHandler mMismatchedIndicesHandler;
    @Mock private TabModelSelectorBase mTabModelSelector;
    @Mock private TabModel mNormalTabModel;
    @Mock private TabModel mIncognitoTabModel;
    @Mock private Tab mTab1;
    @Mock private Tab mTab2;
    @Mock private Tab mTab3;

    @Mock private RecentlyClosedEntriesManagerTracker mRecentlyClosedTracker;
    @Mock private MessageDispatcher mMessageDispatcher;

    @Captor private ArgumentCaptor<List<Integer>> mIntegerListCaptor;
    @Captor private ArgumentCaptor<List<InstanceInfo>> mInstanceInfoListCaptor;

    private final SettableMonotonicObservableSupplier<TabModelOrchestrator>
            mTabModelOrchestratorSupplier = ObservableSuppliers.createMonotonic();
    private SettableNonNullObservableSupplier<ModalDialogManager> mModalDialogManagerSupplier;
    private final OneshotSupplierImpl<ProfileProvider> mProfileProviderSupplier =
            new OneshotSupplierImpl<>();

    private TestActivity mActivityTask56;
    private TestActivity mActivityTask57;
    private TestActivity mActivityTask58;
    private TestActivity mActivityTask59;
    private TestActivity mActivityTask60;
    private TestActivity mActivityTask61;
    private TestChromeTabbedActivity mTabbedActivityTask62;
    private TestChromeTabbedActivity mTabbedActivityTask63;
    private TestChromeTabbedActivity mTabbedActivityTask64;
    private TestChromeTabbedActivity mTabbedActivityTask65;
    private TestChromeTabbedActivity mTabbedActivityTask66;

    Activity mCurrentActivity;
    Activity[] mActivityPool;
    Activity[] mTabbedActivityPool;
    private TestMultiInstanceManagerApi31 mMultiInstanceManager;
    private int mNormalTabCount;
    private int mIncognitoTabCount;
    private final List<Activity> mFinishedActivities = new ArrayList<>();

    private TestMultiInstanceManagerApi31 createTestMultiInstanceManager(Activity activity) {
        return new TestMultiInstanceManagerApi31(
                activity,
                mTabModelOrchestratorSupplier,
                mMultiWindowModeStateDispatcher,
                mActivityLifecycleDispatcher,
                mModalDialogManagerSupplier,
                mMenuOrKeyboardActionController,
                mDesktopWindowStateManagerSupplier);
    }

    @Before
    public void setUp() {
        mModalDialogManagerSupplier = ObservableSuppliers.createNonNull(mModalDialogManager);
        mTabModelOrchestratorSupplier.set(mTabModelOrchestrator);
        MultiInstanceOrchestratorImpl.setTabReparentingDelegateForTesting(mTabReparentingDelegate);
        MultiInstanceOrchestratorFactory.setInstance(MultiInstanceOrchestratorImpl.getInstance());

        TabGroupSyncFeaturesJni.setInstanceForTesting(mTabGroupSyncFeaturesJniMock);
        when(mTabGroupSyncFeaturesJniMock.isTabGroupSyncEnabled(any())).thenReturn(true);

        ShadowContextImpl shadowAppContext =
                Shadow.extract(
                        ((ContextWrapper) ApplicationProvider.getApplicationContext())
                                .getBaseContext());
        shadowAppContext.setSystemService(Context.ACTIVITY_SERVICE, mActivityManager);
        when(mActivityManager.getAppTasks()).thenReturn(new ArrayList<>());

        mActivityTask56 = createActivity(TASK_ID_56);
        mActivityTask57 = createActivity(TASK_ID_57);
        mActivityTask58 = createActivity(TASK_ID_58);
        mActivityTask59 = createActivity(TASK_ID_59);
        mActivityTask60 = createActivity(TASK_ID_60);
        mActivityTask61 = createActivity(TASK_ID_61);
        mTabbedActivityTask62 = createTabbedActivity(TASK_ID_62);
        mTabbedActivityTask63 = createTabbedActivity(TASK_ID_63);
        mTabbedActivityTask64 = createTabbedActivity(/* taskId= */ 0);
        mTabbedActivityTask65 = createTabbedActivity(/* taskId= */ 0);
        mTabbedActivityTask66 = createTabbedActivity(/* taskId= */ 0);

        mProfileProviderSupplier.set(mProfileProvider);
        when(mIncognitoProfile.isOffTheRecord()).thenReturn(true);
        MultiWindowTestUtils.ensureInitialized();

        mActivityPool =
                new Activity[] {
                    mActivityTask56,
                    mActivityTask57,
                    mActivityTask58,
                    mActivityTask59,
                    mActivityTask60,
                    mActivityTask61,
                    mTabbedActivityTask62,
                    mTabbedActivityTask63,
                };
        mCurrentActivity = mActivityTask56;
        MultiWindowTestUtils.setupTabModelSelectorFactory(mProfile, mIncognitoProfile);
        mMultiInstanceManager = spy(createTestMultiInstanceManager(mCurrentActivity));

        mTabbedActivityPool =
                new Activity[] {
                    mTabbedActivityTask62,
                    mTabbedActivityTask63,
                    mTabbedActivityTask64,
                    mTabbedActivityTask65,
                    mTabbedActivityTask66,
                };

        when(mDesktopWindowStateManagerSupplier.get()).thenReturn(mDesktopWindowStateManager);
        when(mDesktopWindowStateManager.getAppHeaderState()).thenReturn(mAppHeaderState);
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {});
        when(mNormalTabModel.getProfile()).thenReturn(mProfile);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mTabModelSelector.getCurrentTabModelSupplier())
                .thenReturn(ObservableSuppliers.createMonotonic(mNormalTabModel));
        doNothing()
                .when(mMultiInstanceManager)
                .showTargetSelectorDialog(MockitoHelper.anyCallback(), anyInt(), anyInt());

        MultiWindowTestUtils.enableMultiInstance();
        RecentlyClosedEntriesManagerTrackerFactory.setInstanceForTesting(mRecentlyClosedTracker);
        doReturn(mMessageDispatcher).when(mMultiInstanceManager).getMessageDispatcher();
    }

    @After
    public void tearDown() {
        MultiWindowTestUtils.resetInstanceInfo();
        TabWindowManagerSingleton.resetTabModelSelectorFactoryForTesting();
        ApplicationStatus.destroyForJUnitTests();
        mMultiInstanceManager.mTestBuildInstancesList = false;
        ShadowToast.reset();
        ToastManager.resetForTesting();
        DeviceInfo.setIsDesktopForTesting(false);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ALLOC_INSTANCE_ID_INCREASED_DEFAULT_RANGE)
    public void testAllocInstanceId_reachesMaximum() {
        assertTrue(mMultiInstanceManager.mMaxInstances < mActivityPool.length);
        int index = 0;
        for (; index < mMultiInstanceManager.mMaxInstances; ++index) {
            assertEquals(index, allocInstanceIndex(PASSED_ID_INVALID, mActivityPool[index]));
        }
        assertEquals(
                INVALID_WINDOW_ID, allocInstanceIndex(PASSED_ID_INVALID, mActivityPool[index]));

        // Activity ID 1 gets removed from memory.
        softCloseInstance(mActivityPool[1]);

        // We allocated max number of instances already. Activity Id 1 is was removed but
        // remains mapped to a task still alive. No more new allocation is possible.
        assertIsNewTask(TASK_ID_60);
        assertEquals(-1, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask60));

        // New allocation becomes possible only after a task is gone.
        removeTaskOnRecentsScreen(mActivityPool[2]);
        assertIsNewTask(TASK_ID_61);
        assertEquals(2, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask61));
    }

    @Test
    public void testAllocInstanceId_destroyedInstanceMappedBackToItsTask() {
        int index = 0;
        for (; index < mMultiInstanceManager.mMaxInstances; ++index) {
            assertEquals(index, allocInstanceIndex(PASSED_ID_INVALID, mActivityPool[index]));
        }

        softCloseInstance(mActivityPool[1]);

        // New instance is assigned the instance ID 1 again when the associated task is
        // brought foreground and attempts to recreate the activity.
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityPool[1]));
    }

    @Test
    public void
            testAllocInstanceId_sessionStartupPolicy_createNew_refrainsFromUsingExistingInstanceState() {
        DeviceInfo.setIsDesktopForTesting(true);
        // Allocate instance 0 and 1.
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityPool[0]));
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityPool[1]));

        // Simulate closing instance 1 from recents (instance 1 now has persisted state).
        removeTaskOnRecentsScreen(mActivityPool[1]);

        // Reset the delegate to simulate launching in a new browser process.
        TabbedStartupWindowPolicyDelegate.setInstanceForTesting(null);

        // Mark session startup policy as CREATE_NEW.
        ChromeMultiInstancePersistentStore.writeSessionStartupPolicy(
                SessionStartupPolicy.CREATE_NEW);

        // Allocating a new window should refrain from using instance 1 and allocate brand-new
        // instance 2.
        assertEquals(2, allocInstanceIndex(PASSED_ID_INVALID, mActivityPool[1]));
    }

    @Test
    public void testAllocInstanceId_restoreOnStartup_newTabAllocatesNewId() {
        DeviceInfo.setIsDesktopForTesting(true);

        // Allocate instance 0 and 1.
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityPool[0]));
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityPool[1]));

        // Simulate closing instance 1 from recents (instance 1 now has persisted state).
        removeTaskOnRecentsScreen(mActivityPool[1]);

        // Reset the delegate to simulate launching in a new browser process.
        TabbedStartupWindowPolicyDelegate.setInstanceForTesting(null);

        // Set the cached startup policy to NEW_TAB.
        ChromeMultiInstancePersistentStore.writeRestoreOnStartupPrefValue(
                SessionStartupPref.NEW_TAB);

        // Allocating a new window should refrain from using instance 1 (since we want a new window)
        // and allocate brand-new instance 2.
        assertEquals(2, allocInstanceIndex(PASSED_ID_INVALID, mActivityPool[1]));
    }

    @Test
    public void testAllocInstanceId_restoreOnStartup_UrlsAllocatesNewId() {
        DeviceInfo.setIsDesktopForTesting(true);

        // Allocate instance 0 and 1.
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityPool[0]));
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityPool[1]));

        // Simulate closing instance 1 from recents (instance 1 now has persisted state).
        removeTaskOnRecentsScreen(mActivityPool[1]);

        // Reset the delegate to simulate launching in a new browser process.
        TabbedStartupWindowPolicyDelegate.setInstanceForTesting(null);

        // Set the cached startup policy to URLS.
        ChromeMultiInstancePersistentStore.writeRestoreOnStartupPrefValue(SessionStartupPref.URLS);

        // Allocating a new window should refrain from using instance 1 (since we want a new window)
        // and allocate brand-new instance 2.
        assertEquals(2, allocInstanceIndex(PASSED_ID_INVALID, mActivityPool[1]));
    }

    @Test
    public void testAllocInstanceId_removeTaskOnRecentScreen() {
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask56));
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57));
        assertEquals(2, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask58));

        removeTaskOnRecentsScreen(mActivityTask57);

        // New instantiation picks up the smallest available ID.
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask59));
    }

    @Test
    public void testAllocInstanceId_assignPassedInstanceID() {
        // Take always the the passed ID if valid. This can be from switcher UI, explicitly
        // chosen by a user.
        assertEquals(PASSED_ID_2, allocInstanceIndex(PASSED_ID_2, mActivityTask58));
    }

    @Test
    public void testAllocInstanceId_allowPassedInstanceIdValueGreaterThanMaxLimitValue() {
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask56));

        // Honor a passed ID with value greater than the max instance limit value. This is possible
        // after an instance limit downgrade.
        assertEquals(10, allocInstanceIndex(10, mActivityTask59));
    }

    @Test
    public void testAllocInstanceId_createFreshNewInstance() {
        int index = 0;
        final int finalIndex = mMultiInstanceManager.mMaxInstances - 1;

        // Allocate all except |finalIndex|.
        for (; index < finalIndex; ++index) {
            assertEquals(index, allocInstanceIndex(PASSED_ID_INVALID, mActivityPool[index]));
        }

        removeTaskOnRecentsScreen(mActivityPool[1]);

        // New instantiation picks up the one without persistent state data if asked to do so.
        // Note that ID for mActivityPool[1] is not chosen since it is still mapped to a task
        // internally.
        assertEquals(
                finalIndex,
                allocInstanceIndex(PASSED_ID_INVALID, mActivityTask61, /* preferNew= */ true));
    }

    @Test
    public void testAllocInstanceId_preferNew_atDowngradedInstanceLimit() {
        // Set initial instance limit and allocate ids for max instances.
        MultiWindowUtils.setMaxInstancesForTesting(3);
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask56));
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57));
        assertEquals(2, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask58));

        // Decrease instance limit.
        MultiWindowUtils.setMaxInstancesForTesting(2);

        // Simulate deletion of instance0, so id=0 becomes available.
        MultiWindowUtils.removeInstanceInfo(0, CloseWindowAppSource.OTHER);

        // Trying to allocate a new instance with preferNew should fail.
        MultiInstanceManagerApi31 multiInstanceManager =
                createTestMultiInstanceManager(mActivityTask59);
        MultiWindowUtils.setAppTaskIdsForTesting(
                new HashSet<>(Arrays.asList(TASK_ID_57, TASK_ID_58, TASK_ID_59)));
        AllocatedIdInfo instanceIdInfo =
                multiInstanceManager.allocInstanceId(
                        PASSED_ID_INVALID,
                        TASK_ID_59,
                        /* preferNew= */ true,
                        /* isIncognitoIntent= */ false);
        assertEquals(
                "Should not allocate valid instance id when at limit.",
                INVALID_WINDOW_ID,
                (int) instanceIdInfo.instanceId);
        assertEquals(
                "Should return PREFER_NEW_INVALID_INSTANCE.",
                InstanceAllocationType.PREFER_NEW_INVALID_INSTANCE,
                (int) instanceIdInfo.allocationType);
    }

    @Test
    public void testAllocInstanceId_preferNew_withInactiveInstance_allocatesNewId() {
        // Set initial instance limit and allocate ids for max instances.
        MultiWindowUtils.setMaxInstancesForTesting(3);
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask56));
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57));
        assertEquals(2, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask58));

        // Make one instance inactive.
        removeTaskOnRecentsScreen(mActivityTask57);

        // Now we have 2 active instances (0, 2) and 1 inactive instance (1).
        // Total instances = 3, max instances = 3.

        // Try to allocate a new instance with preferNew. This should succeed and allocate a new
        // instance ID outside of the mMaxInstances range as we only consider active instances.
        AllocatedIdInfo instanceIdInfo =
                mMultiInstanceManager.allocInstanceId(
                        PASSED_ID_INVALID,
                        TASK_ID_59,
                        /* preferNew= */ true,
                        /* isIncognitoIntent= */ false);
        assertEquals("Should allocate a new instance id.", 3, (int) instanceIdInfo.instanceId);
        assertEquals(
                "Should return PREFER_NEW_INSTANCE_NEW_TASK.",
                InstanceAllocationType.PREFER_NEW_INSTANCE_NEW_TASK,
                (int) instanceIdInfo.allocationType);
    }

    @Test
    public void testAllocInstance_pickMruInstance() throws InterruptedException {
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask56));
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57));
        assertEquals(2, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask58));

        removeTaskOnRecentsScreen(mActivityTask57);
        removeTaskOnRecentsScreen(mActivityTask58);

        // New instantiation picks up the most recently used one.
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(1);
        // These two writes can often use the same timestamp, and cause the result to be random.
        // Wait for the next millisecond to guarantee this doesn't happen.
        mFakeTimeTestRule.advanceMillis(1);
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(2); // Accessed most recently.

        assertEquals(2, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask59));
        removeTaskOnRecentsScreen(mActivityTask59);

        ChromeMultiInstancePersistentStore.writeLastAccessedTime(
                1); // instance ID 1 is now the MRU.
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask60));
    }

    @Test
    public void testGetInstanceInfo_closesInstancesOlderThanSixMonths() {
        // Current activity is mActivityTask56, managed by mMultiInstanceManager.
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask56));
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57));
        assertEquals(2, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask58));
        assertEquals(3, mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY).size());

        // Advancing time by well over six months.
        mFakeTimeTestRule.advanceMillis(MultiInstanceManagerApi31.SIX_MONTHS_MS + 5000000);
        // Closing the two other instances that are not managing the current activity.
        assertEquals(1, mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY).size());
        verify(mMultiInstanceManager, times(1))
                .closeWindows(
                        mIntegerListCaptor.capture(),
                        eq(CloseWindowAppSource.RETENTION_PERIOD_EXPIRATION));
        List<List<Integer>> capturedLists = mIntegerListCaptor.getAllValues();
        assertEquals(1, capturedLists.size());
        assertEquals(2, capturedLists.get(0).size());
    }

    @Test
    public void testRemoveInvalidInstanceData_doesNotCloseCurrentInstanceEvenIfExpired() {
        // Setup current activity and instance.
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mCurrentActivity));
        mMultiInstanceManager.initialize(0, TASK_ID_56, SupportedProfileType.MIXED);

        // Advance time by over six months.
        mFakeTimeTestRule.advanceMillis(MultiInstanceManagerApi31.SIX_MONTHS_MS + 1000);

        // Instance 0 is the current instance, it should NOT be closed.
        assertEquals(1, mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY).size());
        verify(mMultiInstanceManager, never())
                .closeWindows(any(), eq(CloseWindowAppSource.RETENTION_PERIOD_EXPIRATION));
    }

    @Test
    public void testRemoveInvalidInstanceData_closesExpiredInactiveInstance() {
        // Setup current activity and instance.
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mCurrentActivity));
        mMultiInstanceManager.initialize(0, TASK_ID_56, SupportedProfileType.MIXED);

        // Setup another instance and make it inactive.
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57));
        removeTaskOnRecentsScreen(mActivityTask57);

        // Advance time by over six months.
        mFakeTimeTestRule.advanceMillis(MultiInstanceManagerApi31.SIX_MONTHS_MS + 1000);

        // Instance 1 is expired and inactive, it should be closed.
        // Instance 0 is expired but current, it should not be closed.
        assertEquals(1, mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY).size());
        assertEquals(
                0,
                mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY).get(0).instanceId);
        verify(mMultiInstanceManager, times(1))
                .closeWindows(any(), eq(CloseWindowAppSource.RETENTION_PERIOD_EXPIRATION));
    }

    @Test
    public void testAllocInstanceId_cleansUpExpiredInstanceBeforeAllocation() {
        // Setup an existing instance.
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask56));
        mMultiInstanceManager.initialize(0, TASK_ID_56, SupportedProfileType.MIXED);

        // Simulate activity destruction and task removal (inactive instance).
        removeTaskOnRecentsScreen(mActivityTask56);

        // Advance time by over six months.
        mFakeTimeTestRule.advanceMillis(MultiInstanceManagerApi31.SIX_MONTHS_MS + 1000);

        // Now allocate a new instance for a new activity.
        // The old instance 0 should be cleaned up because it is expired and not the current
        // activity.
        // Then ID 0 should be re-allocated as a NEW instance.
        AllocatedIdInfo info =
                mMultiInstanceManager.allocInstanceId(
                        PASSED_ID_INVALID,
                        TASK_ID_57,
                        /* preferNew= */ false,
                        /* isIncognitoIntent= */ false);

        assertEquals(0, info.instanceId);
        assertEquals(InstanceAllocationType.NEW_INSTANCE_NEW_TASK, info.allocationType);
        verify(mMultiInstanceManager, times(1))
                .closeWindows(any(), eq(CloseWindowAppSource.RETENTION_PERIOD_EXPIRATION));
    }

    @Test
    public void testGetInstanceInfo_size_hardClosure() {
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask56));
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57));
        assertEquals(2, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask58));
        mMultiInstanceManager.setAdjacentInstance(mActivityTask57);

        assertEquals(3, mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY).size());

        // Removing a task from recent screen doesn't affect instance info list.
        removeTaskOnRecentsScreen(mActivityTask58);
        assertEquals(3, mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY).size());

        // Activity destroyed in the background due to memory constraint has no impact either.
        softCloseInstance(mActivityTask57);
        assertEquals(3, mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY).size());

        // Closing an instance removes the entry.
        mMultiInstanceManager.closeWindows(
                Collections.singletonList(1), CloseWindowAppSource.OTHER);
        assertEquals(2, mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY).size());
    }

    @Test
    public void testGetInstanceInfo_size_incognitoWindow_hardClosure() {
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask56));
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57));
        assertEquals(2, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask58));
        ChromeMultiInstancePersistentStore.writeTabCount(
                0, /* normalTabCount= */ 0, /* incognitoTabCount= */ 1);
        ChromeMultiInstancePersistentStore.writeTabCount(
                1, /* normalTabCount= */ 0, /* incognitoTabCount= */ 1);
        ChromeMultiInstancePersistentStore.writeTabCount(
                2, /* normalTabCount= */ 0, /* incognitoTabCount= */ 1);
        mMultiInstanceManager.setAdjacentInstance(mActivityTask57);

        assertEquals(3, mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY).size());

        // Activity destroyed in the background due to memory constraint has no impact.
        softCloseInstance(mActivityTask57);
        assertEquals(3, mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY).size());

        // Removing a task from recent screen cleans up the incognito window.
        removeTaskOnRecentsScreen(mActivityTask58);
        assertEquals(2, mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY).size());

        // Closing an instance from CloseWindowAppSource.OTHER cleans up the incognito window.
        mMultiInstanceManager.closeWindows(
                Collections.singletonList(1), CloseWindowAppSource.OTHER);
        assertEquals(1, mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY).size());

        // Closing an instance from CloseWindowAppSource.WINDOW_MANAGER cleans up the incognito
        // window.
        mMultiInstanceManager.closeWindows(
                Collections.singletonList(0), CloseWindowAppSource.WINDOW_MANAGER);
        assertEquals(0, mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY).size());
    }

    @Test
    public void testGetInstanceInfo_size_softClosure() {
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask56));
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57));
        assertEquals(2, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask58));
        mMultiInstanceManager.setAdjacentInstance(mActivityTask57);

        assertEquals(3, mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY).size());

        // Removing a task from recent screen doesn't affect instance info list.
        removeTaskOnRecentsScreen(mActivityTask58);
        assertEquals(3, mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY).size());

        // Trigger a soft closure on this window.
        softCloseInstance(mActivityTask57);
        assertEquals(3, mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY).size());

        // Soft closing an instance does not delete persisted state for the entry.
        mMultiInstanceManager.closeWindows(
                Collections.singletonList(1), CloseWindowAppSource.WINDOW_MANAGER);
        List<InstanceInfo> instanceInfoList =
                mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY);
        assertEquals(2, instanceInfoList.size());
        assertTrue(ChromeMultiInstancePersistentStore.readMarkedForDeletion(/* instanceId= */ 1));
        assertFalse(ChromeMultiInstancePersistentStore.readMarkedForDeletion(/* instanceId= */ 0));
        assertFalse(ChromeMultiInstancePersistentStore.readMarkedForDeletion(/* instanceId= */ 2));
    }

    @Test
    public void testGetRecentlyClosedInstances() {
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask56));
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57));
        assertEquals(2, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask58));

        // Make instance1 inactive, but still usable.
        removeTaskOnRecentsScreen(mActivityTask57);

        // Close instance2 from the window manager, this should make it inactive and unusable (ie.
        // marked for deletion).
        mMultiInstanceManager.closeWindows(List.of(2), CloseWindowAppSource.WINDOW_MANAGER);
        destroyActivity(mActivityTask58);

        // Verify #getInstanceInfo() lists.
        List<InstanceInfo> activeInstances =
                mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ACTIVE);
        List<InstanceInfo> inactiveUsableInstances =
                mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.INACTIVE);
        assertEquals(
                "Total # of usable instances is incorrect.",
                2,
                mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY).size());
        assertEquals("# of active instances is incorrect.", 1, activeInstances.size());
        assertEquals(
                "# of inactive, usable instances is incorrect.", 1, inactiveUsableInstances.size());
        assertEquals("Instance 0 should be active.", 0, activeInstances.get(0).instanceId);
        assertEquals(
                "Instance 1 should be inactive.", 1, inactiveUsableInstances.get(0).instanceId);

        // Verify #getRecentlyClosedInstances() list.
        List<InstanceInfo> closedInstances = mMultiInstanceManager.getRecentlyClosedInstances();
        assertEquals(2, closedInstances.size());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testGetRecentlyClosedInstances_excludesIncognitoWindows() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask56));
        assertEquals(1, allocInstanceIndex(1, mActivityTask57));
        ChromeMultiInstancePersistentStore.writeProfileType(1, SupportedProfileType.OFF_THE_RECORD);

        // Make instance1 inactive, but still usable.
        removeTaskOnRecentsScreen(mActivityTask57);

        // Verify #getInstanceInfo() lists.
        List<InstanceInfo> activeInstances =
                mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ACTIVE);
        List<InstanceInfo> inactiveUsableInstances =
                mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.INACTIVE);
        assertEquals(
                "Total # of usable instances is incorrect.",
                2,
                mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY).size());
        assertEquals("# of active instances is incorrect.", 1, activeInstances.size());
        assertEquals(
                "# of inactive, usable instances is incorrect.", 1, inactiveUsableInstances.size());
        assertEquals("Instance 0 should be active.", 0, activeInstances.get(0).instanceId);
        assertEquals(
                "Instance 1 should be inactive.", 1, inactiveUsableInstances.get(0).instanceId);

        // Verify #getRecentlyClosedInstances() list.
        List<InstanceInfo> closedInstances = mMultiInstanceManager.getRecentlyClosedInstances();
        assertEquals("# of recently closed instances is incorrect.", 0, closedInstances.size());
    }

    @Test
    public void testGetRecentlyClosedInstances_appTasksOmitsRunningActivity_keepsTaskMapping() {
        // Simulate a running second tabbed activity whose task is omitted by #getAppTasks().
        var manager = setupInstanceOmittedFromAppTasks(INSTANCE_ID_2, mTabbedActivityTask62);

        // Query recently closed instances, which triggers invalid instance data cleanup.
        List<InstanceInfo> closed = manager.getRecentlyClosedInstances();

        // Verify that the running activity's task mapping is preserved and reported as active.
        assertEquals(TASK_ID_62, ChromeMultiInstancePersistentStore.readTaskId(INSTANCE_ID_2));
        assertTrue(closed.stream().noneMatch(info -> info.instanceId == INSTANCE_ID_2));
        assertTrue(
                manager.getInstanceInfo(PersistedInstanceType.ACTIVE).stream()
                        .anyMatch(info -> info.instanceId == INSTANCE_ID_2));
    }

    @Test
    public void testGetRecentlyClosedInstances_appTasksOmitsFinishingActivity_removesTaskMapping() {
        // Simulate a finishing second tabbed activity whose task is omitted by #getAppTasks().
        var manager = setupInstanceOmittedFromAppTasks(INSTANCE_ID_2, mTabbedActivityTask63);
        mTabbedActivityTask63.finish();

        // Query recently closed instances, which triggers invalid instance data cleanup.
        List<InstanceInfo> closed = manager.getRecentlyClosedInstances();

        // Verify that the finishing activity's task mapping is cleared and reported as closed.
        assertEquals(INVALID_TASK_ID, ChromeMultiInstancePersistentStore.readTaskId(INSTANCE_ID_2));
        assertTrue(closed.stream().anyMatch(info -> info.instanceId == INSTANCE_ID_2));
    }

    @Test
    public void testGetRecentlyClosedInstances_sortsByClosureTimeDescending() {
        // Create three inactive regular instances alongside the current active instance and assign
        // explicit closure times in a different order from both instance IDs and lastAccessedTime.
        MultiWindowUtils.setMaxInstancesForTesting(5);
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask56));
        mFakeTimeTestRule.advanceMillis(10);
        int id1 = allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57);
        mFakeTimeTestRule.advanceMillis(10);
        int id2 = allocInstanceIndex(PASSED_ID_INVALID, mActivityTask58);
        mFakeTimeTestRule.advanceMillis(10);
        int id3 = allocInstanceIndex(PASSED_ID_INVALID, mActivityTask59);
        removeTaskOnRecentsScreen(mActivityTask57);
        removeTaskOnRecentsScreen(mActivityTask58);
        removeTaskOnRecentsScreen(mActivityTask59);

        long baseClosureTime = ChromeMultiInstancePersistentStore.readLastAccessedTime(id3);
        long closureTime1 = baseClosureTime + 300L;
        long closureTime2 = baseClosureTime + 500L;
        long closureTime3 = baseClosureTime + 100L;
        ChromeMultiInstancePersistentStore.writeClosureTime(id1, closureTime1);
        ChromeMultiInstancePersistentStore.writeClosureTime(id2, closureTime2);
        ChromeMultiInstancePersistentStore.writeClosureTime(id3, closureTime3);

        // Verify that getRecentlyClosedInstances() sorts entries by closureTime descending.
        List<InstanceInfo> closedInstances = mMultiInstanceManager.getRecentlyClosedInstances();
        assertEquals(
                List.of(id2, id1, id3),
                closedInstances.stream().map(info -> info.instanceId).collect(Collectors.toList()));
        assertEquals(closureTime2, closedInstances.get(0).closureTime);
        assertEquals(closureTime1, closedInstances.get(1).closureTime);
        assertEquals(closureTime3, closedInstances.get(2).closureTime);
    }

    @Test
    public void testGetRecentlyClosedInstances_fallsBackToLastAccessedTimeWhenClosureTimeZero() {
        // Create three inactive regular instances where only id1 has a persisted closureTime while
        // id2 and id3 have closureTime == 0 and rely on lastAccessedTime fallback.
        MultiWindowUtils.setMaxInstancesForTesting(5);
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask56));
        mFakeTimeTestRule.advanceMillis(100);
        int id1 = allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57);
        long lastAccessed1 = ChromeMultiInstancePersistentStore.readLastAccessedTime(id1);
        mFakeTimeTestRule.advanceMillis(100);
        int id2 = allocInstanceIndex(PASSED_ID_INVALID, mActivityTask58);
        long lastAccessed2 = ChromeMultiInstancePersistentStore.readLastAccessedTime(id2);
        mFakeTimeTestRule.advanceMillis(100);
        int id3 = allocInstanceIndex(PASSED_ID_INVALID, mActivityTask59);
        long lastAccessed3 = ChromeMultiInstancePersistentStore.readLastAccessedTime(id3);
        removeTaskOnRecentsScreen(mActivityTask57);
        removeTaskOnRecentsScreen(mActivityTask58);
        removeTaskOnRecentsScreen(mActivityTask59);

        long explicitClosureTime1 = lastAccessed1 + 150L;
        ChromeMultiInstancePersistentStore.writeClosureTime(id1, explicitClosureTime1);

        // Verify that non-deleted getInstanceInfo() still exposes raw zero closureTime values.
        List<InstanceInfo> rawInactive =
                mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.INACTIVE);
        assertTrue(
                rawInactive.stream()
                        .anyMatch(info -> info.instanceId == id2 && info.closureTime == 0));

        // Verify that getRecentlyClosedInstances() resolves closureTime from lastAccessedTime when
        // persisted closureTime is 0 and sorts by the resolved closureTime descending.
        List<InstanceInfo> closedInstances = mMultiInstanceManager.getRecentlyClosedInstances();
        assertEquals(
                List.of(id3, id1, id2),
                closedInstances.stream().map(info -> info.instanceId).collect(Collectors.toList()));
        assertEquals(lastAccessed3, closedInstances.get(0).closureTime);
        assertEquals(explicitClosureTime1, closedInstances.get(1).closureTime);
        assertEquals(lastAccessed2, closedInstances.get(2).closureTime);
    }

    @Test
    public void testGetRecentlyClosedInstances_skipsInstancesWithZeroClosureAndLastAccessedTimes() {
        // Persist one valid inactive instance (lastAccessedTime > 0, closureTime == 0) and one
        // restorable entry whose closureTime and lastAccessedTime are both 0 during early startup
        // (before TabModelOrchestrator initialization defers expired-instance deletion).
        int validId = allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57);
        removeTaskOnRecentsScreen(mActivityTask57);

        int zeroTimestampsId = INSTANCE_ID_2;
        putZeroTimestampInstance(zeroTimestampsId, URL2.getSpec());
        assertEquals(0, ChromeMultiInstancePersistentStore.readLastAccessedTime(zeroTimestampsId));
        assertEquals(0, ChromeMultiInstancePersistentStore.readClosureTime(zeroTimestampsId));

        SettableMonotonicObservableSupplier<TabModelOrchestrator> uninitializedOrchestrator =
                ObservableSuppliers.createMonotonic();
        var earlyStartupManager =
                new TestMultiInstanceManagerApi31(
                        mCurrentActivity,
                        uninitializedOrchestrator,
                        mMultiWindowModeStateDispatcher,
                        mActivityLifecycleDispatcher,
                        mModalDialogManagerSupplier,
                        mMenuOrKeyboardActionController,
                        mDesktopWindowStateManagerSupplier);

        // Verify that the zero-timestamp entry remains persisted yet is excluded from the returned
        // recently closed instances list.
        List<InstanceInfo> closedInstances = earlyStartupManager.getRecentlyClosedInstances();
        assertTrue(
                ChromeMultiInstancePersistentStore.readAllInstanceIds().contains(zeroTimestampsId));
        assertEquals(1, closedInstances.size());
        assertEquals(validId, closedInstances.get(0).instanceId);
        assertTrue(closedInstances.get(0).closureTime > 0);
    }

    @Test
    public void
            testGetRecentlyClosedInstances_equalClosureTime_sortsByLastAccessedTimeDescending() {
        // Create three inactive regular instances with ascending lastAccessedTime values and a
        // shared batch closureTime.
        MultiWindowUtils.setMaxInstancesForTesting(5);
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask56));
        mFakeTimeTestRule.advanceMillis(50);
        int id1 = allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57);
        mFakeTimeTestRule.advanceMillis(50);
        int id2 = allocInstanceIndex(PASSED_ID_INVALID, mActivityTask58);
        mFakeTimeTestRule.advanceMillis(50);
        int id3 = allocInstanceIndex(PASSED_ID_INVALID, mActivityTask59);
        removeTaskOnRecentsScreen(mActivityTask57);
        removeTaskOnRecentsScreen(mActivityTask58);
        removeTaskOnRecentsScreen(mActivityTask59);

        long sharedClosureTime =
                ChromeMultiInstancePersistentStore.readLastAccessedTime(id3) + 500L;
        ChromeMultiInstancePersistentStore.writeClosureTime(id1, sharedClosureTime);
        ChromeMultiInstancePersistentStore.writeClosureTime(id2, sharedClosureTime);
        ChromeMultiInstancePersistentStore.writeClosureTime(id3, sharedClosureTime);

        // Verify that equal closureTime ties are broken by lastAccessedTime descending.
        List<InstanceInfo> closedInstances = mMultiInstanceManager.getRecentlyClosedInstances();
        assertEquals(
                List.of(id3, id2, id1),
                closedInstances.stream().map(info -> info.instanceId).collect(Collectors.toList()));
    }

    @Test
    public void testCloseWindows_OnInstancesClosedInvoked() {
        // Setup 3 instances.
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask56));
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57));
        assertEquals(2, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask58));

        // Verify there are 3 active instances initially.
        assertEquals(3, mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ACTIVE).size());

        // Trigger a soft closure for instance ID 1.
        mActivityTask57.finish();
        long initialTime = ChromeMultiInstancePersistentStore.readClosureTime(/* instanceId= */ 1);
        mFakeTimeTestRule.advanceMillis(100);
        mMultiInstanceManager.closeWindows(
                Collections.singletonList(1), CloseWindowAppSource.WINDOW_MANAGER);

        // Verify that the instance marked for deletion is not considered usable.
        assertEquals(2, mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY).size());

        // Verify that closure time is updated.
        assertTrue(
                ChromeMultiInstancePersistentStore.readClosureTime(/* instanceId= */ 1)
                        > initialTime);

        // Verify #onInstancesClosed is invoked.
        verify(mRecentlyClosedTracker)
                .onInstancesClosed(mInstanceInfoListCaptor.capture(), eq(false));

        // Verify the captured InstanceInfo.
        List<InstanceInfo> closedInstanceInfo = mInstanceInfoListCaptor.getValue();
        assertEquals("There should be exactly 1 InstanceInfo.", 1, closedInstanceInfo.size());
        assertEquals("Instance ID should be 1.", 1, closedInstanceInfo.get(0).instanceId);

        // Verify the instance is correctly marked for deletion.
        assertTrue(ChromeMultiInstancePersistentStore.readMarkedForDeletion(/* instanceId= */ 1));
        assertFalse(ChromeMultiInstancePersistentStore.readMarkedForDeletion(/* instanceId= */ 0));
        assertFalse(ChromeMultiInstancePersistentStore.readMarkedForDeletion(/* instanceId= */ 2));

        // Subsequent restoration should update `markedForDeletion` instance state.
        mMultiInstanceManager.openWindow(1, NewWindowAppSource.WINDOW_MANAGER);
        List<InstanceInfo> instanceInfoList =
                mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY);
        assertEquals(3, instanceInfoList.size());
        assertFalse(ChromeMultiInstancePersistentStore.readMarkedForDeletion(/* instanceId= */ 1));
    }

    @Test
    public void testCloseWindows_OnInstancesClosedInvoked_MixedIncognitoAndRegularWindows() {
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask56));
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57));
        assertEquals(2, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask58));
        ChromeMultiInstancePersistentStore.writeTabCount(
                2, /* normalTabCount= */ 0, /* incognitoTabCount= */ 1);

        assertEquals(3, mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY).size());

        // Close one regular and one incognito window.
        mMultiInstanceManager.closeWindows(
                Arrays.asList(1, 2), CloseWindowAppSource.WINDOW_MANAGER);

        // Verify that #onInstancesClosed is invoked only for regular window.
        verify(mRecentlyClosedTracker)
                .onInstancesClosed(
                        argThat(list -> list.size() == 1 && list.get(0).instanceId == 1),
                        eq(false));
        verify(mRecentlyClosedTracker, never()).onInstancesClosed(any(), eq(true));
    }

    @Test
    public void testCloseWindows_OnInstancesClosedNotInvoked_WindowContainsOnlyOneNtp() {
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask56));
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57));
        ChromeMultiInstancePersistentStore.writeTabCount(
                1, /* normalTabCount= */ 1, /* incognitoTabCount= */ 0);
        ChromeMultiInstancePersistentStore.writeActiveTabUrl(1, "chrome-native://newtab/");

        assertEquals(2, mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY).size());

        // Close the window that contains only 1 NTP.
        mMultiInstanceManager.closeWindows(
                Collections.singletonList(1), CloseWindowAppSource.WINDOW_MANAGER);

        // Verify that #onInstanceClosed is never invoked.
        verify(mRecentlyClosedTracker, never()).onInstancesClosed(any(), anyBoolean());

        // Verify the window that contains only 1 NTP is permanently closed.
        assertEquals(1, mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY).size());
    }

    @Test
    public void
            testCloseWindows_OnInstancesClosedInvoked_EqualClosureTimeBatchSortsByLastAccessedTimeAndSkipsZeroTimestamps() {
        // Initialize three active regular windows with ascending lastAccessedTime values plus a
        // restorable entry whose closureTime and lastAccessedTime are both 0.
        MultiWindowUtils.setMaxInstancesForTesting(5);
        int id0 = allocInstanceIndex(PASSED_ID_INVALID, mCurrentActivity);
        mMultiInstanceManager.initialize(id0, TASK_ID_56, SupportedProfileType.MIXED);
        mFakeTimeTestRule.advanceMillis(50);
        int id1 = allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57);
        mFakeTimeTestRule.advanceMillis(50);
        int id2 = allocInstanceIndex(PASSED_ID_INVALID, mActivityTask58);

        int zeroTimestampsId = 3;
        putZeroTimestampInstance(zeroTimestampsId, URL3.getSpec());
        assertEquals(2, ChromeMultiInstancePersistentStore.readNormalTabCount(zeroTimestampsId));
        assertEquals(0, ChromeMultiInstancePersistentStore.readLastAccessedTime(zeroTimestampsId));
        assertEquals(0, ChromeMultiInstancePersistentStore.readClosureTime(zeroTimestampsId));

        // Soft-close all four windows in ascending ID order at a single shared timestamp.
        mFakeTimeTestRule.advanceMillis(100);
        mMultiInstanceManager.closeWindows(
                List.of(id0, id1, id2, zeroTimestampsId), CloseWindowAppSource.WINDOW_MANAGER);

        // Verify that #onInstancesClosed skips the zero-timestamp entry and orders the remaining
        // batch by lastAccessedTime descending when closureTime values are equal.
        verify(mRecentlyClosedTracker)
                .onInstancesClosed(mInstanceInfoListCaptor.capture(), eq(false));
        List<InstanceInfo> notified = mInstanceInfoListCaptor.getValue();
        assertEquals(
                List.of(id2, id1, id0),
                notified.stream().map(info -> info.instanceId).collect(Collectors.toList()));
        long expectedClosureTime = ChromeMultiInstancePersistentStore.readClosureTime(id2);
        assertTrue(expectedClosureTime > 0);
        for (InstanceInfo info : notified) {
            assertEquals(expectedClosureTime, info.closureTime);
        }
    }

    @Test
    public void
            testCloseWindows_OnInstancesClosedInvoked_DistinctClosureTimesSortedDescendingAndPermanentClosureHandled() {
        // Initialize regular windows with ascending lastAccessedTime (id0 < id1 < id2), and
        // advance fake time as each non-current window finishes so closureTime order is
        // id1 < id2 < id0 (since current window id0 closes last).
        MultiWindowUtils.setMaxInstancesForTesting(5);
        int id0 = allocInstanceIndex(PASSED_ID_INVALID, mCurrentActivity);
        mMultiInstanceManager.initialize(id0, TASK_ID_56, SupportedProfileType.MIXED);
        mFakeTimeTestRule.advanceMillis(50);
        int id1 = allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57);
        mFakeTimeTestRule.advanceMillis(50);
        int id2 = allocInstanceIndex(PASSED_ID_INVALID, mActivityTask58);
        mFakeTimeTestRule.advanceMillis(50);
        int id3 = allocInstanceIndex(PASSED_ID_INVALID, mActivityTask59);

        List<Activity> timeAdvancingSink = spy(new ArrayList<>());
        doAnswer(
                        invocation -> {
                            mFakeTimeTestRule.advanceMillis(10);
                            return invocation.callRealMethod();
                        })
                .when(timeAdvancingSink)
                .add(any());
        mActivityTask57.mFinishedActivitiesSink = timeAdvancingSink;
        mActivityTask58.mFinishedActivitiesSink = timeAdvancingSink;

        mFakeTimeTestRule.advanceMillis(100);
        mMultiInstanceManager.closeWindows(
                List.of(id0, id1, id2), CloseWindowAppSource.WINDOW_MANAGER);

        // Verify that #onInstancesClosed sorts by closureTime descending rather than input order
        // or lastAccessedTime alone.
        verify(mRecentlyClosedTracker)
                .onInstancesClosed(mInstanceInfoListCaptor.capture(), eq(false));
        List<InstanceInfo> notified = mInstanceInfoListCaptor.getValue();
        assertEquals(
                List.of(id0, id2, id1),
                notified.stream().map(info -> info.instanceId).collect(Collectors.toList()));
        assertTrue(notified.get(0).closureTime > notified.get(1).closureTime);
        assertTrue(notified.get(1).closureTime > notified.get(2).closureTime);

        // Permanently closing id3 removes its persisted state without emitting a non-permanent
        // closure notification.
        reset(mRecentlyClosedTracker);
        mMultiInstanceManager.closeWindows(List.of(id3), CloseWindowAppSource.OTHER);
        assertFalse(ChromeMultiInstancePersistentStore.readAllInstanceIds().contains(id3));
        verify(mRecentlyClosedTracker, never()).onInstancesClosed(any(), eq(false));
    }

    @Test
    public void testCloseWindows_KeyboardShortcut_Desktop() {
        DeviceInfo.setIsDesktopForTesting(true);
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask56));
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57));

        // Soft closing an instance via keyboard shortcut on a desktop device does not permanently
        // delete persisted state for the entry and marks the instance for deletion.
        mMultiInstanceManager.closeWindows(
                Collections.singletonList(1), CloseWindowAppSource.KEYBOARD_SHORTCUT);
        List<InstanceInfo> instanceInfoList =
                mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY);
        assertEquals(1, instanceInfoList.size());
        assertTrue(ChromeMultiInstancePersistentStore.readMarkedForDeletion(1));
        assertFalse(ChromeMultiInstancePersistentStore.readMarkedForDeletion(0));
    }

    @Test
    public void testCloseWindows_KeyboardShortcut_NonDesktop() {
        DeviceInfo.setIsDesktopForTesting(false);
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask56));
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57));

        // Soft closing an instance via keyboard shortcut on a non-desktop device does not
        // permanently delete persisted state for the entry and does not mark the instance for
        // deletion.
        mMultiInstanceManager.closeWindows(
                Collections.singletonList(1), CloseWindowAppSource.KEYBOARD_SHORTCUT);
        List<InstanceInfo> instanceInfoList =
                mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY);
        assertEquals(2, instanceInfoList.size());
        assertFalse(ChromeMultiInstancePersistentStore.readMarkedForDeletion(1));
        assertFalse(ChromeMultiInstancePersistentStore.readMarkedForDeletion(0));
    }

    @Test
    public void testCloseWindows_Menu_Desktop() {
        DeviceInfo.setIsDesktopForTesting(true);
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask56));
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57));

        // Soft closing an instance via menu option on a desktop device does not permanently delete
        // persisted state for the entry and marks the instance for deletion.
        mMultiInstanceManager.closeWindows(Collections.singletonList(1), CloseWindowAppSource.MENU);
        List<InstanceInfo> instanceInfoList =
                mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY);
        assertEquals(1, instanceInfoList.size());
        assertTrue(ChromeMultiInstancePersistentStore.readMarkedForDeletion(1));
        assertFalse(ChromeMultiInstancePersistentStore.readMarkedForDeletion(0));
    }

    @Test
    public void testCloseAllWindows_markedForDeletion() {
        MultiWindowUtils.setMaxInstancesForTesting(5);

        // Setup 3 instances.
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mCurrentActivity));
        mMultiInstanceManager.initialize(
                /* instanceId= */ 0, /* taskId= */ TASK_ID_56, SupportedProfileType.MIXED);
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57));
        assertEquals(2, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask58));

        // Setup AppTask's for all three activities.
        setupActivityManagerAppTasks(mCurrentActivity, mActivityTask57, mActivityTask58);

        // Verify that there are 3 active instances initially.
        assertEquals(3, mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ACTIVE).size());

        // Simulate closure of all windows from the window manager.
        mMultiInstanceManager.closeWindows(List.of(0, 1, 2), CloseWindowAppSource.WINDOW_MANAGER);
        destroyActivity(mCurrentActivity);
        destroyActivity(mActivityTask57);
        destroyActivity(mActivityTask58);

        // Verify that all three activities are finished in order, with mCurrentActivity last.
        assertEquals(
                List.of(mActivityTask57, mActivityTask58, mCurrentActivity), mFinishedActivities);
        assertTrue(mActivityTask57.isFinishing());
        assertTrue(mActivityTask58.isFinishing());
        assertTrue(mCurrentActivity.isFinishing());

        // Verify that we have persisted state for all 3 instances, that are now marked for
        // deletion and considered unusable.
        List<InstanceInfo> instances =
                mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY);
        assertEquals(0, instances.size());
        assertTrue(ChromeMultiInstancePersistentStore.readMarkedForDeletion(/* instanceId= */ 0));
        assertTrue(ChromeMultiInstancePersistentStore.readMarkedForDeletion(/* instanceId= */ 1));
        assertTrue(ChromeMultiInstancePersistentStore.readMarkedForDeletion(/* instanceId= */ 2));

        // Verify that subsequent id allocation uses a new id, not a persisted one marked for
        // deletion.
        var multiInstanceManager = createTestMultiInstanceManager(mActivityTask59);
        var allocatedIdInfo =
                multiInstanceManager.allocInstanceId(
                        /* windowId= */ -1,
                        TASK_ID_59,
                        /* preferNew= */ false,
                        /* isIncognitoIntent= */ false);
        assertEquals(3, allocatedIdInfo.instanceId);
    }

    @Test
    public void testCloseAllWindows_activityNotAliveInLiveTask() {
        MultiWindowUtils.setMaxInstancesForTesting(5);

        // Setup 3 instances.
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mCurrentActivity));
        mMultiInstanceManager.initialize(
                /* instanceId= */ 0, /* taskId= */ TASK_ID_56, SupportedProfileType.MIXED);
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57));
        assertEquals(2, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask58));

        // Setup AppTask's for all three activities.
        List<AppTask> appTasks =
                setupActivityManagerAppTasks(mCurrentActivity, mActivityTask57, mActivityTask58);

        // Verify that there are 3 active instances initially.
        assertEquals(3, mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ACTIVE).size());

        // Simulate destruction of activities prior to closing windows, so that AppTask fallback is
        // used. mCurrentActivity cannot be destroyed before calling closeWindows since
        // mMultiInstanceManager is attached to it, but we destroy the other two activities.
        destroyActivity(mActivityTask57);
        destroyActivity(mActivityTask58);

        // Simulate closure of all windows from the window manager.
        mMultiInstanceManager.closeWindows(List.of(0, 1, 2), CloseWindowAppSource.WINDOW_MANAGER);
        destroyActivity(mCurrentActivity);

        // Verify that the current activity is finished via activity reference while the others are
        // finished via AppTask.
        InOrder inOrderVerifier = inOrder(appTasks.get(1), appTasks.get(2));
        inOrderVerifier.verify(appTasks.get(1)).finishAndRemoveTask();
        inOrderVerifier.verify(appTasks.get(2)).finishAndRemoveTask();
        verify(appTasks.get(0), never()).finishAndRemoveTask();
        assertTrue(mCurrentActivity.isFinishing());
        // Unloaded tasks finished via AppTask are recorded as closed while lingering in Recents.
        assertTrue(isTabbedTaskClosed(TASK_ID_57));
        assertTrue(isTabbedTaskClosed(TASK_ID_58));
    }

    @Test
    public void testCloseWindows_lastActiveWindowClosed_setsSessionStartupPolicy() {
        DeviceInfo.setIsDesktopForTesting(true);
        // Allocate instance 0.
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityPool[0]));

        // Close instance 0 (the only active instance).
        mMultiInstanceManager.closeWindows(
                Collections.singletonList(0), CloseWindowAppSource.NO_TABS_IN_WINDOW);

        assertEquals(
                SessionStartupPolicy.CREATE_NEW,
                ChromeMultiInstancePersistentStore.readSessionStartupPolicy());
    }

    @Test
    public void
            testCloseWindows_lastActiveWindowClosed_withInactiveInstancesInList_setsSessionStartupPolicy() {
        DeviceInfo.setIsDesktopForTesting(true);
        // Allocate instance 0 (active) and instance 1.
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityPool[0]));
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityPool[1]));

        // Simulate closing instance 1 from recents (instance 1 is now inactive).
        removeTaskOnRecentsScreen(mActivityPool[1]);

        // Close list containing active instance 0 and inactive instance 1.
        mMultiInstanceManager.closeWindows(
                Arrays.asList(0, 1), CloseWindowAppSource.NO_TABS_IN_WINDOW);

        assertEquals(
                SessionStartupPolicy.CREATE_NEW,
                ChromeMultiInstancePersistentStore.readSessionStartupPolicy());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ALLOC_INSTANCE_ID_INCREASED_DEFAULT_RANGE)
    public void testAllocInstanceId_maxInstanceLimitWindowCountMarkedForDeletion() {
        MultiWindowUtils.setMaxInstancesForTesting(3);

        // Setup 3 instances.
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mCurrentActivity));
        mMultiInstanceManager.initialize(
                /* instanceId= */ 0, /* taskId= */ TASK_ID_56, SupportedProfileType.MIXED);
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57));
        assertEquals(2, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask58));

        // Simulate closure of all windows from the window manager.
        mMultiInstanceManager.closeWindows(List.of(0, 1, 2), CloseWindowAppSource.WINDOW_MANAGER);
        destroyActivity(mCurrentActivity);
        destroyActivity(mActivityTask57);
        destroyActivity(mActivityTask58);

        // Verify that they are marked for deletion.
        assertTrue(ChromeMultiInstancePersistentStore.readMarkedForDeletion(/* instanceId= */ 0));
        assertTrue(ChromeMultiInstancePersistentStore.readMarkedForDeletion(/* instanceId= */ 1));
        assertTrue(ChromeMultiInstancePersistentStore.readMarkedForDeletion(/* instanceId= */ 2));

        // Allocating a new instance should now loop past the limit and allocate a new ID (3).
        var multiInstanceManager = createTestMultiInstanceManager(mActivityTask59);
        var allocatedIdInfo =
                multiInstanceManager.allocInstanceId(
                        /* windowId= */ -1,
                        TASK_ID_59,
                        /* preferNew= */ false,
                        /* isIncognitoIntent= */ false);
        assertEquals(3, allocatedIdInfo.instanceId);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testGetInstanceInfo_filters() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);

        // Instance 0: Active, Regular
        assertEquals(0, allocInstanceIndex(0, mTabbedActivityPool[0]));
        ChromeMultiInstancePersistentStore.writeProfileType(0, SupportedProfileType.REGULAR);

        // Instance 1: Active, Incognito
        assertEquals(1, allocInstanceIndex(1, mTabbedActivityPool[1]));
        ChromeMultiInstancePersistentStore.writeProfileType(1, SupportedProfileType.OFF_THE_RECORD);

        // Instance 2: Inactive, Regular
        assertEquals(2, allocInstanceIndex(2, mTabbedActivityPool[2]));
        ChromeMultiInstancePersistentStore.writeProfileType(2, SupportedProfileType.REGULAR);
        removeTaskOnRecentsScreen(mTabbedActivityPool[2]);

        // Instance 3: Inactive, Incognito
        assertEquals(3, allocInstanceIndex(3, mTabbedActivityPool[3]));
        ChromeMultiInstancePersistentStore.writeProfileType(3, SupportedProfileType.OFF_THE_RECORD);
        removeTaskOnRecentsScreen(mTabbedActivityPool[3]);

        // Test PersistedInstanceType.ANY
        List<InstanceInfo> allInstances =
                mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY);
        assertEquals("ANY should return 4 instances", 4, allInstances.size());
        Set<Integer> allIds =
                allInstances.stream().map(i -> i.instanceId).collect(Collectors.toSet());
        assertTrue(allIds.containsAll(Arrays.asList(0, 1, 2, 3)));

        // Test PersistedInstanceType.ACTIVE
        List<InstanceInfo> activeInstances =
                mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ACTIVE);
        assertEquals("ACTIVE should return 2 instances", 2, activeInstances.size());
        Set<Integer> activeIds =
                activeInstances.stream().map(i -> i.instanceId).collect(Collectors.toSet());
        assertTrue(activeIds.containsAll(Arrays.asList(0, 1)));

        // Test PersistedInstanceType.INACTIVE
        List<InstanceInfo> inactiveInstances =
                mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.INACTIVE);
        assertEquals("INACTIVE should return 2 instances", 2, inactiveInstances.size());
        Set<Integer> inactiveIds =
                inactiveInstances.stream().map(i -> i.instanceId).collect(Collectors.toSet());
        assertTrue(inactiveIds.containsAll(Arrays.asList(2, 3)));

        // Test PersistedInstanceType.OFF_THE_RECORD
        List<InstanceInfo> otrInstances =
                mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.OFF_THE_RECORD);
        assertEquals("OFF_THE_RECORD should return 2 instances", 2, otrInstances.size());
        Set<Integer> otrIds =
                otrInstances.stream().map(i -> i.instanceId).collect(Collectors.toSet());
        assertTrue(otrIds.containsAll(Arrays.asList(1, 3)));

        // Test PersistedInstanceType.REGULAR
        List<InstanceInfo> regularInstances =
                mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.REGULAR);
        assertEquals("REGULAR should return 2 instances", 2, regularInstances.size());
        Set<Integer> regularIds =
                regularInstances.stream().map(i -> i.instanceId).collect(Collectors.toSet());
        assertTrue(regularIds.containsAll(Arrays.asList(0, 2)));

        // Test combined filter: ACTIVE and OFF_THE_RECORD
        List<InstanceInfo> activeOtrInstances =
                mMultiInstanceManager.getInstanceInfo(
                        PersistedInstanceType.ACTIVE | PersistedInstanceType.OFF_THE_RECORD);
        assertEquals(
                "ACTIVE | OFF_THE_RECORD should return 1 instance", 1, activeOtrInstances.size());
        assertEquals(1, activeOtrInstances.get(0).instanceId);

        // Test combined filter: ACTIVE and REGULAR
        List<InstanceInfo> activeRegularInstances =
                mMultiInstanceManager.getInstanceInfo(
                        PersistedInstanceType.ACTIVE | PersistedInstanceType.REGULAR);
        assertEquals("ACTIVE | REGULAR should return 1 instance", 1, activeRegularInstances.size());
        assertEquals(0, activeRegularInstances.get(0).instanceId);

        // Test combined filter: INACTIVE and REGULAR
        List<InstanceInfo> inactiveRegularInstances =
                mMultiInstanceManager.getInstanceInfo(
                        PersistedInstanceType.INACTIVE | PersistedInstanceType.REGULAR);
        assertEquals(
                "INACTIVE | REGULAR should return 1 instance", 1, inactiveRegularInstances.size());
        assertEquals(2, inactiveRegularInstances.get(0).instanceId);
    }

    @Test
    public void testGetInstanceInfo_closesInactiveInstancesExceedingLimit() {
        // Setup 30 inactive instances with distinct lastAccessedTimes.
        // MAX_INACTIVE_INSTANCE_COUNT is 25.
        // Use instance IDs from 100 to 129 to avoid conflict with existing test setup IDs.
        for (int i = 0; i < 30; i++) {
            int instanceId = i + 100;
            MultiWindowTestUtils.createInstance(
                    instanceId, "https://url" + instanceId + ".com", 1, INVALID_TASK_ID);
            // Advance time to ensure each instance has a different lastAccessedTime.
            mFakeTimeTestRule.advanceMillis(1);
        }

        // Trigger cleanup by calling getInstanceInfo.
        mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY);

        // Verify closeWindows was called with the inactive instances exceeding the limit.
        verify(mMultiInstanceManager)
                .closeWindows(
                        mIntegerListCaptor.capture(),
                        eq(CloseWindowAppSource.RECENTLY_CLOSED_LIMIT_EXCEEDED));

        List<Integer> closedInstances = mIntegerListCaptor.getValue();
        // Since we have 30 inactive instances and the limit is 25, 5 should be closed.
        assertEquals("Should have closed 5 instances", 5, closedInstances.size());

        // The first 5 instances (100-104) are the oldest and should have been closed.
        for (int i = 0; i < 5; i++) {
            assertTrue(
                    "Instance " + (i + 100) + " should be among closed instances.",
                    closedInstances.contains(i + 100));
        }
    }

    @Test
    public void
            testGetInstanceInfo_closesInactiveInstancesExceedingLimit_equalClosureTimeTieBreak() {
        // Create 30 inactive instances in ascending lastAccessedTime order (100 is oldest, 129 is
        // most recent), then assign the exact same batch closureTime to all 30 instances.
        for (int i = 0; i < 30; i++) {
            int instanceId = i + 100;
            MultiWindowTestUtils.createInstance(
                    instanceId,
                    "https://url" + instanceId + ".com",
                    /* tabCount= */ 1,
                    INVALID_TASK_ID);
            mFakeTimeTestRule.advanceMillis(1);
        }
        long sharedClosureTime =
                ChromeMultiInstancePersistentStore.readLastAccessedTime(/* instanceId= */ 129)
                        + 1000L;
        for (int i = 0; i < 30; i++) {
            ChromeMultiInstancePersistentStore.writeClosureTime(i + 100, sharedClosureTime);
        }

        // Trigger inactive instance limit cleanup via getInstanceInfo().
        mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY);

        // Verify that equal-closureTime ties are broken by lastAccessedTime DESC so the 5 least
        // recently accessed instances (100-104) are closed rather than the newest ones (125-129).
        verify(mMultiInstanceManager)
                .closeWindows(
                        mIntegerListCaptor.capture(),
                        eq(CloseWindowAppSource.RECENTLY_CLOSED_LIMIT_EXCEEDED));
        assertEquals(List.of(104, 103, 102, 101, 100), mIntegerListCaptor.getValue());
    }

    @Test
    public void testCurrentInstanceId() {
        // Ensure the single instance at non-zero position is handled okay.
        int expected = 2;
        assertEquals(expected, allocInstanceIndex(expected, mActivityTask56));
        mMultiInstanceManager.initialize(expected, TASK_ID_56, SupportedProfileType.MIXED);
        int id = mMultiInstanceManager.getCurrentInstanceId();
        assertEquals("Current instanceId is not as expected", expected, id);
    }

    @Test
    public void testSelectedTabUpdatesInstanceInfo() {
        mTabModelOrchestratorSupplier.set(mTabModelOrchestrator);
        when(mTabModelOrchestrator.getTabModelSelector()).thenReturn(mTabModelSelector);
        when(mTabModelSelector.getModels()).thenReturn(Collections.emptyList());
        when(mTabModelSelector.getModel(false)).thenReturn(mNormalTabModel);
        when(mTabModelSelector.getModel(true)).thenReturn(mIncognitoTabModel);
        when(mNormalTabModel.index()).thenReturn(0);

        when(mTab1.isIncognito()).thenReturn(false);
        when(mTab1.getOriginalUrl()).thenReturn(URL1);
        when(mTab1.getTitle()).thenReturn(TITLE1);
        when(mTab2.isIncognito()).thenReturn(false);
        when(mTab2.getOriginalUrl()).thenReturn(URL2);
        when(mTab2.getTitle()).thenReturn(TITLE2);
        when(mTab3.isIncognito()).thenReturn(true);
        when(mTab3.getOriginalUrl()).thenReturn(URL3);
        when(mTab3.getTitle()).thenReturn(TITLE3);

        ApplicationStatus.onStateChangeForTesting(mCurrentActivity, ActivityState.CREATED);
        MultiInstanceManagerApi31 multiInstanceManager =
                new MultiInstanceManagerApi31(
                        mCurrentActivity,
                        mTabModelOrchestratorSupplier,
                        mMultiWindowModeStateDispatcher,
                        mActivityLifecycleDispatcher,
                        mModalDialogManagerSupplier,
                        mMenuOrKeyboardActionController,
                        mDesktopWindowStateManagerSupplier);
        multiInstanceManager.initialize(INSTANCE_ID_1, TASK_ID_57, SupportedProfileType.MIXED);
        TabModelObserver tabModelObserver = multiInstanceManager.getTabModelObserverForTesting();

        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);

        final String customTitle = "My Custom Title";
        ChromeMultiInstancePersistentStore.writeCustomTitle(INSTANCE_ID_1, customTitle);

        triggerSelectTab(tabModelObserver, mTab1);
        assertFalse(
                "Normal tab should be selected",
                ChromeMultiInstancePersistentStore.readIncognitoSelected(INSTANCE_ID_1));
        assertEquals(
                "Title should be from the active normal tab",
                TITLE1,
                ChromeMultiInstancePersistentStore.readActiveTabTitle(INSTANCE_ID_1));
        assertEquals(
                "URL should be from the active normal tab",
                URL1.getSpec(),
                ChromeMultiInstancePersistentStore.readActiveTabUrl(INSTANCE_ID_1));

        // Update url/title as a new normal tab is selected.
        triggerSelectTab(tabModelObserver, mTab2);
        assertFalse(
                "Normal tab should be selected",
                ChromeMultiInstancePersistentStore.readIncognitoSelected(INSTANCE_ID_1));
        assertEquals(
                "Title should be from the active normal tab",
                TITLE2,
                ChromeMultiInstancePersistentStore.readActiveTabTitle(INSTANCE_ID_1));
        assertEquals(
                "URL should be from the active normal tab",
                URL2.getSpec(),
                ChromeMultiInstancePersistentStore.readActiveTabUrl(INSTANCE_ID_1));

        // Incognito tab doesn't affect url/title when selected.
        triggerSelectTab(tabModelObserver, mTab3);
        assertTrue(
                "Incognito tab should be selected",
                ChromeMultiInstancePersistentStore.readIncognitoSelected(INSTANCE_ID_1));
        assertEquals(
                "Title should be from the active normal tab",
                TITLE2,
                ChromeMultiInstancePersistentStore.readActiveTabTitle(INSTANCE_ID_1));
        assertEquals(
                "URL should be from the active normal tab",
                URL2.getSpec(),
                ChromeMultiInstancePersistentStore.readActiveTabUrl(INSTANCE_ID_1));

        // Nulled-tab doesn't affect url/title either.
        triggerSelectTab(tabModelObserver, null);
        assertTrue(
                "Incognito tab should be selected",
                ChromeMultiInstancePersistentStore.readIncognitoSelected(INSTANCE_ID_1));
        assertEquals(
                "Null tab should not affect the title",
                TITLE2,
                ChromeMultiInstancePersistentStore.readActiveTabTitle(INSTANCE_ID_1));
        assertEquals(
                "Null tab should not affect the URL",
                URL2.getSpec(),
                ChromeMultiInstancePersistentStore.readActiveTabUrl(INSTANCE_ID_1));
        assertEquals(
                "Custom title should not change when tab changes.",
                customTitle,
                ChromeMultiInstancePersistentStore.readCustomTitle(INSTANCE_ID_1));
    }

    @Test
    public void testRenameInstanceUpdatesCustomTitle() {
        final String newTitle = "My Renamed Window";
        final int instanceId = 2;
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(instanceId);
        mMultiInstanceManager.renameInstance(instanceId, newTitle);

        assertEquals(
                "Custom title should be updated in SharedPreferences.",
                newTitle,
                ChromeMultiInstancePersistentStore.readCustomTitle(instanceId));
    }

    @Test
    public void testTabEventsUpdatesTabCounts() {
        mTabModelOrchestratorSupplier.set(mTabModelOrchestrator);
        when(mTabModelOrchestrator.getTabModelSelector()).thenReturn(mTabModelSelector);
        when(mTabModelSelector.getModels()).thenReturn(Collections.emptyList());
        when(mTabModelSelector.getModel(false)).thenReturn(mNormalTabModel);
        when(mTabModelSelector.getModel(true)).thenReturn(mIncognitoTabModel);
        Answer normalTabCount = invocation -> mNormalTabCount;
        when(mNormalTabModel.getCount()).then(normalTabCount);
        Answer incognitoTabCount = invocation -> mIncognitoTabCount;
        when(mIncognitoTabModel.getCount()).then(incognitoTabCount);
        Answer normalActiveTab = invocation -> mNormalTabCount > 0 ? 0 : TabModel.INVALID_TAB_INDEX;
        when(mNormalTabModel.index()).then(normalActiveTab);

        ApplicationStatus.onStateChangeForTesting(mCurrentActivity, ActivityState.CREATED);
        MultiInstanceManagerApi31 multiInstanceManager =
                new MultiInstanceManagerApi31(
                        mCurrentActivity,
                        mTabModelOrchestratorSupplier,
                        mMultiWindowModeStateDispatcher,
                        mActivityLifecycleDispatcher,
                        mModalDialogManagerSupplier,
                        mMenuOrKeyboardActionController,
                        mDesktopWindowStateManagerSupplier);
        multiInstanceManager.initialize(INSTANCE_ID_1, TASK_ID_57, SupportedProfileType.MIXED);
        TabModelObserver tabModelObserver = multiInstanceManager.getTabModelObserverForTesting();

        when(mTab1.isIncognito()).thenReturn(false);
        when(mTab2.isIncognito()).thenReturn(false);
        when(mTab3.isIncognito()).thenReturn(true);

        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);

        final String normalTabMessage = "Normal tab count does not match";
        final String incognitoTabMessage = "Normal tab count does not match";
        triggerAddTab(tabModelObserver, mTab1); // normal tab added
        assertEquals(
                normalTabMessage,
                1,
                ChromeMultiInstancePersistentStore.readNormalTabCount(INSTANCE_ID_1));
        assertEquals(
                incognitoTabMessage,
                0,
                ChromeMultiInstancePersistentStore.readIncognitoTabCount(INSTANCE_ID_1));

        triggerAddTab(tabModelObserver, mTab2); // normal tab added
        assertEquals(
                normalTabMessage,
                2,
                ChromeMultiInstancePersistentStore.readNormalTabCount(INSTANCE_ID_1));
        assertEquals(
                incognitoTabMessage,
                0,
                ChromeMultiInstancePersistentStore.readIncognitoTabCount(INSTANCE_ID_1));

        triggerAddTab(tabModelObserver, mTab3); // incognito tab added
        assertEquals(
                normalTabMessage,
                2,
                ChromeMultiInstancePersistentStore.readNormalTabCount(INSTANCE_ID_1));
        assertEquals(
                incognitoTabMessage,
                1,
                ChromeMultiInstancePersistentStore.readIncognitoTabCount(INSTANCE_ID_1));

        triggerOnFinishingTabClosure(tabModelObserver, mTab1);
        assertEquals(
                normalTabMessage,
                1,
                ChromeMultiInstancePersistentStore.readNormalTabCount(INSTANCE_ID_1));
        assertEquals(
                incognitoTabMessage,
                1,
                ChromeMultiInstancePersistentStore.readIncognitoTabCount(INSTANCE_ID_1));

        triggerTabRemoved(tabModelObserver, mTab3);
        assertEquals(
                normalTabMessage,
                1,
                ChromeMultiInstancePersistentStore.readNormalTabCount(INSTANCE_ID_1));
        assertEquals(
                incognitoTabMessage,
                0,
                ChromeMultiInstancePersistentStore.readIncognitoTabCount(INSTANCE_ID_1));

        triggerTabRemoved(tabModelObserver, mTab2);
        assertEquals(
                normalTabMessage,
                0,
                ChromeMultiInstancePersistentStore.readNormalTabCount(INSTANCE_ID_1));
        assertEquals(
                incognitoTabMessage,
                0,
                ChromeMultiInstancePersistentStore.readIncognitoTabCount(INSTANCE_ID_1));
    }

    @Test
    public void testZeroNormalTabClearsUrlTitle() {
        mTabModelOrchestratorSupplier.set(mTabModelOrchestrator);
        when(mTabModelOrchestrator.getTabModelSelector()).thenReturn(mTabModelSelector);
        when(mTabModelSelector.getModels()).thenReturn(Collections.emptyList());
        when(mTabModelSelector.getModel(false)).thenReturn(mNormalTabModel);
        when(mTabModelSelector.getModel(true)).thenReturn(mIncognitoTabModel);
        Answer normalTabCount = invocation -> mNormalTabCount;
        when(mNormalTabModel.getCount()).then(normalTabCount);
        Answer incognitoTabCount = invocation -> mIncognitoTabCount;
        when(mIncognitoTabModel.getCount()).then(incognitoTabCount);
        Answer normalActiveTab = invocation -> mNormalTabCount > 0 ? 0 : TabModel.INVALID_TAB_INDEX;

        when(mNormalTabModel.index()).then(normalActiveTab);
        when(mTab1.isIncognito()).thenReturn(false);
        when(mTab1.getOriginalUrl()).thenReturn(URL1);
        when(mTab1.getTitle()).thenReturn(TITLE1);
        when(mTab2.isIncognito()).thenReturn(false);
        when(mTab2.getOriginalUrl()).thenReturn(URL2);
        when(mTab2.getTitle()).thenReturn(TITLE2);

        ApplicationStatus.onStateChangeForTesting(mCurrentActivity, ActivityState.CREATED);
        MultiInstanceManagerApi31 multiInstanceManager =
                new MultiInstanceManagerApi31(
                        mCurrentActivity,
                        mTabModelOrchestratorSupplier,
                        mMultiWindowModeStateDispatcher,
                        mActivityLifecycleDispatcher,
                        mModalDialogManagerSupplier,
                        mMenuOrKeyboardActionController,
                        mDesktopWindowStateManagerSupplier);
        multiInstanceManager.initialize(INSTANCE_ID_1, TASK_ID_57, SupportedProfileType.MIXED);
        TabModelObserver tabModelObserver = multiInstanceManager.getTabModelObserverForTesting();

        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);

        triggerAddTab(tabModelObserver, mTab1);
        triggerSelectTab(tabModelObserver, mTab1);
        assertEquals(
                "Title should be from the active normal tab",
                TITLE1,
                ChromeMultiInstancePersistentStore.readActiveTabTitle(INSTANCE_ID_1));
        assertEquals(
                "URL should be from the active normal tab",
                URL1.getSpec(),
                ChromeMultiInstancePersistentStore.readActiveTabUrl(INSTANCE_ID_1));

        triggerAddTab(tabModelObserver, mTab2);
        triggerSelectTab(tabModelObserver, mTab2);
        assertEquals(
                "Title should be from the active normal tab",
                TITLE2,
                ChromeMultiInstancePersistentStore.readActiveTabTitle(INSTANCE_ID_1));
        assertEquals(
                "URL should be from the active normal tab",
                URL2.getSpec(),
                ChromeMultiInstancePersistentStore.readActiveTabUrl(INSTANCE_ID_1));

        triggerOnFinishingTabClosure(tabModelObserver, mTab1);
        triggerTabRemoved(tabModelObserver, mTab2);
        assertEquals(
                "Tab count should be zero",
                0,
                ChromeMultiInstancePersistentStore.readNormalTabCount(INSTANCE_ID_1));
        assertTrue(
                "Title was not cleared",
                TextUtils.isEmpty(
                        ChromeMultiInstancePersistentStore.readActiveTabTitle(INSTANCE_ID_1)));
        assertTrue(
                "URL was not cleared",
                TextUtils.isEmpty(
                        ChromeMultiInstancePersistentStore.readActiveTabUrl(INSTANCE_ID_1)));
    }

    @Test
    public void testRemoveInstanceInfo() {
        int index = 1;
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(index);
        ChromeMultiInstancePersistentStore.writeActiveTabUrl(index, /* url= */ "url");
        ChromeMultiInstancePersistentStore.writeActiveTabTitle(index, /* title= */ "title");
        ChromeMultiInstancePersistentStore.writeCustomTitle(index, /* title= */ "title");
        ChromeMultiInstancePersistentStore.writeTabCount(
                index, /* normalTabCount= */ 1, /* incognitoTabCount= */ 1);
        ChromeMultiInstancePersistentStore.writeTabCountForRelaunch(index, /* tabCount= */ 2);
        ChromeMultiInstancePersistentStore.writeIncognitoSelected(
                index, /* incognitoSelected= */ true);
        ChromeMultiInstancePersistentStore.writeClosureTime(index);
        ChromeMultiInstancePersistentStore.writeProfileType(
                index, /* profileType= */ SupportedProfileType.MIXED);
        ChromeMultiInstancePersistentStore.writeMarkedForDeletion(
                index, /* markedForDeletion= */ true);

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                MultiInstanceManager.CLOSE_WINDOW_APP_SOURCE_HISTOGRAM,
                                CloseWindowAppSource.OTHER)
                        .build();

        MultiWindowUtils.removeInstanceInfo(index, CloseWindowAppSource.OTHER);
        histogramWatcher.assertExpected();
        assertNull(
                "Persistent store should be updated.",
                ChromeMultiInstancePersistentStore.readActiveTabUrl(index));
        assertNull(
                "Persistent store should be updated.",
                ChromeMultiInstancePersistentStore.readActiveTabTitle(index));
        assertNull(
                "Persistent store should be updated.",
                ChromeMultiInstancePersistentStore.readCustomTitle(index));
        assertEquals(
                "Persistent store should be updated.",
                0,
                ChromeMultiInstancePersistentStore.readNormalTabCount(index));
        assertEquals(
                "Persistent store should be updated.",
                0,
                ChromeMultiInstancePersistentStore.readTabCountForRelaunch(index));
        assertEquals(
                "Persistent store should be updated.",
                0,
                ChromeMultiInstancePersistentStore.readIncognitoTabCount(index));
        assertFalse(
                "Persistent store should be updated.",
                ChromeMultiInstancePersistentStore.readIncognitoSelected(index));
        assertEquals(
                "Persistent store should be updated.",
                0,
                ChromeMultiInstancePersistentStore.readLastAccessedTime(index));
        assertEquals(
                "Persistent store should be updated.",
                0,
                ChromeMultiInstancePersistentStore.readClosureTime(index));
        assertEquals(
                "Persistent store should be updated.",
                SupportedProfileType.UNSET,
                ChromeMultiInstancePersistentStore.readProfileType(index));
        assertFalse(
                "Persistent store should be updated.",
                ChromeMultiInstancePersistentStore.readMarkedForDeletion(index));
    }

    private void triggerSelectTab(TabModelObserver tabModelObserver, Tab tab) {
        // Set up the mocks to have |TabModelUtils.getCurrentTab(selector.getModel(false))|
        // return the last active normal tab.
        if (tab != null && !tab.isIncognito()) when(mNormalTabModel.getTabAt(0)).thenReturn(tab);
        tabModelObserver.didSelectTab(tab, 0, 0);
    }

    private void triggerAddTab(TabModelObserver tabModelObserver, Tab tab) {
        if (tab.isIncognito()) {
            mIncognitoTabCount++;
        } else {
            mNormalTabCount++;
        }
        tabModelObserver.didAddTab(tab, 0, 0, false);
    }

    private void triggerOnFinishingTabClosure(TabModelObserver tabModelObserver, Tab tab) {
        if (tab.isIncognito()) {
            mIncognitoTabCount--;
        } else {
            mNormalTabCount--;
        }
        tabModelObserver.onFinishingTabClosure(tab, TabClosingSource.UNKNOWN);
    }

    private void triggerTabRemoved(TabModelObserver tabModelObserver, Tab tab) {
        if (tab.isIncognito()) {
            mIncognitoTabCount--;
        } else {
            mNormalTabCount--;
        }
        tabModelObserver.tabRemoved(tab);
    }

    private int allocInstanceIndex(int passedId, Activity activity) {
        return allocInstanceIndex(passedId, activity, /* preferNew= */ false);
    }

    private int allocInstanceIndex(int passedId, Activity activity, boolean preferNew) {
        AllocatedIdInfo instanceIdInfo =
                mMultiInstanceManager.allocInstanceId(
                        passedId, activity.getTaskId(), preferNew, /* isIncognitoIntent= */ false);
        int index = instanceIdInfo.instanceId;

        // Does what TabModelOrchestrator.createTabModels() would do to simulate production code.
        Pair<Integer, TabModelSelector> pair =
                TabWindowManagerSingleton.getInstance()
                        .requestSelector(
                                activity,
                                mModalDialogManager,
                                mProfileProviderSupplier,
                                null,
                                null,
                                mMismatchedIndicesHandler,
                                index,
                                SupportedProfileType.MIXED);
        if (pair == null) return INVALID_WINDOW_ID;

        int instanceId = pair.first;
        mMultiInstanceManager.createInstance(instanceId, activity);
        ChromeMultiInstancePersistentStore.writeTaskId(instanceId, activity.getTaskId());

        // Store minimal data to get the instance recognized.
        ChromeMultiInstancePersistentStore.writeActiveTabUrl(instanceId, "url" + instanceId);
        ChromeMultiInstancePersistentStore.writeTabCount(
                instanceId, /* normalTabCount= */ 1, /* incognitoTabCount= */ 0);
        return instanceId;
    }

    // Assert that the given task is new, and not in the task map.
    private void assertIsNewTask(int taskId) {
        for (int i = 0; i < mMultiInstanceManager.mMaxInstances; ++i) {
            assertNotEquals(taskId, ChromeMultiInstancePersistentStore.readTaskId(i));
        }
    }

    // Simulate a task is removed by swiping it away. Both the task and the associated activity
    // get destroyed. Task map gets updated. The persistent state file remains intact.
    private void removeTaskOnRecentsScreen(Activity activityForTask) {
        mMultiInstanceManager.updateTasksWithoutDestroyingActivity(
                INVALID_WINDOW_ID, activityForTask);
        destroyActivity(activityForTask);
    }

    // Simulate only an activity gets destroyed, leaving everything intact.
    private void softCloseInstance(Activity activity) {
        destroyActivity(activity);
    }

    private void destroyActivity(Activity activity) {
        ApplicationStatus.onStateChangeForTesting(activity, ActivityState.DESTROYED);
    }

    private void setupTwoInstances() {
        mMultiInstanceManager.mTestBuildInstancesList = true;
        // Allocate and create two instances.
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mCurrentActivity, true));
        mMultiInstanceManager.initialize(0, TASK_ID_56, SupportedProfileType.MIXED);
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mTabbedActivityTask63, true));
        var multiInstanceManager = createTestMultiInstanceManager(mTabbedActivityTask63);
        multiInstanceManager.initialize(1, TASK_ID_63, SupportedProfileType.MIXED);
        assertEquals(2, mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY).size());
    }

    @Test
    public void testOpenWindow() {
        setupTwoInstances();

        mMultiInstanceManager.openWindow(INSTANCE_ID_2, NewWindowAppSource.WINDOW_MANAGER);

        Intent intent = Shadows.shadowOf(mCurrentActivity).getNextStartedActivity();
        assertNotNull("Intent should not be null.", intent);
        assertEquals(
                "New window source extra is incorrect.",
                NewWindowAppSource.WINDOW_MANAGER,
                intent.getIntExtra(
                        IntentHandler.EXTRA_NEW_WINDOW_APP_SOURCE, NewWindowAppSource.UNKNOWN));
        int flags = intent.getFlags();
        assertTrue(
                "FLAG_ACTIVITY_LAUNCH_ADJACENT should be set.",
                (flags & Intent.FLAG_ACTIVITY_LAUNCH_ADJACENT) != 0);
    }

    @Test
    public void testOpenWindow_opensFullScreen_DifferentModel_RegularToIncognito() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        setupTwoInstances();
        ChromeMultiInstancePersistentStore.writeProfileType(0, SupportedProfileType.REGULAR);
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_2);
        ChromeMultiInstancePersistentStore.writeProfileType(
                INSTANCE_ID_2, SupportedProfileType.OFF_THE_RECORD);

        mMultiInstanceManager.openWindow(INSTANCE_ID_2, NewWindowAppSource.WINDOW_MANAGER);

        Intent intent = Shadows.shadowOf(mCurrentActivity).getNextStartedActivity();
        assertNotNull("Intent should not be null.", intent);
        int flags = intent.getFlags();
        assertFalse(
                "FLAG_ACTIVITY_LAUNCH_ADJACENT should not be set for different models.",
                (flags & Intent.FLAG_ACTIVITY_LAUNCH_ADJACENT) != 0);
    }

    @Test
    public void testOpenWindow_opensFullScreen_DifferentModel_IncognitoToRegular() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        mTabbedActivityTask62.setIsIncognitoWindow(true);
        var manager = spy(createTestMultiInstanceManager(mTabbedActivityTask62));
        manager.mTestBuildInstancesList = true;

        assertEquals(
                0,
                allocInstanceIndex(
                        PASSED_ID_INVALID, mTabbedActivityTask62, /* preferNew= */ true));
        manager.initialize(0, TASK_ID_62, SupportedProfileType.OFF_THE_RECORD);

        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_2);
        ChromeMultiInstancePersistentStore.writeProfileType(
                INSTANCE_ID_2, SupportedProfileType.REGULAR);

        manager.openWindow(INSTANCE_ID_2, NewWindowAppSource.WINDOW_MANAGER);

        Intent intent = Shadows.shadowOf(mTabbedActivityTask62).getNextStartedActivity();
        assertNotNull("Intent should not be null.", intent);
        int flags = intent.getFlags();
        assertFalse(
                "FLAG_ACTIVITY_LAUNCH_ADJACENT should not be set for different models.",
                (flags & Intent.FLAG_ACTIVITY_LAUNCH_ADJACENT) != 0);
    }

    @Test
    public void testOpenWindow_opensAdjacently_SameModel_IncognitoToIncognito() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        mTabbedActivityTask62.setIsIncognitoWindow(true);
        var manager = spy(createTestMultiInstanceManager(mTabbedActivityTask62));
        manager.mTestBuildInstancesList = true;

        assertEquals(
                0,
                allocInstanceIndex(
                        PASSED_ID_INVALID, mTabbedActivityTask62, /* preferNew= */ true));
        manager.initialize(0, TASK_ID_62, SupportedProfileType.OFF_THE_RECORD);

        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_2);
        ChromeMultiInstancePersistentStore.writeProfileType(
                INSTANCE_ID_2, SupportedProfileType.OFF_THE_RECORD);

        manager.openWindow(INSTANCE_ID_2, NewWindowAppSource.WINDOW_MANAGER);

        Intent intent = Shadows.shadowOf(mTabbedActivityTask62).getNextStartedActivity();
        assertNotNull("Intent should not be null.", intent);
        int flags = intent.getFlags();
        assertTrue(
                "FLAG_ACTIVITY_LAUNCH_ADJACENT should be set for same models.",
                (flags & Intent.FLAG_ACTIVITY_LAUNCH_ADJACENT) != 0);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.INCOGNITO_AS_WINDOW_FULL_SCREEN)
    public void testOpenWindow_opensAdjacently_DifferentModel_WhenFeatureDisabled() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        setupTwoInstances();
        ChromeMultiInstancePersistentStore.writeProfileType(0, SupportedProfileType.REGULAR);
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_2);
        ChromeMultiInstancePersistentStore.writeProfileType(
                INSTANCE_ID_2, SupportedProfileType.OFF_THE_RECORD);

        mMultiInstanceManager.openWindow(INSTANCE_ID_2, NewWindowAppSource.WINDOW_MANAGER);

        Intent intent = Shadows.shadowOf(mCurrentActivity).getNextStartedActivity();
        assertNotNull("Intent should not be null.", intent);
        int flags = intent.getFlags();
        assertTrue(
                "FLAG_ACTIVITY_LAUNCH_ADJACENT should be set when feature is disabled.",
                (flags & Intent.FLAG_ACTIVITY_LAUNCH_ADJACENT) != 0);
    }

    @Test
    public void testCloseChromeWindowIfEmpty_closed() {
        DeviceInfo.setIsXrForTesting(true);
        mMultiInstanceManager.mTestBuildInstancesList = true;
        // Create an empty instance before asking it to close. The flag that provides permission to
        // close is enabled.
        assertEquals(
                INSTANCE_ID_1,
                allocInstanceIndex(INSTANCE_ID_1, mTabbedActivityTask62, /* preferNew= */ true));
        assertEquals(1, mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY).size());

        // Act.
        assertTrue(
                "Chrome instance should be closed.",
                mMultiInstanceManager.closeChromeWindowIfEmpty(INSTANCE_ID_1));

        verify(mMultiInstanceManager)
                .closeWindows(any(), eq(CloseWindowAppSource.NO_TABS_IN_WINDOW));
    }

    @Test
    public void testCloseChromeWindowIfEmpty() {
        mMultiInstanceManager.mTestBuildInstancesList = true;
        // Create an empty instance before asking it to close.
        assertEquals(INSTANCE_ID_1, allocInstanceIndex(INSTANCE_ID_1, mTabbedActivityTask62, true));
        assertEquals(1, mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY).size());
        // Assume that Chrome is in a desktop window.
        when(mAppHeaderState.isInDesktopWindow()).thenReturn(true);

        // Act.
        assertTrue(
                "Chrome instance should be closed.",
                mMultiInstanceManager.closeChromeWindowIfEmpty(INSTANCE_ID_1));

        verify(mMultiInstanceManager)
                .closeWindows(any(), eq(CloseWindowAppSource.NO_TABS_IN_WINDOW));
    }

    @Test
    public void testCleanupIfLastInstance() {
        mMultiInstanceManager.mTestBuildInstancesList = true;
        assertEquals(
                "Failed to alloc INSTANCE_ID_1.",
                INSTANCE_ID_1,
                allocInstanceIndex(INSTANCE_ID_1, mTabbedActivityTask62, true));
        List<InstanceInfo> instanceInfo =
                mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY);
        assertEquals("Expected one instance.", 1, instanceInfo.size());
        assertEquals(
                "First instance should be INSTANCE_ID_1.",
                INSTANCE_ID_1,
                instanceInfo.get(0).instanceId);

        mMultiInstanceManager.cleanupSyncedTabGroupsIfLastInstance();
        verify(mTabGroupSyncService).getAllGroupIds();

        assertEquals(
                "Failed to alloc INSTANCE_ID_2.",
                INSTANCE_ID_2,
                allocInstanceIndex(INSTANCE_ID_2, mTabbedActivityTask63, true));
        assertEquals(
                "Expected two instances.",
                2,
                mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY).size());

        mMultiInstanceManager.cleanupSyncedTabGroupsIfLastInstance();
        // Verify this is not called a second time.
        verify(mTabGroupSyncService).getAllGroupIds();
    }

    @Test
    @Config(sdk = 30)
    public void testOpenWindow_TaskHasRunningActivity() {
        doTestOpenWindowWithValidTask(/* isActivityAlive= */ true);
    }

    @Test
    @Config(sdk = 30)
    public void testOpenWindow_TaskHasNoRunningActivity() {
        doTestOpenWindowWithValidTask(/* isActivityAlive= */ false);
    }

    @Test
    public void testWriteLastAccessedTime_InstanceCreation() {
        mMultiInstanceManager.mTestBuildInstancesList = true;

        // Simulate creation of activity |mTabbedActivityTask62| with index 0 and
        // |mTabbedActivityTask63| with index 1.
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mTabbedActivityTask62));
        // Advancing time by at least 1ms apart to record different instance access times.
        mFakeTimeTestRule.advanceMillis(1);
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mTabbedActivityTask63));

        long accessTime0 = ChromeMultiInstancePersistentStore.readLastAccessedTime(0);
        long accessTime1 = ChromeMultiInstancePersistentStore.readLastAccessedTime(1);

        List<InstanceInfo> instances =
                mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY);

        // Verify the lastAccessedTime for both instances.
        assertEquals(
                "InstanceInfo.lastAccessedTime for instance0 is incorrect.",
                accessTime0,
                instances.get(0).lastAccessedTime);
        assertEquals(
                "InstanceInfo.lastAccessedTime for instance1 is incorrect.",
                accessTime1,
                instances.get(1).lastAccessedTime);
        assertTrue(
                "Access time for instance0 should be older than access time for instance1.",
                accessTime0 < accessTime1);
    }

    @Test
    public void testWriteLastAccessedTime_OnTopResumedActivityChanged() {
        mMultiInstanceManager.mTestBuildInstancesList = true;

        // Setup instance for |mTabbedActivityTask62| with index 0, make it the top resumed
        // activity.
        MultiInstanceManagerApi31 multiInstanceManager0 =
                createTestMultiInstanceManager(mTabbedActivityTask62);
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mTabbedActivityTask62));
        multiInstanceManager0.initialize(0, TASK_ID_62, SupportedProfileType.MIXED);
        multiInstanceManager0.onTopResumedActivityChanged(true);
        long instance0CreationTime = ChromeMultiInstancePersistentStore.readLastAccessedTime(0);

        // Setup instance for |mTabbedActivityTask63| with index 1, make it the top resumed
        // activity.
        MultiInstanceManagerApi31 multiInstanceManager1 =
                createTestMultiInstanceManager(mTabbedActivityTask63);
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mTabbedActivityTask63));
        multiInstanceManager1.initialize(1, TASK_ID_63, SupportedProfileType.MIXED);
        multiInstanceManager0.onTopResumedActivityChanged(false);
        multiInstanceManager1.onTopResumedActivityChanged(true);
        long instance1CreationTime = ChromeMultiInstancePersistentStore.readLastAccessedTime(1);
        // Advance time by 1ms to record a different access time for the instances when the top
        // resumed activity changes.
        mFakeTimeTestRule.advanceMillis(1);
        // Resume instance0, so it becomes the top resumed activity.
        multiInstanceManager0.onTopResumedActivityChanged(true);
        multiInstanceManager1.onTopResumedActivityChanged(false);

        // Verify the lastAccessedTime for both instances.
        long accessTime0 = ChromeMultiInstancePersistentStore.readLastAccessedTime(0);
        long accessTime1 = ChromeMultiInstancePersistentStore.readLastAccessedTime(1);

        assertTrue(
                "Access time for instance0 is not updated.", accessTime0 > instance0CreationTime);
        assertFalse(
                "Access time for instance1 should not be updated.",
                accessTime1 > instance1CreationTime);
    }

    @Test
    public void
            testWriteLastAccessedTime_OnTopResumedActivityChanged_whenFinishing_doesNotUpdateAccessTime() {
        mMultiInstanceManager.mTestBuildInstancesList = true;

        // Setup instance for |mTabbedActivityTask62| with index 0.
        MultiInstanceManagerApi31 multiInstanceManager0 =
                createTestMultiInstanceManager(mTabbedActivityTask62);
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mTabbedActivityTask62));
        multiInstanceManager0.initialize(0, TASK_ID_62, SupportedProfileType.MIXED);
        multiInstanceManager0.onTopResumedActivityChanged(/* isTopResumedActivity= */ true);
        long initialAccessTime = ChromeMultiInstancePersistentStore.readLastAccessedTime(0);

        mFakeTimeTestRule.advanceMillis(1);
        mTabbedActivityTask62.finish();

        // Act: Signal top resumed activity changed while finishing.
        multiInstanceManager0.onTopResumedActivityChanged(/* isTopResumedActivity= */ true);

        // Verify: Access time for instance 0 should NOT be updated.
        assertEquals(
                "Access time should not be updated when activity is finishing.",
                initialAccessTime,
                ChromeMultiInstancePersistentStore.readLastAccessedTime(0));
    }

    @Test
    public void triggerInstanceLimitDowngrade() {
        // Set initial instance limit and allocate ids for max instances.
        MultiWindowUtils.setMaxInstancesForTesting(3);
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask56));
        mFakeTimeTestRule.advanceMillis(1);
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57));
        mFakeTimeTestRule.advanceMillis(1);
        assertEquals(2, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask58));

        // Decrease instance limit.
        MultiWindowUtils.setMaxInstancesForTesting(2);
        // Simulate recreation of mActivityTask58 after instance limit downgrade. New allocation
        // should result in finishing least recently used activity .
        removeTaskOnRecentsScreen(mActivityTask58);
        List<AppTask> appTasks = setupActivityManagerAppTasks(mActivityTask56, mActivityTask57);
        allocInstanceIndex(2, mActivityTask58);

        verify(appTasks.get(0)).finishAndRemoveTask();
        assertTrue(
                "Finished LRU task should be recorded as closed.", isTabbedTaskClosed(TASK_ID_56));
        assertEquals(
                "Task map for LRU activity should be updated.",
                -1,
                ChromeMultiInstancePersistentStore.readTaskId(0));
        assertTrue(
                "SharedPref for tracking downgrade should be updated.",
                ChromeMultiInstancePersistentStore.readInstanceLimitDowngradeTriggered());

        // Subsequent reallocation of an instance should not trigger downgrade path to finish the
        // LRU activity task.
        destroyActivity(mActivityTask56);
        // AppTasks should now contain tasks for instances with id=1 and id=2.
        appTasks = setupActivityManagerAppTasks(mActivityTask57, mActivityTask58);
        allocInstanceIndex(0, mActivityTask56);
        verify(appTasks.get(0), never()).finishAndRemoveTask();
        verify(appTasks.get(1), never()).finishAndRemoveTask();
    }

    @Test
    public void triggerInstanceLimitDowngrade_MaxActiveOneInactive_NoTasksFinished() {
        // Set initial instance limit and allocate ids for max instances.
        MultiWindowUtils.setMaxInstancesForTesting(3);
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask56));
        mFakeTimeTestRule.advanceMillis(1);
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57));
        mFakeTimeTestRule.advanceMillis(1);
        assertEquals(2, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask58));

        // Make mActivityTask57 inactive.
        removeTaskOnRecentsScreen(mActivityTask57);

        // Decrease instance limit.
        MultiWindowUtils.setMaxInstancesForTesting(2);
        // Simulate recreation of mActivityTask58 after instance limit downgrade. New allocation
        // should result in not finishing any additional tasks since we don't have excess running
        // tasks.
        removeTaskOnRecentsScreen(mActivityTask58);
        List<AppTask> appTasks = setupActivityManagerAppTasks(mActivityTask56);
        allocInstanceIndex(2, mActivityTask58);

        verify(appTasks.get(0), never()).finishAndRemoveTask();
        assertNotEquals(
                "Task map for LRU activity should not be updated.",
                -1,
                ChromeMultiInstancePersistentStore.readTaskId(0));
        assertFalse(
                "Persisted state for tracking downgrade should not be updated.",
                ChromeMultiInstancePersistentStore.readInstanceLimitDowngradeTriggered());
    }

    private List<AppTask> setupActivityManagerAppTasks(Activity... activities) {
        List<AppTask> appTasks = new ArrayList<>();
        for (Activity activity : activities) {
            int taskId = activity.getTaskId();
            var appTask = mock(AppTask.class);
            var appTaskInfo = mock(RecentTaskInfo.class);
            appTaskInfo.taskId = taskId;
            when(appTask.getTaskInfo()).thenReturn(appTaskInfo);
            appTasks.add(appTask);
        }
        when(mActivityManager.getAppTasks()).thenReturn(appTasks);
        return appTasks;
    }

    private void doTestOpenWindowWithValidTask(boolean isActivityAlive) {
        // Create the MultiInstanceManager for current activity = |mTabbedActivityTask62| and setup
        // another instance for |mTabbedActivityTask63|.
        MultiInstanceManagerApi31 multiInstanceManager62 =
                spy(createTestMultiInstanceManager(mTabbedActivityTask62));
        MultiInstanceManagerApi31 multiInstanceManager63 =
                spy(createTestMultiInstanceManager(mTabbedActivityTask63));

        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mTabbedActivityTask62));
        multiInstanceManager62.initialize(0, TASK_ID_62, SupportedProfileType.MIXED);
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mTabbedActivityTask63));
        multiInstanceManager63.initialize(1, TASK_ID_63, SupportedProfileType.MIXED);

        // Setup AppTask's for both activities. Clear test AppTask ids that are set during the test
        // manager instantiation so that ids from the current mocked AppTasks are used.
        MultiWindowUtils.setAppTaskIdsForTesting(null);
        List<AppTask> appTasks =
                setupActivityManagerAppTasks(mTabbedActivityTask62, mTabbedActivityTask63);

        if (!isActivityAlive) {
            // Force destruction of |mTabbedActivityTask63|.
            destroyActivity(mTabbedActivityTask63);
        }

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.MultiWindowMode.InactiveInstanceRestore.AppSource2",
                                NewWindowAppSource.WINDOW_MANAGER)
                        .build();

        // Try to restore the instance in task from |mTabbedActivityTask62|.
        multiInstanceManager62.openWindow(1, NewWindowAppSource.WINDOW_MANAGER);

        if (isActivityAlive) {
            // If |mTabbedActivityTask63| is alive, verify that its instance was restored in the
            // existing task by bringing it to the foreground.
            verify(mActivityManager).moveTaskToFront(TASK_ID_63, 0);
            assertNull(Shadows.shadowOf(mTabbedActivityTask62).getNextStartedActivity());
            verify(appTasks.get(1), never()).finishAndRemoveTask();
        } else {
            // If |mTabbedActivityTask63| is not alive, verify that |mTabbedActivityTask62| starts a
            // new activity and finishes and removes the old task, and does not attempt to bring the
            // old task to the foreground.
            assertNotNull(Shadows.shadowOf(mTabbedActivityTask62).getNextStartedActivity());
            verify(appTasks.get(1)).finishAndRemoveTask();
            // The task is killed only to reopen the same instance, so it is not recorded closed.
            assertFalse(isTabbedTaskClosed(TASK_ID_63));
            verify(mActivityManager, never()).moveTaskToFront(TASK_ID_63, 0);
            verify(mRecentlyClosedTracker).onInstanceRestored(1);
            histogramWatcher.assertExpected();
        }
    }

    @Test
    public void testOpenNewWindow() {
        when(mTabModelOrchestrator.getTabModelSelector()).thenReturn(mTabModelSelector);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mNormalTabModel);

        mMultiInstanceManager.openNewWindow(false);

        ShadowActivity.IntentForResult started =
                Shadows.shadowOf(mCurrentActivity).getNextStartedActivityForResult();
        assertNotNull(started);
        assertNull(started.options);
        Intent intent = started.intent;
        assertNotNull(intent.getComponent());
        assertFalse(
                intent.getBooleanExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_WINDOW, true));
        assertEquals(
                "New window source extra is incorrect.",
                NewWindowAppSource.WINDOW_MANAGER,
                intent.getIntExtra(
                        IntentHandler.EXTRA_NEW_WINDOW_APP_SOURCE, NewWindowAppSource.UNKNOWN));
        assertEquals(
                "org.chromium.chrome.browser.ChromeTabbedActivity",
                intent.getComponent().getClassName());
    }

    @Test
    public void testOpenNewWindow_incognito() {
        when(mTabModelOrchestrator.getTabModelSelector()).thenReturn(mTabModelSelector);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mNormalTabModel);
        when(mProfile.getOrCreatePrimaryOtrProfile()).thenReturn(mIncognitoProfile);
        when(mIncognitoProfile.isPrimaryOtrProfile()).thenReturn(true);

        mMultiInstanceManager.openNewWindow(/* isIncognito= */ true);

        verify(mProfile).getOrCreatePrimaryOtrProfile();
        ShadowActivity.IntentForResult started =
                Shadows.shadowOf(mCurrentActivity).getNextStartedActivityForResult();
        assertNotNull(started);
        assertNull(started.options);
        Intent intent = started.intent;
        assertNotNull(intent.getComponent());
        assertTrue(
                intent.getBooleanExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_WINDOW, false));
        assertEquals(
                "New window source extra is incorrect.",
                NewWindowAppSource.WINDOW_MANAGER,
                intent.getIntExtra(
                        IntentHandler.EXTRA_NEW_WINDOW_APP_SOURCE, NewWindowAppSource.UNKNOWN));
        assertEquals(
                "org.chromium.chrome.browser.ChromeTabbedActivity",
                intent.getComponent().getClassName());
    }

    @Test
    public void testOpenNewWindow_regularFromIncognitoModel() {
        when(mTabModelOrchestrator.getTabModelSelector()).thenReturn(mTabModelSelector);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mIncognitoTabModel);
        when(mIncognitoTabModel.getProfile()).thenReturn(mIncognitoProfile);
        when(mIncognitoProfile.getOriginalProfile()).thenReturn(mProfile);

        mMultiInstanceManager.openNewWindow(/* isIncognito= */ false);

        verify(mIncognitoProfile).getOriginalProfile();
        ShadowActivity.IntentForResult started =
                Shadows.shadowOf(mCurrentActivity).getNextStartedActivityForResult();
        assertNotNull(started);
        assertNull(started.options);
        Intent intent = started.intent;
        assertNotNull(intent.getComponent());
        assertFalse(
                intent.getBooleanExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_WINDOW, true));
        assertEquals(
                "New window source extra is incorrect.",
                NewWindowAppSource.WINDOW_MANAGER,
                intent.getIntExtra(
                        IntentHandler.EXTRA_NEW_WINDOW_APP_SOURCE, NewWindowAppSource.UNKNOWN));
        assertEquals(
                "org.chromium.chrome.browser.ChromeTabbedActivity",
                intent.getComponent().getClassName());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.IN_APP_WINDOW_MANAGER_DEPRECATION)
    public void showInstanceCreationLimitMessage() {
        mMultiInstanceManager.showInstanceCreationLimitMessage();

        ArgumentCaptor<PropertyModel> message = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mMessageDispatcher).enqueueWindowScopedMessage(message.capture(), eq(false));
        assertEquals(
                "Message identifier should match.",
                MessageIdentifier.MULTI_INSTANCE_CREATION_LIMIT,
                message.getValue().get(MessageBannerProperties.MESSAGE_IDENTIFIER));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.IN_APP_WINDOW_MANAGER_DEPRECATION)
    public void testShowInstanceCreationLimitMessage_SuppressesDuplicates() {
        // First invocation enqueues.
        mMultiInstanceManager.showInstanceCreationLimitMessage();
        ArgumentCaptor<PropertyModel> message = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mMessageDispatcher).enqueueWindowScopedMessage(message.capture(), eq(false));
        reset(mMessageDispatcher);

        // Second invocation does not enqueue again because it is already enqueued.
        mMultiInstanceManager.showInstanceCreationLimitMessage();
        verify(mMessageDispatcher, never()).enqueueWindowScopedMessage(any(), anyBoolean());

        // Dismiss the message.
        message.getValue()
                .get(MessageBannerProperties.ON_DISMISSED)
                .onResult(DismissReason.GESTURE);

        // Third invocation now enqueues again because the first one was dismissed.
        mMultiInstanceManager.showInstanceCreationLimitMessage();
        verify(mMessageDispatcher).enqueueWindowScopedMessage(any(), eq(false));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.IN_APP_WINDOW_MANAGER_DEPRECATION)
    public void testInstanceCreationLimitWarning_WindowManagerDeprecated() {
        mMultiInstanceManager.showInstanceCreationLimitMessage();

        // Verify that the message is NOT enqueued via message dispatcher.
        verify(mMessageDispatcher, never()).enqueueWindowScopedMessage(any(), anyBoolean());

        // Verify that the toast is shown.
        assertNotNull("Toast should have been shown.", ShadowToast.getLatestToast());
    }

    @Test
    public void testShowNameWindowDialog_UsesCustomTitle() {
        Activity realActivity = Robolectric.buildActivity(Activity.class).setup().get();
        var manager = createTestMultiInstanceManager(realActivity);
        manager.initialize(INSTANCE_ID_1, TASK_ID_56, SupportedProfileType.MIXED);

        final String customTitle = "Custom Title";
        final String defaultTitle = "Default Title";
        ChromeMultiInstancePersistentStore.writeCustomTitle(INSTANCE_ID_1, customTitle);
        ChromeMultiInstancePersistentStore.writeActiveTabTitle(INSTANCE_ID_1, defaultTitle);

        manager.showNameWindowDialog(NameWindowDialogSource.TAB_STRIP);

        Dialog dialog = ShadowDialog.getLatestDialog();
        assertTrue("Dialog should be showing.", dialog.isShowing());

        TextInputEditText editText = dialog.findViewById(R.id.title_input_text);
        assertEquals(
                "Dialog should be pre-filled with the custom title.",
                customTitle,
                editText.getText().toString());
    }

    @Test
    public void testShowNameWindowDialog_UsesRegularTitleAsFallback() {
        Activity realActivity = Robolectric.buildActivity(Activity.class).setup().get();
        var manager = createTestMultiInstanceManager(realActivity);
        manager.initialize(INSTANCE_ID_1, TASK_ID_56, SupportedProfileType.MIXED);

        final String defaultTitle = "Default Title";
        ChromeMultiInstancePersistentStore.writeActiveTabTitle(INSTANCE_ID_1, defaultTitle);
        ChromeMultiInstancePersistentStore.writeCustomTitle(INSTANCE_ID_1, /* title= */ null);

        manager.showNameWindowDialog(NameWindowDialogSource.TAB_STRIP);

        Dialog dialog = ShadowDialog.getLatestDialog();
        assertTrue("Dialog should be showing.", dialog.isShowing());

        TextInputEditText editText = dialog.findViewById(R.id.title_input_text);
        assertEquals(
                "Dialog should be pre-filled with the regular title.",
                defaultTitle,
                editText.getText().toString());
    }

    @Test
    public void testShowNameWindowDialog_DialogCallbackUpdatesTitle() {
        Activity realActivity = Robolectric.buildActivity(Activity.class).setup().get();
        var manager = createTestMultiInstanceManager(realActivity);
        manager.initialize(INSTANCE_ID_1, TASK_ID_56, SupportedProfileType.MIXED);
        final String defaultTitle = "Default Title";
        ChromeMultiInstancePersistentStore.writeActiveTabTitle(INSTANCE_ID_1, defaultTitle);

        manager.showNameWindowDialog(NameWindowDialogSource.TAB_STRIP);

        Dialog dialog = ShadowDialog.getLatestDialog();
        assertTrue("Dialog should be showing.", dialog.isShowing());

        final String newTitle = "Custom Title";
        TextInputEditText editText = dialog.findViewById(R.id.title_input_text);
        editText.setText(newTitle);

        dialog.findViewById(R.id.positive_button).performClick();

        assertFalse("Dialog should be dismissed.", dialog.isShowing());
        assertEquals(
                "New custom title should be saved.",
                newTitle,
                ChromeMultiInstancePersistentStore.readCustomTitle(INSTANCE_ID_1));
    }

    @Test
    public void testShowNameWindowDialog_DialogCallbackIgnoresDefaultTitle() {
        Activity realActivity = Robolectric.buildActivity(Activity.class).setup().get();
        var manager = createTestMultiInstanceManager(realActivity);
        manager.initialize(INSTANCE_ID_1, TASK_ID_56, SupportedProfileType.MIXED);
        final String defaultTitle = "Default Title";
        ChromeMultiInstancePersistentStore.writeActiveTabTitle(INSTANCE_ID_1, defaultTitle);

        manager.showNameWindowDialog(NameWindowDialogSource.TAB_STRIP);

        Dialog dialog = ShadowDialog.getLatestDialog();
        assertTrue("Dialog should be showing.", dialog.isShowing());

        TextInputEditText editText = dialog.findViewById(R.id.title_input_text);
        editText.setText(defaultTitle);

        dialog.findViewById(R.id.positive_button).performClick();

        assertFalse("Dialog should be dismissed.", dialog.isShowing());
        assertNull(
                "Custom title should not be saved if identical to default title.",
                ChromeMultiInstancePersistentStore.readCustomTitle(INSTANCE_ID_1));
    }

    @Test
    public void testGetInstanceInfo_sortsByLastAccessedTime() {
        mMultiInstanceManager.mTestBuildInstancesList = true;

        // Current activity is mActivityTask56, managed by mMultiInstanceManager.
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask56));
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(0);
        mFakeTimeTestRule.advanceMillis(100);
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57));
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(1);
        mFakeTimeTestRule.advanceMillis(100);
        assertEquals(2, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask58));
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(2);

        // Simulate simultaneous activity lifecycle changes for instances 0 and 1 that records
        // nearly same last accessed time.
        mFakeTimeTestRule.advanceMillis(100);
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(/* instanceId= */ 0);
        mFakeTimeTestRule.advanceMillis(1);
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(/* instanceId= */ 1);

        // Get instance info from instance 0 as the current instance.
        List<InstanceInfo> instanceInfo =
                mMultiInstanceManager.getInstanceInfo(PersistedInstanceType.ANY);

        // Verify that the current instance (0) is first, and the rest are sorted by last accessed
        // time.
        assertEquals("Current instance (0) should be first.", 0, instanceInfo.get(0).instanceId);
        assertEquals("Instance 1should be second.", 1, instanceInfo.get(1).instanceId);
        assertEquals("Instance 1 should be third.", 2, instanceInfo.get(2).instanceId);
    }

    @Test
    public void testOnStopWithNative_updatesClosureTime() {
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask56));
        mMultiInstanceManager.initialize(
                /* instanceId= */ 0, /* taskId= */ TASK_ID_56, SupportedProfileType.MIXED);
        long initialTime = ChromeMultiInstancePersistentStore.readClosureTime(/* instanceId= */ 0);

        mFakeTimeTestRule.advanceMillis(100);

        mMultiInstanceManager.onStopWithNative();
        long updatedTime = ChromeMultiInstancePersistentStore.readClosureTime(/* instanceId= */ 0);

        assertTrue("Closure time should be updated.", updatedTime > initialTime);
    }

    @Test
    public void testOnStartWithNative_clearsClosureTimeForRestartedInstanceOnly() {
        // Initialize two active instances and stop both so each persists a fallback closureTime.
        var manager1 = createTestMultiInstanceManager(mActivityTask57);
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask56));
        mMultiInstanceManager.initialize(
                /* instanceId= */ 0, TASK_ID_56, SupportedProfileType.MIXED);
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask57));
        manager1.initialize(/* instanceId= */ 1, TASK_ID_57, SupportedProfileType.MIXED);

        mFakeTimeTestRule.advanceMillis(100);
        mMultiInstanceManager.onStopWithNative();
        manager1.onStopWithNative();
        long stoppedClosureTime0 =
                ChromeMultiInstancePersistentStore.readClosureTime(/* instanceId= */ 0);
        long stoppedClosureTime1 =
                ChromeMultiInstancePersistentStore.readClosureTime(/* instanceId= */ 1);
        assertTrue(stoppedClosureTime0 > 0);
        assertTrue(stoppedClosureTime1 > 0);

        // Restart instance 0 while leaving instance 1 stopped without restarting.
        mMultiInstanceManager.onStartWithNative();

        // Verify that the restarted instance clears closureTime while the stopped/unrestarted
        // instance retains the closureTime written by onStopWithNative().
        assertEquals(0, ChromeMultiInstancePersistentStore.readClosureTime(/* instanceId= */ 0));
        assertEquals(
                stoppedClosureTime1,
                ChromeMultiInstancePersistentStore.readClosureTime(/* instanceId= */ 1));
    }

    @Test
    public void testOnStartWithNative_whenFinishing_preservesClosureTime() {
        // Initialize an instance, stop it to record closureTime, and mark its activity finishing.
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mActivityTask56));
        mMultiInstanceManager.initialize(
                /* instanceId= */ 0, TASK_ID_56, SupportedProfileType.MIXED);
        mFakeTimeTestRule.advanceMillis(100);
        mMultiInstanceManager.onStopWithNative();
        long stoppedClosureTime =
                ChromeMultiInstancePersistentStore.readClosureTime(/* instanceId= */ 0);
        assertTrue(stoppedClosureTime > 0);
        mActivityTask56.finish();

        // Simulate onStartWithNative() firing while the activity is finishing.
        mMultiInstanceManager.onStartWithNative();

        // Verify that closureTime is preserved when the activity is finishing.
        assertEquals(
                stoppedClosureTime,
                ChromeMultiInstancePersistentStore.readClosureTime(/* instanceId= */ 0));
    }

    @Test
    public void testOnDestroy_notifiesInstancesClosed() {
        var manager1 = createTestMultiInstanceManager(mTabbedActivityTask62);
        var manager2 = createTestMultiInstanceManager(mTabbedActivityTask63);
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mTabbedActivityTask62));
        manager1.initialize(
                /* instanceId= */ 0, /* taskId= */ TASK_ID_62, SupportedProfileType.MIXED);
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mTabbedActivityTask63));
        manager2.initialize(
                /* instanceId= */ 1, /* taskId= */ TASK_ID_63, SupportedProfileType.MIXED);
        long initialTime0 = ChromeMultiInstancePersistentStore.readClosureTime(/* instanceId= */ 0);

        mFakeTimeTestRule.advanceMillis(100);

        // Destroy an instance with non-zero tab count.
        mTabbedActivityTask62.finish();
        ChromeMultiInstancePersistentStore.writeTabCount(
                /* instanceId= */ 0, /* normalTabCount= */ 3, /* incognitoTabCount= */ 0);
        manager1.onDestroy();
        long closureTime0 = ChromeMultiInstancePersistentStore.readClosureTime(/* instanceId= */ 0);
        assertTrue("Closure time should be updated.", closureTime0 > initialTime0);

        // Destroy an instance with zero tabs.
        mTabbedActivityTask63.finish();
        ChromeMultiInstancePersistentStore.writeTabCount(
                /* instanceId= */ 1, /* normalTabCount= */ 0, /* incognitoTabCount= */ 0);
        manager2.onDestroy();
        long closureTime1 = ChromeMultiInstancePersistentStore.readClosureTime(/* instanceId= */ 1);
        assertEquals("Closure time should be updated.", 0, closureTime1);

        // Verify #onInstancesClosed is only invoked for the window that contains restorable regular
        // tabs.
        verify(mRecentlyClosedTracker).onInstancesClosed(any(), eq(false));
        verify(mRecentlyClosedTracker, never()).onInstancesClosed(any(), eq(true));
    }

    @Test
    public void testOnDestroy_notifyInstancesClosedNotInvoked() {
        var manager1 = createTestMultiInstanceManager(mTabbedActivityTask62);
        var manager2 = createTestMultiInstanceManager(mTabbedActivityTask63);
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mTabbedActivityTask62));
        manager1.initialize(
                /* instanceId= */ 0, /* taskId= */ TASK_ID_62, SupportedProfileType.MIXED);
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mTabbedActivityTask63));
        manager2.initialize(
                /* instanceId= */ 1, /* taskId= */ TASK_ID_63, SupportedProfileType.MIXED);

        // Destroy an instance with non-zero tab count while the task is still alive.
        ChromeMultiInstancePersistentStore.writeTabCount(
                /* instanceId= */ 0, /* normalTabCount= */ 3, /* incognitoTabCount= */ 0);
        manager1.onDestroy();

        // Destroy an instance with zero tabs while the task is still alive.
        ChromeMultiInstancePersistentStore.writeTabCount(
                /* instanceId= */ 1, /* normalTabCount= */ 0, /* incognitoTabCount= */ 0);
        manager2.onDestroy();

        verify(mRecentlyClosedTracker, never()).onInstancesClosed(any(), anyBoolean());
    }

    @Test
    public void testOnDestroy_notifyInstancesClosedNotInvoked_incognitoWindow() {
        var manager1 = createTestMultiInstanceManager(mTabbedActivityTask62);
        var manager2 = createTestMultiInstanceManager(mTabbedActivityTask63);
        assertEquals(0, allocInstanceIndex(PASSED_ID_INVALID, mTabbedActivityTask62));
        manager1.initialize(
                /* instanceId= */ 0, /* taskId= */ TASK_ID_62, SupportedProfileType.MIXED);
        assertEquals(1, allocInstanceIndex(PASSED_ID_INVALID, mTabbedActivityTask63));
        manager2.initialize(
                /* instanceId= */ 1, /* taskId= */ TASK_ID_63, SupportedProfileType.MIXED);

        // Destroy an instance with non-zero normal tab count.
        mTabbedActivityTask62.finish();
        ChromeMultiInstancePersistentStore.writeTabCount(
                /* instanceId= */ 0, /* normalTabCount= */ 3, /* incognitoTabCount= */ 3);
        manager1.onDestroy();

        // Destroy an instance with zero normal tabs.
        mTabbedActivityTask63.finish();
        ChromeMultiInstancePersistentStore.writeTabCount(
                /* instanceId= */ 1, /* normalTabCount= */ 0, /* incognitoTabCount= */ 3);
        manager2.onDestroy();

        // Verify #onInstancesClosed is only invoked for the window that contains restorable regular
        // tabs.
        verify(mRecentlyClosedTracker).onInstancesClosed(any(), eq(false));
        verify(mRecentlyClosedTracker, never()).onInstancesClosed(any(), eq(true));
    }

    @Test
    public void testOnDestroy_whenFinishing_makesInstanceNonRecoverable() {
        // Setup sData so that isRecoverable is supported.
        ChromeMultiInstancePersistentStore.sData = MultiInstanceData.getDefaultInstance();

        int instanceId = allocInstanceIndex(PASSED_ID_INVALID, mCurrentActivity);
        mMultiInstanceManager.initialize(instanceId, TASK_ID_56, SupportedProfileType.MIXED);

        assertTrue(
                "Instance should be recoverable initially.",
                ChromeMultiInstancePersistentStore.readCrashRecoveryData().stream()
                        .anyMatch(info -> info.windowId == instanceId));

        // Mark activity as finishing.
        mCurrentActivity.finish();

        // Call onDestroy.
        mMultiInstanceManager.onDestroy();

        // Verify task ID is NOT removed even if activity is finishing.
        assertEquals(
                "Task ID should NOT be removed in onDestroy.",
                TASK_ID_56,
                ChromeMultiInstancePersistentStore.readTaskId(instanceId));

        // Verify isRecoverable is cleared.
        assertFalse(
                "Instance should not be recoverable after onDestroy() when finishing.",
                ChromeMultiInstancePersistentStore.readCrashRecoveryData().stream()
                        .anyMatch(info -> info.windowId == instanceId));

        ChromeMultiInstancePersistentStore.sData = null;
    }

    @Test
    public void testOnDestroy_whenNotFinishing_keepsInstanceRecoverable() {
        // Setup sData so that isRecoverable is supported.
        ChromeMultiInstancePersistentStore.sData = MultiInstanceData.getDefaultInstance();

        int instanceId = allocInstanceIndex(PASSED_ID_INVALID, mCurrentActivity);
        mMultiInstanceManager.initialize(instanceId, TASK_ID_56, SupportedProfileType.MIXED);

        assertTrue(
                "Instance should be recoverable initially.",
                ChromeMultiInstancePersistentStore.readCrashRecoveryData().stream()
                        .anyMatch(info -> info.windowId == instanceId));

        // Call onDestroy while activity is NOT finishing (e.g. system kill).
        mMultiInstanceManager.onDestroy();

        // Verify task ID is NOT removed.
        assertEquals(
                "Task ID should NOT be removed.",
                TASK_ID_56,
                ChromeMultiInstancePersistentStore.readTaskId(instanceId));

        // Verify isRecoverable is NOT cleared.
        assertTrue(
                "Instance should still be recoverable after onDestroy() when not finishing.",
                ChromeMultiInstancePersistentStore.readCrashRecoveryData().stream()
                        .anyMatch(info -> info.windowId == instanceId));

        ChromeMultiInstancePersistentStore.sData = null;
    }

    @Test
    public void testOnDestroy_whenFinishing_restoreAll_keepsInstanceRecoverable() {
        // Setup.
        DeviceInfo.setIsDesktopForTesting(true);
        ChromeMultiInstancePersistentStore.sData = MultiInstanceData.getDefaultInstance();

        int instanceId = allocInstanceIndex(PASSED_ID_INVALID, mCurrentActivity);
        mMultiInstanceManager.initialize(instanceId, TASK_ID_56, SupportedProfileType.MIXED);
        ChromeMultiInstancePersistentStore.writeTabCount(
                instanceId, /* normalTabCount= */ 1, /* incognitoTabCount= */ 0);
        ChromeMultiInstancePersistentStore.writeSessionStartupPolicy(
                SessionStartupPolicy.RESTORE_ALL);

        assertTrue(
                "Instance should be recoverable initially.",
                ChromeMultiInstancePersistentStore.readCrashRecoveryData().stream()
                        .anyMatch(info -> info.windowId == instanceId));

        mCurrentActivity.finish();

        // Act.
        mMultiInstanceManager.onDestroy();

        // Verify.
        assertTrue(
                "Instance should still be recoverable after onDestroy() when RESTORE_ALL policy is"
                        + " set.",
                ChromeMultiInstancePersistentStore.readCrashRecoveryData().stream()
                        .anyMatch(info -> info.windowId == instanceId));

        ChromeMultiInstancePersistentStore.sData = null;
    }

    @Test
    public void testOnDestroy_whenFinishing_restoreAll_noNormalTabs_makesInstanceNonRecoverable() {
        // Setup.
        DeviceInfo.setIsDesktopForTesting(true);
        ChromeMultiInstancePersistentStore.sData = MultiInstanceData.getDefaultInstance();

        int instanceId = allocInstanceIndex(PASSED_ID_INVALID, mCurrentActivity);
        mMultiInstanceManager.initialize(instanceId, TASK_ID_56, SupportedProfileType.MIXED);
        ChromeMultiInstancePersistentStore.writeTabCount(
                instanceId, /* normalTabCount= */ 0, /* incognitoTabCount= */ 0);
        ChromeMultiInstancePersistentStore.writeSessionStartupPolicy(
                SessionStartupPolicy.RESTORE_ALL);

        assertTrue(
                "Instance should be recoverable initially.",
                ChromeMultiInstancePersistentStore.readCrashRecoveryData().stream()
                        .anyMatch(info -> info.windowId == instanceId));

        mCurrentActivity.finish();

        // Act.
        mMultiInstanceManager.onDestroy();

        // Verify.
        assertFalse(
                "Instance should not be recoverable after onDestroy() when it has no normal tabs.",
                ChromeMultiInstancePersistentStore.readCrashRecoveryData().stream()
                        .anyMatch(info -> info.windowId == instanceId));

        ChromeMultiInstancePersistentStore.sData = null;
    }

    @Test
    public void
            testOnDestroy_whenFinishing_restoreAll_startupPrefIsNewTab_makesInstanceNonRecoverable() {
        // Setup.
        DeviceInfo.setIsDesktopForTesting(true);
        ChromeMultiInstancePersistentStore.sData = MultiInstanceData.getDefaultInstance();

        int instanceId = allocInstanceIndex(PASSED_ID_INVALID, mCurrentActivity);
        mMultiInstanceManager.initialize(instanceId, TASK_ID_56, SupportedProfileType.MIXED);
        ChromeMultiInstancePersistentStore.writeRestoreOnStartupPrefValue(
                SessionStartupPref.NEW_TAB);
        TabbedStartupWindowPolicyDelegate.getInstance()
                .maybeSaveSessionStateOnTermination(SessionStartupPolicy.RESTORE_ALL);

        assertTrue(
                "Instance should be recoverable initially.",
                ChromeMultiInstancePersistentStore.readCrashRecoveryData().stream()
                        .anyMatch(info -> info.windowId == instanceId));

        mCurrentActivity.finish();

        // Act.
        mMultiInstanceManager.onDestroy();

        // Verify.
        assertFalse(
                "Instance should not be recoverable after onDestroy() when startup pref is"
                        + " NEW_TAB.",
                ChromeMultiInstancePersistentStore.readCrashRecoveryData().stream()
                        .anyMatch(info -> info.windowId == instanceId));

        ChromeMultiInstancePersistentStore.sData = null;
    }

    @Test
    public void testOnStopWithNative_whenFinishing_makesInstanceNonRecoverable() {
        // Setup sData so that isRecoverable is supported.
        ChromeMultiInstancePersistentStore.sData = MultiInstanceData.getDefaultInstance();

        int instanceId = allocInstanceIndex(PASSED_ID_INVALID, mCurrentActivity);
        mMultiInstanceManager.initialize(instanceId, TASK_ID_56, SupportedProfileType.MIXED);

        assertTrue(
                "Instance should be recoverable initially.",
                ChromeMultiInstancePersistentStore.readCrashRecoveryData().stream()
                        .anyMatch(info -> info.windowId == instanceId));

        // Mark activity as finishing.
        mCurrentActivity.finish();

        // Call onStopWithNative.
        mMultiInstanceManager.onStopWithNative();

        // Verify isRecoverable is cleared.
        assertFalse(
                "Instance should not be recoverable after onStopWithNative() when finishing.",
                ChromeMultiInstancePersistentStore.readCrashRecoveryData().stream()
                        .anyMatch(info -> info.windowId == instanceId));

        ChromeMultiInstancePersistentStore.sData = null;
    }

    @Test
    public void testOnStopWithNative_whenFinishing_restoreAll_keepsInstanceRecoverable() {
        // Setup.
        DeviceInfo.setIsDesktopForTesting(true);
        ChromeMultiInstancePersistentStore.sData = MultiInstanceData.getDefaultInstance();

        int instanceId = allocInstanceIndex(PASSED_ID_INVALID, mCurrentActivity);
        mMultiInstanceManager.initialize(instanceId, TASK_ID_56, SupportedProfileType.MIXED);
        ChromeMultiInstancePersistentStore.writeTabCount(
                instanceId, /* normalTabCount= */ 1, /* incognitoTabCount= */ 0);
        ChromeMultiInstancePersistentStore.writeSessionStartupPolicy(
                SessionStartupPolicy.RESTORE_ALL);

        assertTrue(
                "Instance should be recoverable initially.",
                ChromeMultiInstancePersistentStore.readCrashRecoveryData().stream()
                        .anyMatch(info -> info.windowId == instanceId));

        mCurrentActivity.finish();

        // Act.
        mMultiInstanceManager.onStopWithNative();

        // Verify.
        assertTrue(
                "Instance should still be recoverable after onStopWithNative() when RESTORE_ALL"
                        + " policy is set.",
                ChromeMultiInstancePersistentStore.readCrashRecoveryData().stream()
                        .anyMatch(info -> info.windowId == instanceId));

        ChromeMultiInstancePersistentStore.sData = null;
    }

    @Test
    public void
            testOnStopWithNative_whenFinishing_restoreAll_noNormalTabs_makesInstanceNonRecoverable() {
        // Setup.
        DeviceInfo.setIsDesktopForTesting(true);
        ChromeMultiInstancePersistentStore.sData = MultiInstanceData.getDefaultInstance();

        int instanceId = allocInstanceIndex(PASSED_ID_INVALID, mCurrentActivity);
        mMultiInstanceManager.initialize(instanceId, TASK_ID_56, SupportedProfileType.MIXED);
        ChromeMultiInstancePersistentStore.writeTabCount(
                instanceId, /* normalTabCount= */ 0, /* incognitoTabCount= */ 0);
        ChromeMultiInstancePersistentStore.writeSessionStartupPolicy(
                SessionStartupPolicy.RESTORE_ALL);

        assertTrue(
                "Instance should be recoverable initially.",
                ChromeMultiInstancePersistentStore.readCrashRecoveryData().stream()
                        .anyMatch(info -> info.windowId == instanceId));

        mCurrentActivity.finish();

        // Act.
        mMultiInstanceManager.onStopWithNative();

        // Verify.
        assertFalse(
                "Instance should not be recoverable after onStopWithNative() when it has no normal"
                        + " tabs.",
                ChromeMultiInstancePersistentStore.readCrashRecoveryData().stream()
                        .anyMatch(info -> info.windowId == instanceId));

        ChromeMultiInstancePersistentStore.sData = null;
    }

    @Test
    public void
            testOnStopWithNative_whenFinishing_restoreAll_startupPrefIsNewTab_makesInstanceNonRecoverable() {
        // Setup.
        DeviceInfo.setIsDesktopForTesting(true);
        ChromeMultiInstancePersistentStore.sData = MultiInstanceData.getDefaultInstance();

        int instanceId = allocInstanceIndex(PASSED_ID_INVALID, mCurrentActivity);
        mMultiInstanceManager.initialize(instanceId, TASK_ID_56, SupportedProfileType.MIXED);
        ChromeMultiInstancePersistentStore.writeRestoreOnStartupPrefValue(
                SessionStartupPref.NEW_TAB);
        TabbedStartupWindowPolicyDelegate.getInstance()
                .maybeSaveSessionStateOnTermination(SessionStartupPolicy.RESTORE_ALL);

        assertTrue(
                "Instance should be recoverable initially.",
                ChromeMultiInstancePersistentStore.readCrashRecoveryData().stream()
                        .anyMatch(info -> info.windowId == instanceId));

        mCurrentActivity.finish();

        // Act.
        mMultiInstanceManager.onStopWithNative();

        // Verify.
        assertFalse(
                "Instance should not be recoverable after onStopWithNative() when startup pref is"
                        + " NEW_TAB.",
                ChromeMultiInstancePersistentStore.readCrashRecoveryData().stream()
                        .anyMatch(info -> info.windowId == instanceId));

        ChromeMultiInstancePersistentStore.sData = null;
    }

    @Test
    public void testCloseWindow_makesInstanceNonRecoverable() {
        // Setup sData.
        ChromeMultiInstancePersistentStore.sData = MultiInstanceData.getDefaultInstance();

        int instanceId = allocInstanceIndex(PASSED_ID_INVALID, mCurrentActivity);
        mMultiInstanceManager.initialize(instanceId, TASK_ID_56, SupportedProfileType.MIXED);

        assertTrue(
                "Instance should be recoverable initially.",
                ChromeMultiInstancePersistentStore.readCrashRecoveryData().stream()
                        .anyMatch(info -> info.windowId == instanceId));

        // Call closeWindows with WINDOW_MANAGER source so it's not permanently deleted.
        mMultiInstanceManager.closeWindows(
                Collections.singletonList(instanceId), CloseWindowAppSource.WINDOW_MANAGER);

        // Verify marked for deletion.
        assertTrue(
                "Instance should be marked for deletion.",
                ChromeMultiInstancePersistentStore.readMarkedForDeletion(instanceId));

        // Verify isRecoverable is cleared.
        assertFalse(
                "Instance should not be recoverable after being marked for deletion.",
                ChromeMultiInstancePersistentStore.readCrashRecoveryData().stream()
                        .anyMatch(info -> info.windowId == instanceId));

        ChromeMultiInstancePersistentStore.sData = null;
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testInitializeAndAllocInstanceId_DeduplicatesAppTaskIpcs() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        MultiWindowUtils.setMaxInstancesForTesting(5);
        MultiWindowUtils.setAppTaskIdsForTesting(null);
        List<AppTask> appTasks = setupActivityManagerAppTasks(mTabbedActivityTask62);
        var manager = createTestMultiInstanceManager(mTabbedActivityTask62);
        MultiWindowUtils.setAppTaskIdsForTesting(null);
        ApplicationStatus.onStateChangeForTesting(mTabbedActivityTask62, ActivityState.CREATED);
        clearInvocations(mActivityManager, appTasks.get(0));

        AllocatedIdInfo idInfo =
                manager.allocInstanceId(
                        PASSED_ID_INVALID,
                        TASK_ID_62,
                        /* preferNew= */ true,
                        /* isIncognitoIntent= */ false);
        assertEquals(0, idInfo.instanceId);

        // allocInstanceId(preferNew=true) should call getAppTasks() once in
        // removeInvalidInstanceData() and reuse the result across
        // finishExcessRunningActivities(), isWithinInstanceLimit(), and logNewInstanceId().
        verify(mActivityManager, times(1)).getAppTasks();
        verify(appTasks.get(0), times(1)).getTaskInfo();

        clearInvocations(mActivityManager, appTasks.get(0));
        manager.initialize(0, TASK_ID_62, SupportedProfileType.REGULAR);

        // With only running tabbed activities persisted, LiveTaskLookup skips getAppTasks().
        verify(mActivityManager, never()).getAppTasks();
        verify(appTasks.get(0), never()).getTaskInfo();

        // A non-running 0-normal-tab OFF_THE_RECORD instance forces all three histogram queries
        // across both helpers to check liveness, sharing a single getAppTasks() IPC.
        MultiWindowTestUtils.createPersistedInstanceWithoutAppTaskCache(INSTANCE_ID_1, TASK_ID_57);
        ChromeMultiInstancePersistentStore.writeProfileType(
                INSTANCE_ID_1, SupportedProfileType.OFF_THE_RECORD);
        var secondManager = createTestMultiInstanceManager(mTabbedActivityTask63);
        MultiWindowUtils.setAppTaskIdsForTesting(null);
        ApplicationStatus.onStateChangeForTesting(mTabbedActivityTask63, ActivityState.CREATED);
        clearInvocations(mActivityManager, appTasks.get(0));

        secondManager.initialize(INSTANCE_ID_2, TASK_ID_63, SupportedProfileType.REGULAR);

        verify(mActivityManager, times(1)).getAppTasks();
        verify(appTasks.get(0), times(1)).getTaskInfo();
    }

    @Test
    public void testOnTopResumedActivityChanged_beforeInitialize_doesNotWriteLastAccessedTime() {
        mMultiInstanceManager.onTopResumedActivityChanged(true);
        assertFalse(
                ChromeMultiInstancePersistentStore.readAllInstanceIds()
                        .contains(MultiInstanceManager.INVALID_WINDOW_ID));
    }

    @Test
    public void testInstanceCountMetricsRecordedOnUiThread() {
        assertEquals(0, ChromeMultiInstancePersistentStore.readMaxCountHistogramStartTime());

        mMultiInstanceManager.onActivityStateChange(mCurrentActivity, ActivityState.RESUMED);
        // The store asserts that it is written on the UI thread.
        RobolectricUtil.runAllBackgroundAndUi();
        assertNotEquals(0, ChromeMultiInstancePersistentStore.readMaxCountHistogramStartTime());
    }

    @Test
    public void testInitialize_clearsPriorClosureTime() {
        // Allocate an instance that already has a persisted closureTime from a previous closure.
        int instanceId = allocInstanceIndex(PASSED_ID_INVALID, mCurrentActivity);
        ChromeMultiInstancePersistentStore.writeClosureTime(instanceId, /* closureTime= */ 5000L);
        assertEquals(5000L, ChromeMultiInstancePersistentStore.readClosureTime(instanceId));

        // Initialize the manager for the restored instance.
        mMultiInstanceManager.initialize(instanceId, TASK_ID_56, SupportedProfileType.MIXED);

        // Verify that initialize() clears the stale closureTime.
        assertEquals(0, ChromeMultiInstancePersistentStore.readClosureTime(instanceId));
    }

    @Test
    public void testHandleMenuOrKeyboardAction_newIncognitoWindow_recordsUserAction() {
        when(mTabModelOrchestrator.getTabModelSelector()).thenReturn(mTabModelSelector);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mNormalTabModel);
        when(mProfile.getOrCreatePrimaryOtrProfile()).thenReturn(mIncognitoProfile);
        when(mIncognitoProfile.isPrimaryOtrProfile()).thenReturn(true);
        var userActionTester = new UserActionTester();
        try {
            // Incognito disabled should not record even when invoked from the menu.
            IncognitoUtils.setEnabledForTesting(false);
            assertTrue(
                    mMultiInstanceManager.handleMenuOrKeyboardAction(
                            R.id.new_incognito_window_menu_id, /* fromMenu= */ true));
            assertEquals(0, userActionTester.getActionCount("MobileMenuNewIncognitoWindow"));

            // Null profile should not record even when invoked from the menu.
            IncognitoUtils.setEnabledForTesting(true);
            when(mNormalTabModel.getProfile()).thenReturn(null);
            assertTrue(
                    mMultiInstanceManager.handleMenuOrKeyboardAction(
                            R.id.new_incognito_window_menu_id, /* fromMenu= */ true));
            assertEquals(0, userActionTester.getActionCount("MobileMenuNewIncognitoWindow"));

            // Keyboard shortcut (fromMenu = false) should not record the menu action.
            when(mNormalTabModel.getProfile()).thenReturn(mProfile);
            assertTrue(
                    mMultiInstanceManager.handleMenuOrKeyboardAction(
                            R.id.new_incognito_window_menu_id, /* fromMenu= */ false));
            assertEquals(0, userActionTester.getActionCount("MobileMenuNewIncognitoWindow"));

            // Menu action with incognito enabled records MobileMenuNewIncognitoWindow once.
            assertTrue(
                    mMultiInstanceManager.handleMenuOrKeyboardAction(
                            R.id.new_incognito_window_menu_id, /* fromMenu= */ true));
            assertEquals(1, userActionTester.getActionCount("MobileMenuNewIncognitoWindow"));
        } finally {
            userActionTester.tearDown();
        }
    }

    private TestActivity createActivity(int taskId) {
        TestActivity activity = Robolectric.buildActivity(TestActivity.class).get();
        activity.mTaskId = taskId;
        activity.mFinishedActivitiesSink = mFinishedActivities;
        ShadowContextImpl shadowContext = Shadow.extract(activity.getBaseContext());
        shadowContext.setSystemService(Context.ACTIVITY_SERVICE, mActivityManager);
        return activity;
    }

    private TestChromeTabbedActivity createTabbedActivity(int taskId) {
        TestChromeTabbedActivity activity =
                Robolectric.buildActivity(TestChromeTabbedActivity.class).get();
        activity.setTaskId(taskId);
        ShadowContextImpl shadowContext = Shadow.extract(activity.getBaseContext());
        shadowContext.setSystemService(Context.ACTIVITY_SERVICE, mActivityManager);
        return activity;
    }

    private static boolean isTabbedTaskClosed(int taskId) {
        MultiInstanceOrchestratorImpl orchestrator =
                MultiInstanceOrchestratorImpl.getInstanceIfCreated();
        return orchestrator != null && orchestrator.isTabbedTaskClosedForTesting(taskId);
    }

    private TestMultiInstanceManagerApi31 setupInstanceOmittedFromAppTasks(
            int instanceId, Activity activity) {
        var manager = createTestMultiInstanceManager(mCurrentActivity);
        MultiWindowUtils.setAppTaskIdsForTesting(null);
        ApplicationStatus.onStateChangeForTesting(mCurrentActivity, ActivityState.CREATED);
        ApplicationStatus.onStateChangeForTesting(activity, ActivityState.CREATED);
        setupActivityManagerAppTasks(mCurrentActivity);

        ChromeMultiInstancePersistentStore.writeLastAccessedTime(instanceId);
        ChromeMultiInstancePersistentStore.writeTaskId(instanceId, activity.getTaskId());
        ChromeMultiInstancePersistentStore.writeActiveTabUrl(instanceId, URL1.getSpec());
        ChromeMultiInstancePersistentStore.writeActiveTabTitle(instanceId, TITLE1);
        ChromeMultiInstancePersistentStore.writeProfileType(
                instanceId, SupportedProfileType.REGULAR);
        ChromeMultiInstancePersistentStore.writeTabCount(
                instanceId, /* normalTabCount= */ 1, /* incognitoTabCount= */ 0);
        MultiWindowUtils.setActivityByWindowIdForTesting(instanceId, activity);
        return manager;
    }

    private static void putZeroTimestampInstance(int instanceId, String activeTabUrl) {
        ChromeMultiInstancePersistentStore.sData =
                ChromeMultiInstancePersistentStore.sData.toBuilder()
                        .putInstances(
                                instanceId,
                                InstanceData.newBuilder()
                                        .setActiveTabUrl(activeTabUrl)
                                        .setActiveTabTitle("")
                                        .setProfileType(SupportedProfileType.REGULAR)
                                        .setNormalTabCount(2)
                                        .build())
                        .build();
    }
}
