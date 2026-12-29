// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static androidx.test.espresso.matcher.ViewMatchers.assertThat;

import static org.hamcrest.CoreMatchers.equalTo;
import static org.hamcrest.CoreMatchers.instanceOf;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.ArgumentMatchers.argThat;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isA;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.ArgumentMatchers.same;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.reset;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.tabmodel.TabGroupTitleUtils.UNSET_TAB_GROUP_TITLE;
import static org.chromium.chrome.browser.tasks.tab_management.MessageCardViewProperties.DESCRIPTION_TEXT;
import static org.chromium.chrome.browser.tasks.tab_management.MessageCardViewProperties.MESSAGE_SERVICE_ACTION_PROVIDER;
import static org.chromium.chrome.browser.tasks.tab_management.MessageCardViewProperties.MESSAGE_SERVICE_DISMISS_ACTION_PROVIDER;
import static org.chromium.chrome.browser.tasks.tab_management.TabGridDialogProperties.SUPPRESS_ACCESSIBILITY;
import static org.chromium.components.data_sharing.SharedGroupTestHelper.COLLABORATION_ID1;
import static org.chromium.components.data_sharing.SharedGroupTestHelper.EMAIL1;
import static org.chromium.components.data_sharing.SharedGroupTestHelper.EMAIL2;
import static org.chromium.components.data_sharing.SharedGroupTestHelper.GAIA_ID1;
import static org.chromium.components.data_sharing.SharedGroupTestHelper.GAIA_ID2;
import static org.chromium.components.data_sharing.SharedGroupTestHelper.GROUP_MEMBER1;
import static org.chromium.components.data_sharing.SharedGroupTestHelper.GROUP_MEMBER2;

import android.app.Activity;
import android.graphics.Rect;
import android.os.SystemClock;
import android.text.Editable;
import android.text.TextWatcher;
import android.view.MotionEvent;
import android.view.View;
import android.widget.EditText;

import androidx.annotation.IdRes;
import androidx.annotation.StringRes;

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
import org.robolectric.Robolectric;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.CallbackUtils;
import org.chromium.base.ContextUtils;
import org.chromium.base.FeatureOverrides;
import org.chromium.base.UserDataHost;
import org.chromium.base.supplier.LazyOneshotSupplier;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.bookmarks.BookmarkModel;
import org.chromium.chrome.browser.bookmarks.TabBookmarker;
import org.chromium.chrome.browser.collaboration.CollaborationServiceFactory;
import org.chromium.chrome.browser.collaboration.messaging.MessagingBackendServiceFactory;
import org.chromium.chrome.browser.data_sharing.DataSharingServiceFactory;
import org.chromium.chrome.browser.data_sharing.DataSharingTabManager;
import org.chromium.chrome.browser.data_sharing.ui.shared_image_tiles.SharedImageTilesCoordinator;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.feedback.FeedbackPolicyManager;
import org.chromium.chrome.browser.feedback.HelpAndFeedbackLauncher;
import org.chromium.chrome.browser.feedback.HelpAndFeedbackLauncherFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestrator;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabRestoreEntryId;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeatures;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeaturesJni;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tab_ui.RecyclerViewPosition;
import org.chromium.chrome.browser.tabmodel.TabClosingSource;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabGroupObserver;
import org.chromium.chrome.browser.tabmodel.TabGroupTitleUtils;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.chrome.browser.tabmodel.TabRemover;
import org.chromium.chrome.browser.tabmodel.TabUiUnitTestUtils;
import org.chromium.chrome.browser.tabmodel.undo.UndoBarCallbackHost;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot.ClosedTab;
import org.chromium.chrome.browser.tasks.tab_management.TabGridItemLongPressOrchestrator.CancelLongPressTabItemEventListener;
import org.chromium.chrome.browser.tasks.tab_management.TabSwitcherMessageManager.MessageType;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.browser_ui.desktop_windowing.AppHeaderState;
import org.chromium.components.browser_ui.desktop_windowing.DesktopWindowStateManager;
import org.chromium.components.browser_ui.util.motion.MotionEventTestUtils;
import org.chromium.components.browser_ui.widget.list_view.FakeListViewTouchTracker;
import org.chromium.components.browser_ui.widget.list_view.ListViewTouchTracker;
import org.chromium.components.collaboration.CollaborationService;
import org.chromium.components.collaboration.ServiceStatus;
import org.chromium.components.collaboration.messaging.CollaborationEvent;
import org.chromium.components.collaboration.messaging.MessageAttribution;
import org.chromium.components.collaboration.messaging.MessagingBackendService;
import org.chromium.components.collaboration.messaging.PersistentMessage;
import org.chromium.components.collaboration.messaging.PersistentNotificationType;
import org.chromium.components.collaboration.messaging.TabGroupMessageMetadata;
import org.chromium.components.collaboration.messaging.TabMessageMetadata;
import org.chromium.components.data_sharing.DataSharingService;
import org.chromium.components.data_sharing.DataSharingUIDelegate;
import org.chromium.components.data_sharing.GroupData;
import org.chromium.components.data_sharing.GroupMember;
import org.chromium.components.data_sharing.SharedGroupTestHelper;
import org.chromium.components.data_sharing.member_role.MemberRole;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.tab_group_sync.EitherId.EitherGroupId;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.concurrent.TimeUnit;
import java.util.function.Supplier;

/** Tests for {@link TabGridDialogMediator}. */
@SuppressWarnings("ArraysAsListWithZeroOrOneArgument")
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.DATA_SHARING)
public class TabGridDialogMediatorUnitTest {
    private static final String TAB1_TITLE = "Tab1";
    private static final String TAB2_TITLE = "Tab2";
    private static final String TAB3_TITLE = "Tab3";
    private static final String DIALOG_TITLE1 = "1 tab";
    private static final String DIALOG_TITLE2 = "2 tabs";
    private static final String CUSTOMIZED_DIALOG_TITLE = "Cool Tabs";
    private static final String GROUP_TITLE = "My Group";
    private static final int COLOR_2 = 1;
    private static final int COLOR_3 = 2;
    private static final int TAB1_ID = 456;
    private static final int TAB2_ID = 789;
    private static final int TAB3_ID = 123;
    private static final int POSITION1 = 0;
    private static final int POSITION2 = 1;
    private static final TabGroupId TAB_GROUP_ID = TabGroupId.generateNew();
    private static final LocalTabGroupId LOCAL_TAB_GROUP_ID = new LocalTabGroupId(TAB_GROUP_ID);
    private static final EitherGroupId EITHER_LOCAL_TAB_GROUP_ID =
            EitherGroupId.createLocalId(LOCAL_TAB_GROUP_ID);

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Profile mProfile;
    @Mock private TabGroupSyncFeatures.Natives mTabGroupSyncFeaturesJniMock;
    @Mock private TabGridDialogMediator.DialogController mDialogController;
    @Mock private TabCreator mTabCreator;
    @Mock private TabGridDialogMediator.AnimationSourceViewProvider mAnimationSourceViewProvider;
    @Mock private TabModel mTabModel;
    @Mock private TabModel mNewTabModel;
    @Mock private TabRemover mTabRemover;
    @Mock private TabListEditorCoordinator.TabListEditorController mTabListEditorController;
    @Mock private Editable mEditable;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private Supplier<RecyclerViewPosition> mRecyclerViewPositionSupplier;
    @Mock private DataSharingTabManager mDataSharingTabManager;
    @Mock private Runnable mShowColorPickerPopupRunnable;
    @Mock private Runnable mCleanupRunnable;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private IdentityServicesProvider mIdentityServicesProvider;
    @Mock private IdentityManager mIdentityManager;
    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private TabGroupUiActionHandler mTabGroupUiActionHandler;
    @Mock private DataSharingService mDataSharingService;
    @Mock private DataSharingUIDelegate mDataSharingUiDelegate;
    @Mock private CollaborationService mCollaborationService;
    @Mock private ServiceStatus mServiceStatus;
    @Mock private MessagingBackendService mMessagingBackendService;
    @Mock private SharedImageTilesCoordinator mSharedImageTilesCoordinator;
    @Mock private DesktopWindowStateManager mDesktopWindowStateManager;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private Tracker mTracker;
    @Mock private HelpAndFeedbackLauncher mHelpAndFeedbackLauncher;
    @Mock private FeedbackPolicyManager mFeedbackPolicyManager;
    @Mock private Supplier<ShareDelegate> mShareDelegateSupplier;
    @Mock private BookmarkModel mBookmarkModel;
    @Mock private TabGridContextMenuCoordinator mTabGridContextMenuCoordinator;
    @Mock private MultiInstanceOrchestrator mMultiInstanceOrchestrator;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private KeyboardVisibilityDelegate mKeyboardVisibilityDelegate;

    private final View mView = new View(ContextUtils.getApplicationContext());
    private final EditText mTitleTextView = new EditText(ContextUtils.getApplicationContext());
    private final View mCardView = new View(ContextUtils.getApplicationContext());

    @Captor private ArgumentCaptor<TabModelObserver> mTabModelObserverCaptor;
    @Captor private ArgumentCaptor<TabGroupObserver> mTabGroupObserverCaptor;
    @Captor private ArgumentCaptor<PropertyModel> mCollaborationActivityMessageCardCaptor;
    @Captor private ArgumentCaptor<DataSharingService.Observer> mSharingObserverCaptor;
    @Captor private ArgumentCaptor<PropertyModel> mMessageCardModelCaptor;
    @Captor private ArgumentCaptor<DataSharingService.Observer> mDataSharingServiceObserverCaptor;

    @Captor
    private ArgumentCaptor<MessagingBackendService.PersistentMessageObserver>
            mPersistentMessageObserverCaptor;

    @Captor private ArgumentCaptor<BottomSheetObserver> mBottomSheetObserverCaptor;

    @Captor private ArgumentCaptor<List<TabListEditorAction>> mTabListEditorActionListCaptor;
    @Captor private ArgumentCaptor<Snackbar> mSnackbarCaptor;

    private final MonotonicObservableSupplier<TabBookmarker> mTabBookmarkerSupplier =
            ObservableSuppliers.alwaysNull();
    private final SettableMonotonicObservableSupplier<TabModel> mCurrentTabModelSupplier =
            ObservableSuppliers.createMonotonic();
    private final SettableNullableObservableSupplier<Tab> mCurrentTabSupplier =
            ObservableSuppliers.createNullable();
    private final List<UndoClosureSnapshot> mDispatchedSnapshots = new ArrayList<>();

    private UserActionTester mActionTester;
    private UserDataHost mTabModelUserDataHost;
    private Tab mTab1;
    private Tab mTab2;
    private Activity mActivity;
    private PropertyModel mModel;
    private TabGridDialogMediator mMediator;

    @Before
    public void setUp() {
        mActionTester = new UserActionTester();

        MultiInstanceOrchestratorFactory.setInstanceForTesting(mMultiInstanceOrchestrator);
        TabGroupSyncFeaturesJni.setInstanceForTesting(mTabGroupSyncFeaturesJniMock);
        BookmarkModel.setInstanceForTesting(mBookmarkModel);
        when(mTabGroupSyncFeaturesJniMock.isTabGroupSyncEnabled(mProfile)).thenReturn(true);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mProfile.isNativeInitialized()).thenReturn(true);
        IdentityServicesProvider.setInstanceForTests(mIdentityServicesProvider);
        when(mIdentityServicesProvider.getIdentityManager(any())).thenReturn(mIdentityManager);
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        DataSharingServiceFactory.setForTesting(mDataSharingService);
        when(mDataSharingService.getUiDelegate()).thenReturn(mDataSharingUiDelegate);
        CollaborationServiceFactory.setForTesting(mCollaborationService);
        when(mServiceStatus.isAllowedToJoin()).thenReturn(true);
        when(mServiceStatus.isAllowedToCreate()).thenReturn(true);
        when(mCollaborationService.getServiceStatus()).thenReturn(mServiceStatus);
        MessagingBackendServiceFactory.setForTesting(mMessagingBackendService);
        mockPersistentMessages(/* added= */ 1, /* navigated= */ 2, /* removed= */ 4);
        TrackerFactory.setTrackerForTests(mTracker);

        HelpAndFeedbackLauncherFactory.setInstanceForTesting(mHelpAndFeedbackLauncher);
        when(mFeedbackPolicyManager.isUserFeedbackAllowed()).thenReturn(true);
        FeedbackPolicyManager.setInstanceForTesting(mFeedbackPolicyManager);

        mTab1 = prepareTab(TAB1_ID, TAB1_TITLE);
        mTab2 = prepareTab(TAB2_ID, TAB2_TITLE);

        mTabModelUserDataHost = new UserDataHost();
        when(mTabModel.getUserDataHost()).thenReturn(mTabModelUserDataHost);
        mCurrentTabModelSupplier.set(mTabModel);
        when(mTabModel.getProfile()).thenReturn(mProfile);
        when(mTabModel.isOffTheRecord()).thenReturn(false);
        when(mTabModel.getTabRemover()).thenReturn(mTabRemover);
        when(mTabModel.getTabCreator()).thenReturn(mTabCreator);
        mockTabsInGroup(TAB_GROUP_ID, new ArrayList<>(Arrays.asList(mTab2)));
        when(mTabModel.getCurrentTabSupplier()).thenReturn(mCurrentTabSupplier);
        when(mTabModel.index()).thenReturn(POSITION1);
        when(mTabModel.getCount()).thenReturn(2);
        when(mTabModel.getTabAt(POSITION1)).thenReturn(mTab1);
        when(mTabModel.getTabAt(POSITION2)).thenReturn(mTab2);
        when(mTabModel.getTabById(TAB1_ID)).thenReturn(mTab1);
        when(mTabModel.getTabById(TAB2_ID)).thenReturn(mTab2);
        when(mTabModel.indexOf(mTab1)).thenReturn(POSITION1);
        when(mTabModel.indexOf(mTab2)).thenReturn(POSITION2);
        doNothing().when(mTabModel).addObserver(mTabModelObserverCaptor.capture());
        doNothing().when(mTabModel).addTabGroupObserver(mTabGroupObserverCaptor.capture());
        when(mAnimationSourceViewProvider.getAnimationSourceViewForTabGroup(any()))
                .thenReturn(mView);
        when(mEditable.toString()).thenReturn(CUSTOMIZED_DIALOG_TITLE);
        when(mRecyclerViewPositionSupplier.get()).thenReturn(null);
        when(mTabModel.getTabGroupTitle(any(TabGroupId.class))).thenReturn(UNSET_TAB_GROUP_TITLE);
        when(mSnackbarManager.canShowSnackbar()).thenReturn(true);

        mActivity = Robolectric.buildActivity(TestActivity.class).get();
        when(mWindowAndroid.getKeyboardDelegate()).thenReturn(mKeyboardVisibilityDelegate);
        mModel = spy(new PropertyModel(TabGridDialogProperties.ALL_KEYS));
        remakeMediator(
                /* componentId= */ TabComponentId.TAB_GRID_DIALOG_IN_SWITCHER,
                /* withAnimSource= */ true);

        mMediator.initWithNative(LazyOneshotSupplier.fromValue(mTabListEditorController));
        assertThat(mTabModelObserverCaptor.getAllValues().isEmpty(), equalTo(false));
        assertThat(mTabGroupObserverCaptor.getAllValues().isEmpty(), equalTo(false));
        assertTrue(UndoBarCallbackHost.hasCallbacks(mTabModel));
    }

    @After
    public void tearDown() {
        for (UndoClosureSnapshot snapshot : mDispatchedSnapshots) {
            snapshot.cancelCleanup();
        }
        mTabModelUserDataHost.destroy();
        mActionTester.tearDown();
    }

    @Test
    public void setupListenersAndObservers() {
        // These listeners and observers should be setup when the mediator is created.
        assertThat(
                mModel.get(TabGridDialogProperties.COLLAPSE_CLICK_LISTENER),
                instanceOf(View.OnClickListener.class));
        assertThat(
                mModel.get(TabGridDialogProperties.ADD_CLICK_LISTENER),
                instanceOf(View.OnClickListener.class));
    }

    @Test
    public void setupShareListeners() {
        resetForDataSharing(/* isShared= */ true, GROUP_MEMBER1);

        mModel.get(TabGridDialogProperties.SHARE_BUTTON_CLICK_LISTENER).onClick(null);
        verify(mDataSharingTabManager)
                .createOrManageFlow(eq(EITHER_LOCAL_TAB_GROUP_ID), anyInt(), any());

        mModel.get(TabGridDialogProperties.SHARE_IMAGE_TILES_CLICK_LISTENER).onClick(null);
        verify(mDataSharingTabManager, times(2))
                .createOrManageFlow(eq(EITHER_LOCAL_TAB_GROUP_ID), anyInt(), any());

        mModel.get(TabGridDialogProperties.SEND_FEEDBACK_RUNNABLE).run();
        ArgumentCaptor<String> categoryCaptor = ArgumentCaptor.forClass(String.class);
        verify(mHelpAndFeedbackLauncher)
                .showFeedback(eq(mActivity), isNull(), categoryCaptor.capture());
        assertTrue(
                categoryCaptor
                        .getValue()
                        .contains(TabGridDialogMediator.SHARE_FEEDBACK_CATEGORY_SUFFIX));
        assertEquals(1, mActionTester.getActionCount("TabGridDialog.SendFeedback"));
    }

    @Test
    public void setupTabGroupTitleEdit() {
        // Setup editable title.
        assertThat(
                mMediator.getKeyboardVisibilityListenerForTesting(),
                instanceOf(KeyboardVisibilityDelegate.KeyboardVisibilityListener.class));
        assertThat(
                mModel.get(TabGridDialogProperties.TITLE_TEXT_WATCHER),
                instanceOf(TextWatcher.class));
        assertThat(
                mModel.get(TabGridDialogProperties.TITLE_TEXT_ON_FOCUS_LISTENER),
                instanceOf(View.OnFocusChangeListener.class));
    }

    @Test
    public void setupTabListEditor() {
        // Setup selection editor for multiple items.
        assertThat(
                mModel.get(TabGridDialogProperties.MENU_CLICK_LISTENER),
                instanceOf(View.OnClickListener.class));

        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        mMediator.onToolbarMenuItemClick(
                R.id.select_tabs,
                TAB_GROUP_ID,
                /* collaborationId= */ null,
                /* listViewTouchTracker= */ null);
        verify(mTabListEditorController)
                .configureToolbarWithMenuItems(mTabListEditorActionListCaptor.capture());
        verify(mRecyclerViewPositionSupplier, times(1)).get();
        verify(mTabListEditorController).show(any(), eq(new ArrayList<>()), eq(null));
        List<TabListEditorAction> actions = mTabListEditorActionListCaptor.getValue();
        assertThat(actions.get(0), instanceOf(TabListEditorSelectionAction.class));
        assertThat(actions.get(1), instanceOf(TabListEditorCloseAction.class));
        assertThat(actions.get(2), instanceOf(TabListEditorUngroupAction.class));
    }

    @Test
    public void onClickAdd_HasCurrentTab() {
        createTabGroup(List.of(mTab1), TAB_GROUP_ID);
        // Mock that the animation source view is not null, and the dialog is showing.
        mModel.set(TabGridDialogProperties.ANIMATION_SOURCE_VIEW, mView);
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);

        View.OnClickListener listener = mModel.get(TabGridDialogProperties.ADD_CLICK_LISTENER);
        listener.onClick(mView);

        assertThat(mModel.get(TabGridDialogProperties.ANIMATION_SOURCE_VIEW), equalTo(null));
        assertFalse(mModel.get(TabGridDialogProperties.IS_DIALOG_VISIBLE));
        verify(mDialogController).prepareHiding();

        // Simulate the animation finishing.
        mModel.get(TabGridDialogProperties.VISIBILITY_LISTENER).finishedHidingDialogView();
        verify(mDialogController).resetWithListOfTabs(null);
        verify(mTabCreator)
                .createNewTab(
                        isA(LoadUrlParams.class), eq(TabLaunchType.FROM_TAB_GROUP_UI), eq(mTab1));
    }

    @Test
    public void onClickAdd_NoCurrentTab() {
        mMediator.setCurrentTabGroupIdForTesting(null);

        View.OnClickListener listener = mModel.get(TabGridDialogProperties.ADD_CLICK_LISTENER);
        listener.onClick(mView);

        verify(mTabCreator).launchNtp(anyInt());
        assertEquals(1, mActionTester.getActionCount("MobileNewTabOpened.TabGridDialogInSwitcher"));
    }

    @Test
    public void onClickCollapse() {
        // Show the group of {tab1, tab2} in dialog to trigger the set of scrim observer.
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        createTabGroup(tabGroup, TAB_GROUP_ID);
        assertTrue(mMediator.onReset(tabGroup));

        View.OnClickListener listener = mModel.get(TabGridDialogProperties.COLLAPSE_CLICK_LISTENER);
        listener.onClick(mView);

        assertFalse(mModel.get(TabGridDialogProperties.IS_DIALOG_VISIBLE));

        // Simulate the animation finishing.
        mModel.get(TabGridDialogProperties.VISIBILITY_LISTENER).finishedHidingDialogView();
        verify(mDialogController).resetWithListOfTabs(null);
    }

    @Test
    public void onClickScrim() {
        // Show the group of {tab1, tab2} in dialog to trigger the set of scrim observer.
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        createTabGroup(tabGroup, TAB_GROUP_ID);
        assertTrue(mMediator.onReset(tabGroup));

        Runnable scrimClickRunnable = mModel.get(TabGridDialogProperties.SCRIMVIEW_CLICK_RUNNABLE);
        scrimClickRunnable.run();

        assertFalse(mModel.get(TabGridDialogProperties.IS_DIALOG_VISIBLE));

        // Simulate the animation finishing.
        mModel.get(TabGridDialogProperties.VISIBILITY_LISTENER).finishedHidingDialogView();
        verify(mDialogController).resetWithListOfTabs(null);
    }

    @Test
    public void handleBackPress_DialogNotVisible() {
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, false);
        when(mTabListEditorController.isVisible()).thenReturn(false);

        assertFalse(mMediator.handleBackPress());
    }

    @Test
    @SuppressWarnings("DirectInvocationOnMock")
    public void onTitleTextChange_WithoutFocus() {
        TextWatcher textWatcher = mModel.get(TabGridDialogProperties.TITLE_TEXT_WATCHER);
        // Mock tab1 is the current tab for the dialog.
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        mModel.set(TabGridDialogProperties.HEADER_TITLE, TAB1_TITLE);
        assertThat(mEditable.toString(), equalTo(CUSTOMIZED_DIALOG_TITLE));

        textWatcher.afterTextChanged(mEditable);

        // mTabModel#setTabGroupTitle() should not react to text change when there is no
        // focus.
        verify(mTabModel, never()).setTabGroupTitle(any(), anyString());
        assertThat(mModel.get(TabGridDialogProperties.HEADER_TITLE), equalTo(TAB1_TITLE));
        assertThat(mMediator.getCurrentGroupModifiedTitleForTesting(), equalTo(null));
    }

    @Test
    @SuppressWarnings("DirectInvocationOnMock")
    public void onTitleTextChange_WithFocus() {
        TextWatcher textWatcher = mModel.get(TabGridDialogProperties.TITLE_TEXT_WATCHER);
        // Mock tab1 is the current tab for the dialog.
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        mModel.set(TabGridDialogProperties.HEADER_TITLE, TAB1_TITLE);
        assertThat(mEditable.toString(), equalTo(CUSTOMIZED_DIALOG_TITLE));

        // Focus on title TextView.
        View.OnFocusChangeListener listener =
                mModel.get(TabGridDialogProperties.TITLE_TEXT_ON_FOCUS_LISTENER);
        listener.onFocusChange(mTitleTextView, true);

        textWatcher.afterTextChanged(mEditable);

        assertThat(
                mMediator.getCurrentGroupModifiedTitleForTesting(),
                equalTo(CUSTOMIZED_DIALOG_TITLE));
    }

    @Test
    public void onTitleTextFocusChange() {
        View.OnFocusChangeListener listener =
                mModel.get(TabGridDialogProperties.TITLE_TEXT_ON_FOCUS_LISTENER);
        assertThat(mMediator.getIsUpdatingTitleForTesting(), equalTo(false));

        listener.onFocusChange(mTitleTextView, true);

        assertThat(mMediator.getIsUpdatingTitleForTesting(), equalTo(true));
        assertThat(mModel.get(TabGridDialogProperties.TITLE_CURSOR_VISIBILITY), equalTo(true));
    }

    @Test
    public void onKeyBoardObscuringChanged_StoreGroupTitle() {
        KeyboardVisibilityDelegate.KeyboardVisibilityListener keyboardVisibilityListener =
                mMediator.getKeyboardVisibilityListenerForTesting();
        TextWatcher textWatcher = mModel.get(TabGridDialogProperties.TITLE_TEXT_WATCHER);
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        mModel.set(TabGridDialogProperties.HEADER_TITLE, TAB1_TITLE);

        // Mock that tab1 is in a group.
        createTabGroup(new ArrayList<>(Arrays.asList(mTab1, mTab2)), TAB_GROUP_ID);

        // Mock that keyboard shows and group title is updated.
        keyboardVisibilityListener.keyboardObscuringChanged(true);
        View.OnFocusChangeListener onFocusChangeListener =
                mModel.get(TabGridDialogProperties.TITLE_TEXT_ON_FOCUS_LISTENER);
        onFocusChangeListener.onFocusChange(mTitleTextView, true);
        textWatcher.afterTextChanged(mEditable);
        assertThat(
                mMediator.getCurrentGroupModifiedTitleForTesting(),
                equalTo(CUSTOMIZED_DIALOG_TITLE));

        keyboardVisibilityListener.keyboardObscuringChanged(false);
        // The hide arrived within the settle window; it is confirmed once the window elapses.
        idlePastKeyboardShowSettleWindow();

        verify(mTabModel).setTabGroupTitle(eq(TAB_GROUP_ID), eq(CUSTOMIZED_DIALOG_TITLE));
        assertThat(
                mModel.get(TabGridDialogProperties.HEADER_TITLE), equalTo(CUSTOMIZED_DIALOG_TITLE));
    }

    @Test
    public void onKeyBoardObscuringChanged_StoreGroupTitle_SingleTab() {
        KeyboardVisibilityDelegate.KeyboardVisibilityListener keyboardVisibilityListener =
                mMediator.getKeyboardVisibilityListenerForTesting();
        TextWatcher textWatcher = mModel.get(TabGridDialogProperties.TITLE_TEXT_WATCHER);
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        mModel.set(TabGridDialogProperties.HEADER_TITLE, TAB1_TITLE);

        // Mock that tab1 is in a group.
        createTabGroup(new ArrayList<>(Arrays.asList(mTab1)), TAB_GROUP_ID);

        // Mock that keyboard shows and group title is updated.
        keyboardVisibilityListener.keyboardObscuringChanged(true);
        View.OnFocusChangeListener onFocusChangeListener =
                mModel.get(TabGridDialogProperties.TITLE_TEXT_ON_FOCUS_LISTENER);
        onFocusChangeListener.onFocusChange(mTitleTextView, true);
        textWatcher.afterTextChanged(mEditable);
        assertThat(
                mMediator.getCurrentGroupModifiedTitleForTesting(),
                equalTo(CUSTOMIZED_DIALOG_TITLE));

        keyboardVisibilityListener.keyboardObscuringChanged(false);
        // The hide arrived within the settle window; it is confirmed once the window elapses.
        idlePastKeyboardShowSettleWindow();

        verify(mTabModel).setTabGroupTitle(eq(TAB_GROUP_ID), eq(CUSTOMIZED_DIALOG_TITLE));
        assertThat(
                mModel.get(TabGridDialogProperties.HEADER_TITLE), equalTo(CUSTOMIZED_DIALOG_TITLE));
    }

    @Test
    public void onKeyBoardObscuringChanged_NoFocus_NotStoreGroupTitle() {
        KeyboardVisibilityDelegate.KeyboardVisibilityListener keyboardVisibilityListener =
                mMediator.getKeyboardVisibilityListenerForTesting();
        TextWatcher textWatcher = mModel.get(TabGridDialogProperties.TITLE_TEXT_WATCHER);
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        mModel.set(TabGridDialogProperties.HEADER_TITLE, TAB1_TITLE);

        // Mock that tab1 is in a group.
        createTabGroup(new ArrayList<>(Arrays.asList(mTab1, mTab2)), TAB_GROUP_ID);

        // Mock that keyboard shows but title edit text is not focused.
        keyboardVisibilityListener.keyboardObscuringChanged(true);
        textWatcher.afterTextChanged(mEditable);
        assertThat(mMediator.getIsUpdatingTitleForTesting(), equalTo(false));

        keyboardVisibilityListener.keyboardObscuringChanged(false);

        verify(mTabModel, never()).setTabGroupTitle(any(), anyString());
        assertThat(mModel.get(TabGridDialogProperties.HEADER_TITLE), equalTo(TAB1_TITLE));
    }

    @Test
    public void onKeyBoardObscuringChanged_TransientHide_KeyboardShowsAgain_KeepsFocus() {
        KeyboardVisibilityDelegate.KeyboardVisibilityListener keyboardVisibilityListener =
                mMediator.getKeyboardVisibilityListenerForTesting();
        focusTitleAndEditText();

        // A spurious hide arrives while the IME is still starting, then the IME finishes showing
        // before the settle window elapses.
        keyboardVisibilityListener.keyboardObscuringChanged(false);
        assertTrue(mModel.get(TabGridDialogProperties.IS_TITLE_TEXT_FOCUSED));
        keyboardVisibilityListener.keyboardObscuringChanged(true);
        idlePastKeyboardShowSettleWindow();

        assertTrue(mModel.get(TabGridDialogProperties.IS_TITLE_TEXT_FOCUSED));
        verify(mTabModel, never()).setTabGroupTitle(any(), anyString());
    }

    @Test
    public void onKeyBoardObscuringChanged_TransientHide_KeyboardShowingAtRecheck_KeepsFocus() {
        KeyboardVisibilityDelegate.KeyboardVisibilityListener keyboardVisibilityListener =
                mMediator.getKeyboardVisibilityListenerForTesting();
        focusTitleAndEditText();

        // A spurious hide arrives while the IME is still starting; by the time the settle window
        // elapses the keyboard is actually showing.
        keyboardVisibilityListener.keyboardObscuringChanged(false);
        assertTrue(mModel.get(TabGridDialogProperties.IS_TITLE_TEXT_FOCUSED));
        when(mKeyboardVisibilityDelegate.isKeyboardObscuring(any())).thenReturn(true);
        idlePastKeyboardShowSettleWindow();

        assertTrue(mModel.get(TabGridDialogProperties.IS_TITLE_TEXT_FOCUSED));
        verify(mTabModel, never()).setTabGroupTitle(any(), anyString());
    }

    @Test
    public void onKeyBoardObscuringChanged_RealHideWithinSettleWindow_ClearsFocusAndSaves() {
        KeyboardVisibilityDelegate.KeyboardVisibilityListener keyboardVisibilityListener =
                mMediator.getKeyboardVisibilityListenerForTesting();
        focusTitleAndEditText();

        keyboardVisibilityListener.keyboardObscuringChanged(false);
        // Deferred until the settle window elapses.
        assertTrue(mModel.get(TabGridDialogProperties.IS_TITLE_TEXT_FOCUSED));
        verify(mTabModel, never()).setTabGroupTitle(any(), anyString());

        when(mKeyboardVisibilityDelegate.isKeyboardObscuring(any())).thenReturn(false);
        idlePastKeyboardShowSettleWindow();

        assertFalse(mModel.get(TabGridDialogProperties.IS_TITLE_TEXT_FOCUSED));
        verify(mTabModel).setTabGroupTitle(eq(TAB_GROUP_ID), eq(CUSTOMIZED_DIALOG_TITLE));
    }

    @Test
    public void onKeyBoardObscuringChanged_HideOutsideSettleWindow_ClearsFocusImmediately() {
        KeyboardVisibilityDelegate.KeyboardVisibilityListener keyboardVisibilityListener =
                mMediator.getKeyboardVisibilityListenerForTesting();
        focusTitleAndEditText();
        idlePastKeyboardShowSettleWindow();
        assertTrue(mModel.get(TabGridDialogProperties.IS_TITLE_TEXT_FOCUSED));

        keyboardVisibilityListener.keyboardObscuringChanged(false);

        assertFalse(mModel.get(TabGridDialogProperties.IS_TITLE_TEXT_FOCUSED));
        verify(mTabModel).setTabGroupTitle(eq(TAB_GROUP_ID), eq(CUSTOMIZED_DIALOG_TITLE));
    }

    @Test
    public void onKeyboardObscuringChanged_UsesWindowKeyboardDelegateWhenGlobalInstanceReplaced() {
        var windowKeyboardDelegate = new TestKeyboardVisibilityDelegate();
        when(mWindowAndroid.getKeyboardDelegate()).thenReturn(windowKeyboardDelegate);
        KeyboardVisibilityDelegate.setInstanceForTesting(new KeyboardVisibilityDelegate() {});
        remakeMediator(
                /* componentId= */ TabComponentId.TAB_GRID_DIALOG_IN_SWITCHER,
                /* withAnimSource= */ true);
        mMediator.initWithNative(LazyOneshotSupplier.fromValue(mTabListEditorController));

        focusTitleAndEditText();
        idlePastKeyboardShowSettleWindow();
        windowKeyboardDelegate.notifyForTesting(false);

        assertFalse(mModel.get(TabGridDialogProperties.IS_TITLE_TEXT_FOCUSED));
        verify(mTabModel).setTabGroupTitle(eq(TAB_GROUP_ID), eq(CUSTOMIZED_DIALOG_TITLE));

        mMediator.destroy();
        mModel.set(TabGridDialogProperties.IS_TITLE_TEXT_FOCUSED, true);
        windowKeyboardDelegate.notifyForTesting(false);
        assertTrue(mModel.get(TabGridDialogProperties.IS_TITLE_TEXT_FOCUSED));
    }

    /** Focuses the title for TAB_GROUP_ID and edits it to CUSTOMIZED_DIALOG_TITLE. */
    private void focusTitleAndEditText() {
        TextWatcher textWatcher = mModel.get(TabGridDialogProperties.TITLE_TEXT_WATCHER);
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        mModel.set(TabGridDialogProperties.HEADER_TITLE, TAB1_TITLE);
        createTabGroup(new ArrayList<>(Arrays.asList(mTab1, mTab2)), TAB_GROUP_ID);

        View.OnFocusChangeListener onFocusChangeListener =
                mModel.get(TabGridDialogProperties.TITLE_TEXT_ON_FOCUS_LISTENER);
        onFocusChangeListener.onFocusChange(mTitleTextView, true);
        mMediator.getKeyboardVisibilityListenerForTesting().keyboardObscuringChanged(true);
        textWatcher.afterTextChanged(mEditable);
        assertThat(
                mMediator.getCurrentGroupModifiedTitleForTesting(),
                equalTo(CUSTOMIZED_DIALOG_TITLE));
    }

    /** Advances the main looper clock past the keyboard show settle window, running due tasks. */
    private void idlePastKeyboardShowSettleWindow() {
        ShadowLooper.idleMainLooper(
                TabGridDialogMediator.KEYBOARD_SHOW_SETTLE_MS, TimeUnit.MILLISECONDS);
    }

    @Test
    public void tabAddition() {
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE);
        // Mock that the animation source view is not null, and the dialog is showing.
        mModel.set(TabGridDialogProperties.ANIMATION_SOURCE_VIEW, mView);
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);

        when(mTabModel.isTabStateInitialized()).thenReturn(true);
        mTabModelObserverCaptor
                .getValue()
                .didAddTab(
                        newTab,
                        TabLaunchType.FROM_CHROME_UI,
                        TabCreationState.LIVE_IN_FOREGROUND,
                        false);

        assertThat(mModel.get(TabGridDialogProperties.ANIMATION_SOURCE_VIEW), equalTo(null));
        assertFalse(mModel.get(TabGridDialogProperties.IS_DIALOG_VISIBLE));

        // Simulate the animation finishing.
        mModel.get(TabGridDialogProperties.VISIBILITY_LISTENER).finishedHidingDialogView();

        verify(mDialogController).resetWithListOfTabs(null);
    }

    @Test
    public void tabAddition_NoHide() {
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE);
        // Mock that the animation source view is not null, and the dialog is showing.
        mModel.set(TabGridDialogProperties.ANIMATION_SOURCE_VIEW, mView);
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);

        when(mTabModel.isTabStateInitialized()).thenReturn(true);
        mTabModelObserverCaptor
                .getValue()
                .didAddTab(
                        newTab,
                        TabLaunchType.FROM_COLLABORATION_BACKGROUND_IN_GROUP,
                        TabCreationState.LIVE_IN_FOREGROUND,
                        false);

        assertTrue(mModel.get(TabGridDialogProperties.IS_DIALOG_VISIBLE));
    }

    @Test
    public void tabClosure_NotLast_NotCurrent() {
        createTabGroup(new ArrayList<>(Arrays.asList(mTab1, mTab2)), TAB_GROUP_ID);
        // Mock that tab1 and tab2 are in the same group, but tab2 just gets closed.
        mockTabsInGroup(TAB_GROUP_ID, new ArrayList<>(Arrays.asList(mTab1)));
        // Mock tab1 is the current tab for the dialog.
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        // Mock dialog title is null and the dialog is showing.
        mModel.set(TabGridDialogProperties.HEADER_TITLE, null);
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);

        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(mTab2);

        assertThat(mMediator.getCurrentTabGroupIdForTesting(), equalTo(TAB_GROUP_ID));
        assertThat(mModel.get(TabGridDialogProperties.HEADER_TITLE), equalTo(DIALOG_TITLE1));
    }

    @Test
    public void tabClosure_NotLast_Current() {
        // Mock that tab1 and tab2 are in the same group, but tab2 just gets closed.
        createTabGroup(List.of(mTab1, mTab2), TAB_GROUP_ID);
        mockTabsInGroup(TAB_GROUP_ID, new ArrayList<>(Arrays.asList(mTab1)));

        // Mock tab2 is the current tab for the dialog.
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        // Mock dialog title is null and the dialog is showing.
        mModel.set(TabGridDialogProperties.HEADER_TITLE, null);
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);

        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(mTab2);

        assertThat(mMediator.getCurrentTabGroupIdForTesting(), equalTo(TAB_GROUP_ID));
        assertThat(mModel.get(TabGridDialogProperties.HEADER_TITLE), equalTo(DIALOG_TITLE1));
    }

    @Test
    public void tabClosure_Last_Current() {
        // Mock that tab1 is the last tab in the group and it just gets closed.
        mockTabsInGroup(TAB_GROUP_ID, new ArrayList<>());
        // As last tab in the group, tab1 is definitely the current tab for the dialog.
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        when(mTab1.getTabGroupId()).thenReturn(TAB_GROUP_ID);
        // Mock the dialog is showing and the animation source view is not null.
        mModel.set(TabGridDialogProperties.ANIMATION_SOURCE_VIEW, mView);
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);

        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(mTab1);

        assertThat(mModel.get(TabGridDialogProperties.ANIMATION_SOURCE_VIEW), equalTo(null));
        assertFalse(mModel.get(TabGridDialogProperties.IS_DIALOG_VISIBLE));

        // Simulate the animation finishing.
        mModel.get(TabGridDialogProperties.VISIBILITY_LISTENER).finishedHidingDialogView();
        verify(mDialogController).resetWithListOfTabs(null);

        assertFalse(mMediator.onReset(null));
        assertNull(mMediator.getCurrentTabGroupIdForTesting());
    }

    @Test
    public void tabClosure_NonRootTab_StillGroupAfterClosure_WithStoredTitle() {
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);
        // Mock that tab1, tab2 and newTab are in the same group and tab1 is the root tab.
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE);
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2, newTab));
        createTabGroup(tabGroup, TAB_GROUP_ID);

        // Mock that newTab just get closed.
        List<Tab> tabGroupAfterClosure = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        mockTabsInGroup(TAB_GROUP_ID, tabGroupAfterClosure);

        // Mock that newTab is the current tab for the dialog.
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);

        // Mock that we have a stored title stored with reference to root ID of tab1.
        when(mTabModel.getTabGroupTitle(TAB_GROUP_ID)).thenReturn(CUSTOMIZED_DIALOG_TITLE);

        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(newTab);

        // Dialog title should still be the stored title.
        assertThat(
                mModel.get(TabGridDialogProperties.HEADER_TITLE), equalTo(CUSTOMIZED_DIALOG_TITLE));
    }

    @Test
    public void tabClosure_RootTab_StillGroupAfterClosure_WithStoredTitle() {
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);
        // Mock that tab1, tab2 and newTab are in the same group and newTab is the root tab.
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE);
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2, newTab));
        createTabGroup(tabGroup, TAB_GROUP_ID);

        // Mock that newTab just get closed.
        List<Tab> tabGroupAfterClosure = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        mockTabsInGroup(TAB_GROUP_ID, tabGroupAfterClosure);

        // Mock that newTab is the current tab for the dialog.
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);

        // Mock that we have a stored title stored with reference to root ID of newTab.
        when(mTabModel.getTabGroupTitle(TAB_GROUP_ID)).thenReturn(CUSTOMIZED_DIALOG_TITLE);

        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(newTab);

        // Dialog title should still be the stored title even if the root tab is closed.
        assertThat(
                mModel.get(TabGridDialogProperties.HEADER_TITLE), equalTo(CUSTOMIZED_DIALOG_TITLE));
    }

    @Test
    public void tabClosure_SingleTabAfterClosure_WithStoredTitle_SingleTabGroupSupported() {
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);
        // Mock that tab1, tab2 are in the same group and tab1 is the root tab.
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        createTabGroup(tabGroup, TAB_GROUP_ID);

        // Mock that tab2 just get closed.
        List<Tab> tabGroupAfterClosure = new ArrayList<>(Arrays.asList(mTab1));
        mockTabsInGroup(TAB_GROUP_ID, tabGroupAfterClosure);

        // Mock that tab2 is the current tab for the dialog.
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);

        // Mock that we have a stored title stored with reference to root ID of tab1.
        when(mTabModel.getTabGroupTitle(TAB_GROUP_ID)).thenReturn(CUSTOMIZED_DIALOG_TITLE);

        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(mTab2);

        assertThat(
                mModel.get(TabGridDialogProperties.HEADER_TITLE), equalTo(CUSTOMIZED_DIALOG_TITLE));
    }

    @Test
    public void tabClosureUndone() {
        // Mock that the dialog is showing.
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);
        mModel.set(TabGridDialogProperties.HEADER_TITLE, null);
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        TabGridDialogMediator.LegacyUndoEntry entry = showLegacyUndoSnackbar(mTab1);

        mTabModelObserverCaptor.getValue().tabClosureUndone(mTab1);

        assertThat(mModel.get(TabGridDialogProperties.HEADER_TITLE), equalTo(DIALOG_TITLE1));
        verify(mSnackbarManager).dismissSnackbars(eq(mMediator), same(entry));
    }

    @Test
    public void tabClosureUndone_WithStoredTitle() {
        // Mock that the dialog is showing.
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);
        mModel.set(TabGridDialogProperties.HEADER_TITLE, null);
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);

        // Mock that we have a stored title stored with reference to root ID of tab1.
        when(mTabModel.getTabGroupTitle(TAB_GROUP_ID)).thenReturn(CUSTOMIZED_DIALOG_TITLE);

        // Mock that tab1 and tab2 are in the same group, and we are undoing tab2.
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        createTabGroup(tabGroup, TAB_GROUP_ID);
        TabGridDialogMediator.LegacyUndoEntry entry = showLegacyUndoSnackbar(mTab2);
        mTabModelObserverCaptor.getValue().tabClosureUndone(mTab2);

        // If current group has a stored title, dialog title should be set to stored title when
        // undoing a closure.
        assertThat(
                mModel.get(TabGridDialogProperties.HEADER_TITLE), equalTo(CUSTOMIZED_DIALOG_TITLE));
        verify(mSnackbarManager).dismissSnackbars(eq(mMediator), same(entry));
    }

    @Test
    public void tabClosureUndone_WithDialogHidden() {
        TabGridDialogMediator.LegacyUndoEntry entry = showLegacyUndoSnackbar(mTab1);
        // Mock that the dialog is hidden.
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, false);
        mModel.set(TabGridDialogProperties.HEADER_TITLE, null);
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);

        mTabModelObserverCaptor.getValue().tabClosureUndone(mTab1);

        assertThat(mModel.get(TabGridDialogProperties.HEADER_TITLE), equalTo(DIALOG_TITLE1));
        // Dialog should still be hidden.
        assertThat(mModel.get(TabGridDialogProperties.IS_DIALOG_VISIBLE), equalTo(false));
        verify(mSnackbarManager).dismissSnackbars(eq(mMediator), same(entry));
    }

    @Test
    public void tabClosureCommitted() {
        TabGridDialogMediator.LegacyUndoEntry entry = showLegacyUndoSnackbar(mTab1);
        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Tab.CloseUndoBar.Dismissed", Snackbar.UMA_TAB_CLOSE_UNDO)) {
            mTabModelObserverCaptor.getValue().tabClosureCommitted(mTab1);
        }

        verify(mSnackbarManager).dismissSnackbars(eq(mMediator), same(entry));
    }

    @Test
    public void onFinishingMultipleTabClosure() {
        List<Tab> tabs = Arrays.asList(mTab1, mTab2);
        TabGridDialogMediator.LegacyUndoEntry entry = showLegacyUndoSnackbar(mTab1, mTab2);
        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Tab.CloseUndoBar.Dismissed", Snackbar.UMA_TAB_CLOSE_MULTIPLE_UNDO)) {
            mTabModelObserverCaptor
                    .getValue()
                    .onFinishingMultipleTabClosure(tabs, /* canRestore= */ true);
        }

        verify(mSnackbarManager).dismissSnackbars(eq(mMediator), same(entry));
    }

    @Test
    public void onFinishingMultipleTabClosure_singleTab() {
        List<Tab> tabs = Arrays.asList(mTab1);
        TabGridDialogMediator.LegacyUndoEntry entry = showLegacyUndoSnackbar(mTab1);
        mTabModelObserverCaptor
                .getValue()
                .onFinishingMultipleTabClosure(tabs, /* canRestore= */ true);

        verify(mSnackbarManager).dismissSnackbars(eq(mMediator), same(entry));
    }

    @Test
    public void allTabsClosureCommitted() {
        mTabModelObserverCaptor.getValue().allTabsClosureCommitted(false);

        RobolectricUtil.runAllBackgroundAndUi();
        verify(mSnackbarManager).dismissSnackbars(eq(mMediator));
    }

    @Test
    public void onTabClosePending_DialogVisible() {
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);

        mTabModelObserverCaptor
                .getValue()
                .onTabClosePending(Arrays.asList(mTab1, mTab2), false, TabClosingSource.UNKNOWN);

        verify(mSnackbarManager).showSnackbar(mSnackbarCaptor.capture());
        TabGridDialogMediator.LegacyUndoEntry entry =
                (TabGridDialogMediator.LegacyUndoEntry) mSnackbarCaptor.getValue().getActionData();
        assertEquals(Arrays.asList(TAB1_ID, TAB2_ID), new ArrayList<>(entry.mRemainingTabIds));
        assertEquals(Snackbar.UMA_TAB_CLOSE_MULTIPLE_UNDO, entry.mUmaType);
    }

    @Test
    public void onTabClosePending_singleTab_DialogVisible() {
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);

        mTabModelObserverCaptor
                .getValue()
                .onTabClosePending(Arrays.asList(mTab1), false, TabClosingSource.UNKNOWN);

        verify(mSnackbarManager).showSnackbar(mSnackbarCaptor.capture());
        TabGridDialogMediator.LegacyUndoEntry entry =
                (TabGridDialogMediator.LegacyUndoEntry) mSnackbarCaptor.getValue().getActionData();
        assertEquals(Collections.singletonList(TAB1_ID), new ArrayList<>(entry.mRemainingTabIds));
        assertEquals(Snackbar.UMA_TAB_CLOSE_UNDO, entry.mUmaType);
    }

    @Test
    public void onTabClosePending_DialogInvisible() {
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, false);

        mTabModelObserverCaptor
                .getValue()
                .onTabClosePending(Arrays.asList(mTab1, mTab2), false, TabClosingSource.UNKNOWN);

        verify(mSnackbarManager, never()).showSnackbar(any(Snackbar.class));
    }

    @Test
    public void tabSelection_stripContext() {
        remakeMediator(
                /* componentId= */ TabComponentId.TAB_GRID_DIALOG_FROM_STRIP,
                /* withAnimSource= */ true);

        mMediator.initWithNative(LazyOneshotSupplier.fromValue(mTabListEditorController));
        // Mock that the animation source view is not null, and the dialog is showing.
        mModel.set(TabGridDialogProperties.ANIMATION_SOURCE_VIEW, mView);
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);

        mTabModelObserverCaptor
                .getValue()
                .didSelectTab(mTab1, TabSelectionType.FROM_USER, Tab.INVALID_TAB_ID);

        assertThat(mModel.get(TabGridDialogProperties.ANIMATION_SOURCE_VIEW), equalTo(null));
        assertFalse(mModel.get(TabGridDialogProperties.IS_DIALOG_VISIBLE));

        // Simulate the animation finishing.
        mModel.get(TabGridDialogProperties.VISIBILITY_LISTENER).finishedHidingDialogView();

        verify(mDialogController).resetWithListOfTabs(null);
    }

    @Test
    public void tabSelection_tabSwitcherContext() {
        // Mock that the animation source view is not null, and the dialog is showing.
        mModel.set(TabGridDialogProperties.ANIMATION_SOURCE_VIEW, mView);
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);

        mTabModelObserverCaptor
                .getValue()
                .didSelectTab(mTab1, TabSelectionType.FROM_USER, Tab.INVALID_TAB_ID);

        mModel.set(TabGridDialogProperties.ANIMATION_SOURCE_VIEW, mView);
        assertTrue(mModel.get(TabGridDialogProperties.IS_DIALOG_VISIBLE));
    }

    @Test
    public void hideDialog_FadeOutAnimation() {
        // Mock that the animation source view is null, and the dialog is showing.
        mModel.set(TabGridDialogProperties.ANIMATION_SOURCE_VIEW, null);
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);

        mMediator.hideDialog(false);

        verify(mDialogController).prepareHiding();

        // Animation source view should not be specified.
        assertThat(mModel.get(TabGridDialogProperties.ANIMATION_SOURCE_VIEW), equalTo(null));
        assertFalse(mModel.get(TabGridDialogProperties.IS_DIALOG_VISIBLE));

        // Simulate the animation finishing.
        mModel.get(TabGridDialogProperties.VISIBILITY_LISTENER).finishedHidingDialogView();

        verify(mDialogController).resetWithListOfTabs(eq(null));
    }

    @Test
    public void hideDialog_FadeOutAnimation_ClearsViewAnimation() {
        // Mock that the animation source view is set, and the dialog is showing.
        mModel.set(TabGridDialogProperties.ANIMATION_SOURCE_VIEW, mView);
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);

        mMediator.hideDialog(false);

        // Animation source view should not be specified.
        assertThat(mModel.get(TabGridDialogProperties.ANIMATION_SOURCE_VIEW), equalTo(null));
        assertFalse(mModel.get(TabGridDialogProperties.IS_DIALOG_VISIBLE));

        // Simulate the animation finishing.
        mModel.get(TabGridDialogProperties.VISIBILITY_LISTENER).finishedHidingDialogView();

        verify(mDialogController).resetWithListOfTabs(eq(null));
    }

    @Test
    public void hideDialog_ZoomOutAnimation() {
        // Mock that the animation source view is null, and the dialog is showing.
        mModel.set(TabGridDialogProperties.ANIMATION_SOURCE_VIEW, null);
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);

        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        mMediator.hideDialog(true);

        // Animation source view should be specified.
        assertThat(mModel.get(TabGridDialogProperties.ANIMATION_SOURCE_VIEW), equalTo(mView));
        assertFalse(mModel.get(TabGridDialogProperties.IS_DIALOG_VISIBLE));

        // Simulate the animation finishing.
        mModel.get(TabGridDialogProperties.VISIBILITY_LISTENER).finishedHidingDialogView();
        verify(mDialogController).resetWithListOfTabs(eq(null));
    }

    @Test
    public void hideDialog_ForcesAnimationToFinish() {
        // Mock that the animation source view is null, and the dialog is showing.
        mModel.set(TabGridDialogProperties.ANIMATION_SOURCE_VIEW, null);
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);

        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        mMediator.hideDialog(true);

        // Animation source view should be specified.
        assertThat(mModel.get(TabGridDialogProperties.ANIMATION_SOURCE_VIEW), equalTo(mView));
        assertFalse(mModel.get(TabGridDialogProperties.IS_DIALOG_VISIBLE));

        mMediator.hideDialog(false);
        verify(mModel).set(TabGridDialogProperties.FORCE_ANIMATION_TO_FINISH, true);
        assertFalse(mModel.get(TabGridDialogProperties.FORCE_ANIMATION_TO_FINISH));

        // Simulate the animation finishing.
        mModel.get(TabGridDialogProperties.VISIBILITY_LISTENER).finishedHidingDialogView();
        verify(mDialogController).resetWithListOfTabs(eq(null));
    }

    @Test
    public void hideDialog_StoreModifiedGroupTitle() {
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        mModel.set(TabGridDialogProperties.HEADER_TITLE, TAB1_TITLE);
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);

        // Mock that tab1 is in a group.
        createTabGroup(new ArrayList<>(Arrays.asList(mTab1, mTab2)), TAB_GROUP_ID);

        // Mock that we have a modified group title before dialog is hidden.
        TextWatcher textWatcher = mModel.get(TabGridDialogProperties.TITLE_TEXT_WATCHER);
        View.OnFocusChangeListener onFocusChangeListener =
                mModel.get(TabGridDialogProperties.TITLE_TEXT_ON_FOCUS_LISTENER);
        onFocusChangeListener.onFocusChange(mTitleTextView, true);
        textWatcher.afterTextChanged(mEditable);
        assertThat(
                mMediator.getCurrentGroupModifiedTitleForTesting(),
                equalTo(CUSTOMIZED_DIALOG_TITLE));

        mMediator.hideDialog(false);

        verify(mTabModel).setTabGroupTitle(eq(TAB_GROUP_ID), eq(CUSTOMIZED_DIALOG_TITLE));
        assertThat(
                mModel.get(TabGridDialogProperties.HEADER_TITLE), equalTo(CUSTOMIZED_DIALOG_TITLE));
    }

    @Test
    public void hideDialog_StoreModifiedGroupTitle_DeletedGroup() {
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        mModel.set(TabGridDialogProperties.HEADER_TITLE, TAB1_TITLE);
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);

        // Mock that tab1 is in a group.
        createTabGroup(new ArrayList<>(Arrays.asList(mTab1, mTab2)), TAB_GROUP_ID);

        // Mock that we have a modified group title before dialog is hidden.
        TextWatcher textWatcher = mModel.get(TabGridDialogProperties.TITLE_TEXT_WATCHER);
        View.OnFocusChangeListener onFocusChangeListener =
                mModel.get(TabGridDialogProperties.TITLE_TEXT_ON_FOCUS_LISTENER);
        onFocusChangeListener.onFocusChange(mTitleTextView, true);
        textWatcher.afterTextChanged(mEditable);
        assertThat(
                mMediator.getCurrentGroupModifiedTitleForTesting(),
                equalTo(CUSTOMIZED_DIALOG_TITLE));

        // Now mark the group as deleted and the filter should not be called.
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(false);
        mMediator.hideDialog(false);
        verify(mTabModel, never()).setTabGroupTitle(any(), anyString());
    }

    @Test
    public void shareFlowStart_StoreModifiedGroupTitle() {
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        mModel.set(TabGridDialogProperties.HEADER_TITLE, TAB1_TITLE);
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);

        // Mock that tab1 is in a group.
        createTabGroup(new ArrayList<>(Arrays.asList(mTab1, mTab2)), TAB_GROUP_ID);

        // Mock that we have a modified group title before share button is clicked.
        TextWatcher textWatcher = mModel.get(TabGridDialogProperties.TITLE_TEXT_WATCHER);
        View.OnFocusChangeListener onFocusChangeListener =
                mModel.get(TabGridDialogProperties.TITLE_TEXT_ON_FOCUS_LISTENER);
        onFocusChangeListener.onFocusChange(mTitleTextView, true);
        textWatcher.afterTextChanged(mEditable);
        assertThat(
                mMediator.getCurrentGroupModifiedTitleForTesting(),
                equalTo(CUSTOMIZED_DIALOG_TITLE));

        // Click share button.
        mModel.get(TabGridDialogProperties.SHARE_BUTTON_CLICK_LISTENER).onClick(null);

        // Verify that the modified title is committed to the TabModel.
        verify(mTabModel).setTabGroupTitle(eq(TAB_GROUP_ID), eq(CUSTOMIZED_DIALOG_TITLE));
        assertThat(
                mModel.get(TabGridDialogProperties.HEADER_TITLE), equalTo(CUSTOMIZED_DIALOG_TITLE));
    }

    @Test
    public void hideDialog_ModifiedGroupTitleEmpty() {
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        mModel.set(TabGridDialogProperties.HEADER_TITLE, TAB1_TITLE);
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);

        // Mock that tab1 is in a group.
        createTabGroup(new ArrayList<>(Arrays.asList(mTab1, mTab2)), TAB_GROUP_ID);

        // Mock that we have a modified group title which is an empty string.
        TextWatcher textWatcher = mModel.get(TabGridDialogProperties.TITLE_TEXT_WATCHER);
        View.OnFocusChangeListener onFocusChangeListener =
                mModel.get(TabGridDialogProperties.TITLE_TEXT_ON_FOCUS_LISTENER);
        onFocusChangeListener.onFocusChange(mTitleTextView, true);
        when(mEditable.toString()).thenReturn("");
        textWatcher.afterTextChanged(mEditable);
        assertThat(mMediator.getCurrentGroupModifiedTitleForTesting(), equalTo(""));

        mMediator.hideDialog(false);

        // When updated title is a empty string, delete stored title and restore default title in
        // PropertyModel.
        verify(mTabModel).deleteTabGroupTitle(eq(TAB_GROUP_ID));
        assertThat(mModel.get(TabGridDialogProperties.HEADER_TITLE), equalTo(DIALOG_TITLE2));
        verify(mTabModel).setTabGroupTitle(eq(TAB_GROUP_ID), eq(UNSET_TAB_GROUP_TITLE));
    }

    @Test
    public void hideDialog_NoModifiedGroupTitle() {
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        mModel.set(TabGridDialogProperties.HEADER_TITLE, TAB1_TITLE);

        // Mock that tab1 is in a group.
        createTabGroup(new ArrayList<>(Arrays.asList(mTab1, mTab2)), TAB_GROUP_ID);

        mMediator.hideDialog(false);

        // When title is not updated, don't store title when hide dialog.
        verify(mTabModel, never()).setTabGroupTitle(any(), anyString());
        assertThat(mModel.get(TabGridDialogProperties.HEADER_TITLE), equalTo(TAB1_TITLE));
    }

    @Test
    public void hideDialog_ClosingLastTab_SkipStoreGroupTitle() {
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        mModel.set(TabGridDialogProperties.HEADER_TITLE, TAB1_TITLE);

        // Mock that the last tab in the group is closed.
        mockTabsInGroup(TAB_GROUP_ID, new ArrayList<>());

        // Mock that we have a modified group title before dialog is hidden.
        TextWatcher textWatcher = mModel.get(TabGridDialogProperties.TITLE_TEXT_WATCHER);
        View.OnFocusChangeListener onFocusChangeListener =
                mModel.get(TabGridDialogProperties.TITLE_TEXT_ON_FOCUS_LISTENER);
        onFocusChangeListener.onFocusChange(mTitleTextView, true);
        textWatcher.afterTextChanged(mEditable);
        assertThat(
                mMediator.getCurrentGroupModifiedTitleForTesting(),
                equalTo(CUSTOMIZED_DIALOG_TITLE));

        mMediator.hideDialog(false);

        // Skip storing dialog title when the last tab is closing.
        verify(mTabModel, never()).setTabGroupTitle(any(), anyString());
        assertThat(mModel.get(TabGridDialogProperties.HEADER_TITLE), equalTo(TAB1_TITLE));
    }

    @Test
    public void hideDialog_SingleTab_SkipStoreGroupTitle() {
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        mModel.set(TabGridDialogProperties.HEADER_TITLE, TAB1_TITLE);

        // Mock that tab1 is now a single tab.
        createTabGroup(new ArrayList<>(Arrays.asList(mTab1)), TAB_GROUP_ID);

        // Mock that we have a modified group title before dialog is hidden.
        TextWatcher textWatcher = mModel.get(TabGridDialogProperties.TITLE_TEXT_WATCHER);
        View.OnFocusChangeListener onFocusChangeListener =
                mModel.get(TabGridDialogProperties.TITLE_TEXT_ON_FOCUS_LISTENER);
        onFocusChangeListener.onFocusChange(mTitleTextView, true);
        textWatcher.afterTextChanged(mEditable);
        assertThat(
                mMediator.getCurrentGroupModifiedTitleForTesting(),
                equalTo(CUSTOMIZED_DIALOG_TITLE));

        mMediator.hideDialog(false);

        // Skip storing dialog title when this group becomes a single tab.
        verify(mTabModel, never()).setTabGroupTitle(any(), anyString());
        assertThat(mModel.get(TabGridDialogProperties.HEADER_TITLE), equalTo(TAB1_TITLE));
    }

    @Test
    public void hideDialog_withTabGroupContinuation() {
        var tabListEditorControllerSupplier =
                LazyOneshotSupplier.fromValue(mTabListEditorController);
        tabListEditorControllerSupplier.get();
        mMediator.initWithNative(tabListEditorControllerSupplier);
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);

        mMediator.hideDialog(false);

        verify(mTabListEditorController).hide();
    }

    @Test
    public void onReset_hideDialog() {
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);

        assertFalse(mMediator.onReset(null));

        assertFalse(mModel.get(TabGridDialogProperties.IS_DIALOG_VISIBLE));

        // Simulate the animation finishing.
        mModel.get(TabGridDialogProperties.VISIBILITY_LISTENER).finishedHidingDialogView();
        verify(mDialogController).postHiding();
    }

    @Test
    public void onReset_DialogNotVisible_NoOp() {
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, false);

        assertFalse(mMediator.onReset(null));

        verifyNoMoreInteractions(mDialogController);
    }

    @Test
    public void finishedHiding() {
        mMediator.finishedHidingDialogView();

        verify(mDialogController).resetWithListOfTabs(null);
        verify(mDialogController).postHiding();
    }

    @Test
    public void showDialog_FromGts_setSelectedColor() {
        // Mock that tab1 and tab2 are in a group.
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        createTabGroup(tabGroup, TAB_GROUP_ID);

        // Mock that we have a stored color stored with reference to root ID of tab1.
        mModel.set(TabGridDialogProperties.TAB_GROUP_COLOR_ID, COLOR_2);

        assertTrue(mMediator.onReset(tabGroup));
        mMediator.setSelectedTabGroupColor(COLOR_3);

        // Assert that the color has changed both in the property model and the model filter.
        assertThat(mModel.get(TabGridDialogProperties.TAB_GROUP_COLOR_ID), equalTo(COLOR_3));
        verify(mTabModel).setTabGroupColor(TAB_GROUP_ID, COLOR_3);
    }

    @Test
    public void showDialog_FromGts() {
        // Mock that the dialog is hidden and animation source view, header title and scrim click
        // runnable are all null.
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, false);
        mModel.set(TabGridDialogProperties.ANIMATION_SOURCE_VIEW, null);
        mModel.set(TabGridDialogProperties.HEADER_TITLE, null);
        mModel.set(TabGridDialogProperties.SCRIMVIEW_CLICK_RUNNABLE, null);
        // Mock that tab1 and tab2 are in a group.
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        createTabGroup(tabGroup, TAB_GROUP_ID);

        when(mTabModel.getTabGroupColorWithFallback(TAB_GROUP_ID)).thenReturn(COLOR_2);
        assertTrue(mMediator.onReset(tabGroup));

        // Assert that a color and the incognito status were set.
        assertThat(mModel.get(TabGridDialogProperties.IS_INCOGNITO), equalTo(false));
        assertThat(mModel.get(TabGridDialogProperties.TAB_GROUP_COLOR_ID), equalTo(COLOR_2));

        assertThat(mModel.get(TabGridDialogProperties.IS_DIALOG_VISIBLE), equalTo(true));
        // Scrim click runnable should be set as the current scrim runnable.
        assertThat(
                mModel.get(TabGridDialogProperties.SCRIMVIEW_CLICK_RUNNABLE),
                equalTo(mMediator.getScrimClickRunnableForTesting()));
        // Animation source view should be updated with specific view.
        assertThat(mModel.get(TabGridDialogProperties.ANIMATION_SOURCE_VIEW), equalTo(mView));
        // Dialog title should be updated.
        assertThat(mModel.get(TabGridDialogProperties.HEADER_TITLE), equalTo(DIALOG_TITLE2));
        // Prepare dialog invoked.
        verify(mDialogController).prepareDialog();
    }

    @Test
    public void showDialog_FromGts_WithStoredTitle() {
        // Mock that the dialog is hidden and animation source view, header title and scrim click
        // runnable are all null.
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, false);
        mModel.set(TabGridDialogProperties.ANIMATION_SOURCE_VIEW, null);
        mModel.set(TabGridDialogProperties.HEADER_TITLE, null);
        mModel.set(TabGridDialogProperties.SCRIMVIEW_CLICK_RUNNABLE, null);
        // Mock that tab1 and tab2 are in a group.
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        createTabGroup(tabGroup, TAB_GROUP_ID);

        // Mock that we have a stored title stored with reference to root ID of tab1.
        when(mTabModel.getTabGroupTitle(TAB_GROUP_ID)).thenReturn(CUSTOMIZED_DIALOG_TITLE);

        assertTrue(mMediator.onReset(tabGroup));

        assertThat(mModel.get(TabGridDialogProperties.IS_DIALOG_VISIBLE), equalTo(true));
        // Scrim click runnable should be set as the current scrim runnable.
        assertThat(
                mModel.get(TabGridDialogProperties.SCRIMVIEW_CLICK_RUNNABLE),
                equalTo(mMediator.getScrimClickRunnableForTesting()));
        // Animation source view should be updated with specific view.
        assertThat(mModel.get(TabGridDialogProperties.ANIMATION_SOURCE_VIEW), equalTo(mView));
        // Dialog title should be updated with stored title.
        assertThat(
                mModel.get(TabGridDialogProperties.HEADER_TITLE), equalTo(CUSTOMIZED_DIALOG_TITLE));
    }

    @Test
    public void showDialog_FromStrip() {
        // For strip we don't play zoom-in/zoom-out for show/hide dialog, and thus
        // the animationParamsProvider is null.
        remakeMediator(
                /* componentId= */ TabComponentId.TAB_GRID_DIALOG_FROM_STRIP,
                /* withAnimSource= */ false);
        mMediator.initWithNative(LazyOneshotSupplier.fromValue(mTabListEditorController));

        // Mock that the dialog is hidden and animation source view, header title and scrim click
        // runnable are all null.
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, false);
        mModel.set(TabGridDialogProperties.ANIMATION_SOURCE_VIEW, null);
        mModel.set(TabGridDialogProperties.HEADER_TITLE, null);
        mModel.set(TabGridDialogProperties.SCRIMVIEW_CLICK_RUNNABLE, null);
        // Mock that tab1 and tab2 are in a group.
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        createTabGroup(tabGroup, TAB_GROUP_ID);

        when(mTabModel.getTabGroupColorWithFallback(TAB_GROUP_ID)).thenReturn(COLOR_2);
        assertTrue(mMediator.onReset(tabGroup));

        // Assert that a color and the incognito status were set.
        assertThat(mModel.get(TabGridDialogProperties.IS_INCOGNITO), equalTo(false));
        assertThat(mModel.get(TabGridDialogProperties.TAB_GROUP_COLOR_ID), equalTo(COLOR_2));

        assertThat(mModel.get(TabGridDialogProperties.IS_DIALOG_VISIBLE), equalTo(true));
        // Scrim observer should be set as the current scrim runnable.
        assertThat(
                mModel.get(TabGridDialogProperties.SCRIMVIEW_CLICK_RUNNABLE),
                equalTo(mMediator.getScrimClickRunnableForTesting()));
        // Animation source view should not be specified.
        assertThat(mModel.get(TabGridDialogProperties.ANIMATION_SOURCE_VIEW), equalTo(null));
        // Dialog title should be updated.
        assertThat(mModel.get(TabGridDialogProperties.HEADER_TITLE), equalTo(DIALOG_TITLE2));
        // Prepare dialog invoked.
        verify(mDialogController).prepareDialog();
    }

    @Test
    public void showDialog_FromStrip_WithStoredTitle() {
        // For strip we don't play zoom-in/zoom-out for show/hide dialog, and thus
        // the animationParamsProvider is null.
        remakeMediator(
                /* componentId= */ TabComponentId.TAB_GRID_DIALOG_FROM_STRIP,
                /* withAnimSource= */ false);
        mMediator.initWithNative(LazyOneshotSupplier.fromValue(mTabListEditorController));
        // Mock that the dialog is hidden and animation source view, header title and scrim click
        // runnable are all null.
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, false);
        mModel.set(TabGridDialogProperties.ANIMATION_SOURCE_VIEW, null);
        mModel.set(TabGridDialogProperties.HEADER_TITLE, null);
        mModel.set(TabGridDialogProperties.SCRIMVIEW_CLICK_RUNNABLE, null);
        // Mock that tab1 and tab2 are in a group.
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        createTabGroup(tabGroup, TAB_GROUP_ID);

        // Mock that we have a stored title stored with reference to root ID of tab1.
        when(mTabModel.getTabGroupTitle(TAB_GROUP_ID)).thenReturn(CUSTOMIZED_DIALOG_TITLE);

        assertTrue(mMediator.onReset(tabGroup));

        assertThat(mModel.get(TabGridDialogProperties.IS_DIALOG_VISIBLE), equalTo(true));
        // Scrim observer should be set as the current scrim click runnable.
        assertThat(
                mModel.get(TabGridDialogProperties.SCRIMVIEW_CLICK_RUNNABLE),
                equalTo(mMediator.getScrimClickRunnableForTesting()));
        // Animation source view should not be specified.
        assertThat(mModel.get(TabGridDialogProperties.ANIMATION_SOURCE_VIEW), equalTo(null));
        // Dialog title should be updated with stored title.
        assertThat(
                mModel.get(TabGridDialogProperties.HEADER_TITLE), equalTo(CUSTOMIZED_DIALOG_TITLE));
    }

    @Test
    public void showDialog_FromStrip_SetupAnimation() {
        // For strip we don't play zoom-in/zoom-out for show/hide dialog, and thus
        // the animationParamsProvider is null.
        remakeMediator(
                /* componentId= */ TabComponentId.TAB_GRID_DIALOG_FROM_STRIP,
                /* withAnimSource= */ false);
        mMediator.initWithNative(LazyOneshotSupplier.fromValue(mTabListEditorController));
        // Mock that the dialog is hidden and animation source view is set to some mock view for
        // testing purpose.
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, false);
        mModel.set(
                TabGridDialogProperties.ANIMATION_SOURCE_VIEW,
                new View(ContextUtils.getApplicationContext()));
        // Mock that tab1 and tab2 are in a group.
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        createTabGroup(tabGroup, TAB_GROUP_ID);

        assertTrue(mMediator.onReset(tabGroup));

        assertThat(mModel.get(TabGridDialogProperties.IS_DIALOG_VISIBLE), equalTo(true));
        // Animation source view should be set to null so that dialog will setup basic animation.
        assertThat(mModel.get(TabGridDialogProperties.ANIMATION_SOURCE_VIEW), equalTo(null));
    }

    @Test
    public void testDialogToolbarMenu_SelectionMode() {
        // Mock that currently the title text is focused and the keyboard is showing. The current
        // tab is tab1 which is in a group of {tab1, tab2}.
        mModel.set(TabGridDialogProperties.IS_TITLE_TEXT_FOCUSED, true);
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        createTabGroup(tabGroup, TAB_GROUP_ID);

        mMediator.onToolbarMenuItemClick(
                R.id.select_tabs,
                TAB_GROUP_ID,
                /* collaborationId= */ null,
                /* listViewTouchTracker= */ null);

        assertThat(mModel.get(TabGridDialogProperties.IS_TITLE_TEXT_FOCUSED), equalTo(false));
        verify(mRecyclerViewPositionSupplier, times(1)).get();
        verify(mTabListEditorController).show(eq(tabGroup), eq(new ArrayList<>()), eq(null));
        assertEquals(1, mActionTester.getActionCount("TabGridDialogMenu.SelectTabs"));
    }

    @Test
    public void testDialogToolbarMenu_EditGroupName() {
        mModel.set(TabGridDialogProperties.IS_TITLE_TEXT_FOCUSED, false);

        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        createTabGroup(tabGroup, TAB_GROUP_ID);

        mMediator.onToolbarMenuItemClick(
                R.id.edit_group_name,
                TAB_GROUP_ID,
                /* collaborationId= */ null,
                /* listViewTouchTracker= */ null);
        assertTrue(mModel.get(TabGridDialogProperties.IS_TITLE_TEXT_FOCUSED));
        assertEquals(1, mActionTester.getActionCount("TabGridDialogMenu.Rename"));
    }

    @Test
    public void testDialogToolbarMenu_EditGroupColor() {
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        createTabGroup(tabGroup, TAB_GROUP_ID);

        mMediator.onToolbarMenuItemClick(
                R.id.edit_group_color,
                TAB_GROUP_ID,
                /* collaborationId= */ null,
                /* listViewTouchTracker= */ null);
        verify(mShowColorPickerPopupRunnable).run();
        assertEquals(1, mActionTester.getActionCount("TabGridDialogMenu.EditColor"));
    }

    @Test
    public void testDialogToolbarMenu_CloseGroup_NullListViewTouchTracker() {
        testDialogToolbarMenu_CloseOrDeleteGroup(
                R.id.close_tab_group,
                /* listViewTouchTracker= */ null,
                /* shouldAllowUndo= */ true,
                /* shouldHideTabGroups= */ true,
                /* expectedUserAction= */ "TabGridDialogMenu.Close");
    }

    @Test
    public void testDialogToolbarMenu_CloseGroup_ClickWithTouch() {
        long downMotionTime = SystemClock.uptimeMillis();
        FakeListViewTouchTracker listViewTouchTracker = new FakeListViewTouchTracker();
        listViewTouchTracker.setLastSingleTapUpInfo(
                MotionEventTestUtils.createTouchMotionInfo(
                        downMotionTime,
                        /* eventTime= */ downMotionTime + 50,
                        MotionEvent.ACTION_UP));

        testDialogToolbarMenu_CloseOrDeleteGroup(
                R.id.close_tab_group,
                listViewTouchTracker,
                /* shouldAllowUndo= */ true,
                /* shouldHideTabGroups= */ true,
                /* expectedUserAction= */ "TabGridDialogMenu.Close");
    }

    @Test
    public void testDialogToolbarMenu_CloseGroup_ClickWithMouse() {
        long downMotionTime = SystemClock.uptimeMillis();
        FakeListViewTouchTracker listViewTouchTracker = new FakeListViewTouchTracker();
        listViewTouchTracker.setLastSingleTapUpInfo(
                MotionEventTestUtils.createMouseMotionInfo(
                        downMotionTime,
                        /* eventTime= */ downMotionTime + 50,
                        MotionEvent.ACTION_UP));

        testDialogToolbarMenu_CloseOrDeleteGroup(
                R.id.close_tab_group,
                listViewTouchTracker,
                /* shouldAllowUndo= */ false,
                /* shouldHideTabGroups= */ true,
                /* expectedUserAction= */ "TabGridDialogMenu.Close");
    }

    @Test
    public void testDialogToolbarMenu_DeleteGroup_NullListViewTouchTracker() {
        testDialogToolbarMenu_CloseOrDeleteGroup(
                R.id.delete_tab_group,
                /* listViewTouchTracker= */ null,
                /* shouldAllowUndo= */ true,
                /* shouldHideTabGroups= */ false,
                /* expectedUserAction= */ "TabGridDialogMenu.Delete");
    }

    @Test
    public void testDialogToolbarMenu_DeleteGroup_ClickWithTouch() {
        long downMotionTime = SystemClock.uptimeMillis();
        FakeListViewTouchTracker listViewTouchTracker = new FakeListViewTouchTracker();
        listViewTouchTracker.setLastSingleTapUpInfo(
                MotionEventTestUtils.createTouchMotionInfo(
                        downMotionTime,
                        /* eventTime= */ downMotionTime + 50,
                        MotionEvent.ACTION_UP));

        testDialogToolbarMenu_CloseOrDeleteGroup(
                R.id.delete_tab_group,
                listViewTouchTracker,
                /* shouldAllowUndo= */ true,
                /* shouldHideTabGroups= */ false,
                /* expectedUserAction= */ "TabGridDialogMenu.Delete");
    }

    @Test
    public void testDialogToolbarMenu_DeleteGroup_ClickWithMouse() {
        long downMotionTime = SystemClock.uptimeMillis();
        FakeListViewTouchTracker listViewTouchTracker = new FakeListViewTouchTracker();
        listViewTouchTracker.setLastSingleTapUpInfo(
                MotionEventTestUtils.createMouseMotionInfo(
                        downMotionTime,
                        /* eventTime= */ downMotionTime + 50,
                        MotionEvent.ACTION_UP));

        testDialogToolbarMenu_CloseOrDeleteGroup(
                R.id.delete_tab_group,
                listViewTouchTracker,
                /* shouldAllowUndo= */ false,
                /* shouldHideTabGroups= */ false,
                /* expectedUserAction= */ "TabGridDialogMenu.Delete");
    }

    private void testDialogToolbarMenu_CloseOrDeleteGroup(
            @IdRes int menuId,
            @Nullable ListViewTouchTracker listViewTouchTracker,
            boolean shouldAllowUndo,
            boolean shouldHideTabGroups,
            String expectedUserAction) {
        assertTrue(menuId == R.id.close_tab_group || menuId == R.id.delete_tab_group);

        // Setup
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        createTabGroup(tabGroup, TAB_GROUP_ID);

        // Act
        mMediator.onToolbarMenuItemClick(
                menuId, TAB_GROUP_ID, /* collaborationId= */ null, listViewTouchTracker);

        // Assert
        verify(mTabRemover)
                .closeTabs(
                        eq(
                                TabClosureParams.forCloseTabGroup(mTabModel, TAB_GROUP_ID)
                                        .allowUndo(shouldAllowUndo)
                                        .hideTabGroups(shouldHideTabGroups)
                                        .tabClosingSource(TabClosingSource.BOTTOM_TAB_GROUP_STRIP)
                                        .build()),
                        /* allowDialog= */ eq(true),
                        any());
        assertEquals(1, mActionTester.getActionCount(expectedUserAction));
    }

    @Test
    public void testDialogToolbarMenu_ManageSharing() {
        resetForDataSharing(/* isShared= */ true, GROUP_MEMBER1);

        mMediator.onToolbarMenuItemClick(
                R.id.manage_sharing,
                TAB_GROUP_ID,
                COLLABORATION_ID1,
                /* listViewTouchTracker= */ null);
        assertEquals(1, mActionTester.getActionCount("TabGridDialogMenu.ManageSharing"));
        verify(mDataSharingTabManager)
                .createOrManageFlow(eq(EITHER_LOCAL_TAB_GROUP_ID), anyInt(), eq(null));
    }

    @Test
    public void testDialogToolbarMenu_RecentActivity() {
        resetForDataSharing(/* isShared= */ true, GROUP_MEMBER1);

        mMediator.onToolbarMenuItemClick(
                R.id.recent_activity,
                TAB_GROUP_ID,
                COLLABORATION_ID1,
                /* listViewTouchTracker= */ null);
        assertEquals(1, mActionTester.getActionCount("TabGridDialogMenu.RecentActivity"));
        verify(mDataSharingTabManager).showRecentActivity(mActivity, COLLABORATION_ID1);
        verifyClearDirtyMessagesForGroup();
    }

    @Test
    public void testDialogToolbarMenu_DeleteSharedGroup() {
        resetForDataSharing(/* isShared= */ true, GROUP_MEMBER1);

        when(mTabModel.getTabGroupTitle(any(TabGroupId.class))).thenReturn(GROUP_TITLE);
        AccountInfo accountInfo = new AccountInfo.Builder(EMAIL1, GAIA_ID1).build();
        when(mIdentityManager.getPrimaryAccountInfo()).thenReturn(accountInfo);
        when(mCollaborationService.getCurrentUserRoleForGroup(COLLABORATION_ID1))
                .thenReturn(MemberRole.OWNER);

        mMediator.onToolbarMenuItemClick(
                R.id.delete_shared_group,
                TAB_GROUP_ID,
                COLLABORATION_ID1,
                /* listViewTouchTracker= */ null);
        verify(mDataSharingTabManager).leaveOrDeleteFlow(eq(EITHER_LOCAL_TAB_GROUP_ID), anyInt());
    }

    @Test
    public void testDialogToolbarMenu_LeaveSharedGroup() {
        resetForDataSharing(/* isShared= */ true, GROUP_MEMBER1, GROUP_MEMBER2);

        when(mTabModel.getTabGroupTitle(any(TabGroupId.class))).thenReturn(GROUP_TITLE);
        AccountInfo accountInfo = new AccountInfo.Builder(EMAIL2, GAIA_ID2).build();
        when(mIdentityManager.getPrimaryAccountInfo()).thenReturn(accountInfo);
        when(mCollaborationService.getCurrentUserRoleForGroup(COLLABORATION_ID1))
                .thenReturn(MemberRole.MEMBER);

        mMediator.onToolbarMenuItemClick(
                R.id.leave_group,
                TAB_GROUP_ID,
                COLLABORATION_ID1,
                /* listViewTouchTracker= */ null);
        verify(mDataSharingTabManager).leaveOrDeleteFlow(eq(EITHER_LOCAL_TAB_GROUP_ID), anyInt());
    }

    @Test
    public void testSnackbarController_onAction_singleTab() {
        TabGridDialogMediator.LegacyUndoEntry entry = showLegacyUndoSnackbar(mTab1);
        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Tab.CloseUndoBar.Undone", Snackbar.UMA_TAB_CLOSE_UNDO)) {
            mMediator.onAction(entry);
        }

        verify(mTabModel).cancelTabClosure(eq(TAB1_ID));
    }

    @Test
    public void testSnackbarController_onAction_multipleTabs() {
        TabGridDialogMediator.LegacyUndoEntry entry = showLegacyUndoSnackbar(mTab1, mTab2);
        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Tab.CloseUndoBar.Undone", Snackbar.UMA_TAB_CLOSE_MULTIPLE_UNDO)) {
            mMediator.onAction(entry);
        }

        verify(mTabModel).cancelTabClosure(eq(TAB1_ID));
        verify(mTabModel).cancelTabClosure(eq(TAB2_ID));
    }

    @Test
    public void testSnackbarController_onDismissNoAction_singleTab() {
        TabGridDialogMediator.LegacyUndoEntry entry = showLegacyUndoSnackbar(mTab1);
        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Tab.CloseUndoBar.Dismissed", Snackbar.UMA_TAB_CLOSE_UNDO)) {
            mMediator.onDismissNoAction(entry);
        }

        verify(mTabModel).commitTabClosure(eq(TAB1_ID));
    }

    @Test
    public void testSnackbarController_onDismissNoAction_multipleTabs() {
        TabGridDialogMediator.LegacyUndoEntry entry = showLegacyUndoSnackbar(mTab1, mTab2);
        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Tab.CloseUndoBar.Dismissed", Snackbar.UMA_TAB_CLOSE_MULTIPLE_UNDO)) {
            mMediator.onDismissNoAction(entry);
        }

        verify(mTabModel).commitTabClosure(eq(TAB1_ID));
        verify(mTabModel).commitTabClosure(eq(TAB2_ID));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testOnTabClosePending_emptyList_doesNotShowSnackbar() {
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);
        try (HistogramWatcher ignored =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Tab.CloseUndoBar.Undone")
                        .expectNoRecords("Tab.CloseUndoBar.Dismissed")
                        .expectNoRecords("Tab.CloseUndoBar.UndoneExternally")
                        .build()) {
            mTabModelObserverCaptor
                    .getValue()
                    .onTabClosePending(Collections.emptyList(), false, TabClosingSource.UNKNOWN);
        }
        verify(mSnackbarManager, never()).showSnackbar(any(Snackbar.class));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testOnTabClosePending_cannotShowSnackbar_doesNotTrackOrShow() {
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        when(mSnackbarManager.canShowSnackbar()).thenReturn(false);

        TabModelObserver observer = mTabModelObserverCaptor.getValue();
        observer.onTabClosePending(List.of(mTab1), false, TabClosingSource.UNKNOWN);
        verify(mSnackbarManager, never()).showSnackbar(any(Snackbar.class));

        try (HistogramWatcher ignored =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Tab.CloseUndoBar.UndoneExternally")
                        .expectNoRecords("Tab.CloseUndoBar.Dismissed")
                        .build()) {
            observer.tabClosureUndone(mTab1);
        }
        verify(mSnackbarManager, never()).dismissSnackbars(any(), any());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testSnackbarController_onAction_synchronousTabClosureUndone_notTreatedAsExternal() {
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        TabModelObserver observer = mTabModelObserverCaptor.getValue();
        TabGridDialogMediator.LegacyUndoEntry entry = showLegacyUndoSnackbar(mTab1);
        doAnswer(
                        _ -> {
                            observer.tabClosureUndone(mTab1);
                            return null;
                        })
                .when(mTabModel)
                .cancelTabClosure(TAB1_ID);

        try (HistogramWatcher ignored =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Tab.CloseUndoBar.Undone", Snackbar.UMA_TAB_CLOSE_UNDO)
                        .expectNoRecords("Tab.CloseUndoBar.UndoneExternally")
                        .expectNoRecords("Tab.CloseUndoBar.Dismissed")
                        .build()) {
            mMediator.onAction(entry);
        }
        verify(mSnackbarManager, never()).dismissSnackbars(any(), any());

        try (HistogramWatcher ignored =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Tab.CloseUndoBar.Undone")
                        .expectNoRecords("Tab.CloseUndoBar.UndoneExternally")
                        .expectNoRecords("Tab.CloseUndoBar.Dismissed")
                        .build()) {
            mMediator.onDismissNoAction(entry);
        }
        verify(mTabModel, never()).commitTabClosure(anyInt());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testSnackbarController_undoneExternally_overlappingBarsAndPartialCommit() {
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        TabModelObserver observer = mTabModelObserverCaptor.getValue();
        doAnswer(
                        inv -> {
                            mMediator.onDismissNoAction(inv.getArgument(1));
                            return null;
                        })
                .when(mSnackbarManager)
                .dismissSnackbars(eq(mMediator), any());

        // 1. Overlapping bars: partial undo of S1, re-close of mTab1 as S2, then undo of mTab2.
        TabGridDialogMediator.LegacyUndoEntry s1 = showLegacyUndoSnackbar(mTab1, mTab2);
        try (HistogramWatcher ignored =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Tab.CloseUndoBar.UndoneExternally")
                        .expectNoRecords("Tab.CloseUndoBar.Dismissed")
                        .build()) {
            observer.tabClosureUndone(mTab1);
        }
        verify(mSnackbarManager, never()).dismissSnackbars(any(), any());

        TabGridDialogMediator.LegacyUndoEntry s2 = showLegacyUndoSnackbar(mTab1);
        try (HistogramWatcher ignored =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Tab.CloseUndoBar.UndoneExternally",
                                Snackbar.UMA_TAB_CLOSE_MULTIPLE_UNDO)
                        .expectNoRecords("Tab.CloseUndoBar.Dismissed")
                        .expectNoRecords("Tab.CloseUndoBar.Undone")
                        .build()) {
            observer.tabClosureUndone(mTab2);
        }
        verify(mSnackbarManager).dismissSnackbars(eq(mMediator), same(s1));

        // Stale callbacks for S1 must be ignored; S2 must still dismiss and commit only TAB1_ID.
        try (HistogramWatcher ignored =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Tab.CloseUndoBar.Undone")
                        .expectNoRecords("Tab.CloseUndoBar.UndoneExternally")
                        .expectNoRecords("Tab.CloseUndoBar.Dismissed")
                        .build()) {
            mMediator.onDismissNoAction(s1);
            mMediator.onAction(s1);
        }
        verify(mTabModel, never()).commitTabClosure(anyInt());
        verify(mTabModel, never()).cancelTabClosure(anyInt());

        try (HistogramWatcher ignored =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Tab.CloseUndoBar.Dismissed", Snackbar.UMA_TAB_CLOSE_UNDO)
                        .expectNoRecords("Tab.CloseUndoBar.UndoneExternally")
                        .expectNoRecords("Tab.CloseUndoBar.Undone")
                        .build()) {
            mMediator.onDismissNoAction(s2);
        }
        verify(mTabModel).commitTabClosure(TAB1_ID);
        verify(mTabModel, never()).commitTabClosure(TAB2_ID);

        // 2. Partial external undo + external commit resolves S3 with UndoneExternally.
        TabGridDialogMediator.LegacyUndoEntry s3 = showLegacyUndoSnackbar(mTab1, mTab2);
        try (HistogramWatcher ignored =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Tab.CloseUndoBar.UndoneExternally",
                                Snackbar.UMA_TAB_CLOSE_MULTIPLE_UNDO)
                        .expectNoRecords("Tab.CloseUndoBar.Dismissed")
                        .expectNoRecords("Tab.CloseUndoBar.Undone")
                        .build()) {
            observer.tabClosureUndone(mTab1);
            observer.tabClosureCommitted(mTab2);
        }
        verify(mSnackbarManager).dismissSnackbars(eq(mMediator), same(s3));
    }

    @Test
    public void testSnackbarController_onAction_undoClosureSnapshot_restoresWithReselect() {
        UndoClosureSnapshot snapshot = createUndoClosureSnapshot();
        mMediator.setReselectableSnapshotForTesting(snapshot);
        when(mDataSharingTabManager.getTabGroupUiActionHandler())
                .thenReturn(mTabGroupUiActionHandler);
        when(mTabModel.restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ true, mTabGroupUiActionHandler))
                .thenReturn(new int[] {TAB1_ID});

        mMediator.onAction(snapshot);

        verify(mTabModel)
                .restoreClosedTabsForUndo(snapshot, /* reselect= */ true, mTabGroupUiActionHandler);
        verify(mTabModel, never()).cancelTabClosure(anyInt());
        verify(mSnackbarManager, never()).showSnackbar(any(Snackbar.class));
    }

    @Test
    public void testSnackbarController_onAction_undoClosureSnapshot_afterDidSelectTab() {
        UndoClosureSnapshot snapshot = createUndoClosureSnapshot();
        mMediator.setReselectableSnapshotForTesting(snapshot);
        when(mTabModel.restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ false, /* tabGroupUiActionHandler= */ null))
                .thenReturn(new int[] {TAB1_ID});

        mTabModelObserverCaptor.getValue().didSelectTab(mTab1, TabSelectionType.FROM_USER, TAB2_ID);
        mMediator.onAction(snapshot);

        verify(mTabModel)
                .restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ false, /* tabGroupUiActionHandler= */ null);
        verify(mTabModel, never()).cancelTabClosure(anyInt());
        verify(mSnackbarManager, never()).showSnackbar(any(Snackbar.class));
    }

    @Test
    public void testSnackbarController_onAction_undoClosureSnapshot_offTheRecord_doesNotReselect() {
        UndoClosureSnapshot snapshot = createUndoClosureSnapshot();
        mMediator.setReselectableSnapshotForTesting(snapshot);
        when(mTabModel.isOffTheRecord()).thenReturn(true);
        when(mTabModel.restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ false, /* tabGroupUiActionHandler= */ null))
                .thenReturn(new int[] {TAB1_ID});

        mMediator.onAction(snapshot);

        verify(mTabModel)
                .restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ false, /* tabGroupUiActionHandler= */ null);
        verify(mTabModel, never()).cancelTabClosure(anyInt());
        verify(mSnackbarManager, never()).showSnackbar(any(Snackbar.class));
    }

    @Test
    public void testSnackbarController_onDismissNoAction_undoClosureSnapshot_runsCleanup() {
        UndoClosureSnapshot snapshot = createUndoClosureSnapshot();
        snapshot.setCleanupRunnable(mCleanupRunnable);
        mMediator.setReselectableSnapshotForTesting(snapshot);
        when(mTabModel.restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ false, /* tabGroupUiActionHandler= */ null))
                .thenReturn(new int[] {TAB1_ID});

        try (HistogramWatcher ignored =
                HistogramWatcher.newSingleRecordWatcher(
                        "Tab.CloseUndoBar.Dismissed", Snackbar.UMA_TAB_CLOSE_UNDO)) {
            mMediator.onDismissNoAction(snapshot);
        }

        verify(mCleanupRunnable).run();
        verify(mTabModel, never()).commitTabClosure(anyInt());
        verify(mTabModel, never()).restoreClosedTabsForUndo(any(), anyBoolean(), any());

        mMediator.onAction(snapshot);
        verify(mTabModel)
                .restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ false, /* tabGroupUiActionHandler= */ null);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testOnUndoableClosure_singleTab_showsSnackbarAndArmsReselect() {
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        UndoClosureSnapshot snapshot =
                createGroupUndoClosureSnapshot(
                        TAB_GROUP_ID,
                        List.of(
                                createClosedTab(
                                        TAB1_ID,
                                        TAB1_TITLE,
                                        TAB_GROUP_ID,
                                        /* wasSelected= */ true)));

        assertTrue(dispatchUndoClosure(mTabModel, snapshot, mCleanupRunnable));

        verifyUndoSnackbarShown(
                TAB1_TITLE, Snackbar.UMA_TAB_CLOSE_UNDO, R.string.undo_bar_close_message, snapshot);

        when(mTabModel.restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ true, /* tabGroupUiActionHandler= */ null))
                .thenReturn(new int[] {TAB1_ID});
        mMediator.onAction(snapshot);
        verify(mCleanupRunnable, never()).run();
        verify(mTabModel)
                .restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ true, /* tabGroupUiActionHandler= */ null);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testOnUndoableClosure_multipleTabs_showsSnackbarAndDisarmsReselect() {
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        UndoClosureSnapshot priorSelectedSnapshot =
                createGroupUndoClosureSnapshot(
                        TAB_GROUP_ID,
                        List.of(
                                createClosedTab(
                                        TAB3_ID,
                                        TAB3_TITLE,
                                        TAB_GROUP_ID,
                                        /* wasSelected= */ true)));
        dispatchUndoClosure(mTabModel, priorSelectedSnapshot);
        clearInvocations(mSnackbarManager);

        UndoClosureSnapshot snapshot =
                createGroupUndoClosureSnapshot(
                        TAB_GROUP_ID,
                        List.of(
                                createClosedTab(
                                        TAB1_ID,
                                        TAB1_TITLE,
                                        TAB_GROUP_ID,
                                        /* wasSelected= */ false),
                                createClosedTab(
                                        TAB2_ID,
                                        TAB2_TITLE,
                                        TAB_GROUP_ID,
                                        /* wasSelected= */ false)));

        dispatchUndoClosure(mTabModel, snapshot);

        verifyUndoSnackbarShown(
                String.format(Locale.getDefault(), "%d", 2),
                Snackbar.UMA_TAB_CLOSE_MULTIPLE_UNDO,
                R.string.undo_bar_close_all_message,
                snapshot);

        when(mTabModel.restoreClosedTabsForUndo(any(), eq(false), isNull()))
                .thenReturn(new int[] {TAB1_ID});
        try (HistogramWatcher ignored =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Tab.CloseUndoBar.Undone", Snackbar.UMA_TAB_CLOSE_MULTIPLE_UNDO)
                        .expectIntRecord("Tab.CloseUndoBar.Undone", Snackbar.UMA_TAB_CLOSE_UNDO)
                        .build()) {
            mMediator.onAction(snapshot);
            mMediator.onAction(priorSelectedSnapshot);
        }
        verify(mTabModel)
                .restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ false, /* tabGroupUiActionHandler= */ null);
        verify(mTabModel)
                .restoreClosedTabsForUndo(
                        priorSelectedSnapshot,
                        /* reselect= */ false,
                        /* tabGroupUiActionHandler= */ null);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testOnUndoableClosure_flagOff_ignored() {
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        UndoClosureSnapshot snapshot =
                createGroupUndoClosureSnapshot(
                        TAB_GROUP_ID,
                        List.of(
                                createClosedTab(
                                        TAB1_ID,
                                        TAB1_TITLE,
                                        TAB_GROUP_ID,
                                        /* wasSelected= */ true)));

        assertFalse(dispatchUndoClosure(mTabModel, snapshot));

        verify(mSnackbarManager, never()).showSnackbar(any(Snackbar.class));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testOnUndoableClosure_cannotShowSnackbar_declinesAndDoesNotRunCleanup() {
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        when(mSnackbarManager.canShowSnackbar()).thenReturn(false);
        UndoClosureSnapshot snapshot =
                createGroupUndoClosureSnapshot(
                        TAB_GROUP_ID,
                        List.of(
                                createClosedTab(
                                        TAB1_ID,
                                        TAB1_TITLE,
                                        TAB_GROUP_ID,
                                        /* wasSelected= */ true)));

        assertFalse(dispatchUndoClosure(mTabModel, snapshot, mCleanupRunnable));

        verify(mSnackbarManager, never()).showSnackbar(any(Snackbar.class));
        verify(mCleanupRunnable, never()).run();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testOnUndoableClosure_ignoredConditions() {
        UndoClosureSnapshot groupSnapshot =
                createGroupUndoClosureSnapshot(
                        TAB_GROUP_ID,
                        List.of(
                                createClosedTab(
                                        TAB1_ID,
                                        TAB1_TITLE,
                                        TAB_GROUP_ID,
                                        /* wasSelected= */ true)));
        UndoClosureSnapshot armedSnapshot =
                createGroupUndoClosureSnapshot(
                        TAB_GROUP_ID,
                        List.of(
                                createClosedTab(
                                        TAB2_ID,
                                        TAB2_TITLE,
                                        TAB_GROUP_ID,
                                        /* wasSelected= */ true)));
        when(mTabModel.restoreClosedTabsForUndo(
                        armedSnapshot, /* reselect= */ false, /* tabGroupUiActionHandler= */ null))
                .thenReturn(new int[] {TAB2_ID});

        // (a) Dialog hidden.
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, false);
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        mMediator.setReselectableSnapshotForTesting(armedSnapshot);
        assertFalse(dispatchUndoClosure(mTabModel, groupSnapshot));
        verify(mSnackbarManager, never()).showSnackbar(any(Snackbar.class));
        mMediator.onAction(armedSnapshot);
        verify(mTabModel)
                .restoreClosedTabsForUndo(
                        armedSnapshot, /* reselect= */ false, /* tabGroupUiActionHandler= */ null);
        clearInvocations(mTabModel);

        // (b) Null mCurrentTabGroupId.
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);
        mMediator.setCurrentTabGroupIdForTesting(null);
        mMediator.setReselectableSnapshotForTesting(armedSnapshot);
        assertFalse(
                dispatchUndoClosure(
                        mTabModel,
                        createGroupUndoClosureSnapshot(
                                TAB_GROUP_ID,
                                List.of(
                                        createClosedTab(
                                                TAB1_ID,
                                                TAB1_TITLE,
                                                TAB_GROUP_ID,
                                                /* wasSelected= */ true)))));
        verify(mSnackbarManager, never()).showSnackbar(any(Snackbar.class));
        mMediator.onAction(armedSnapshot);
        verify(mTabModel)
                .restoreClosedTabsForUndo(
                        armedSnapshot, /* reselect= */ false, /* tabGroupUiActionHandler= */ null);
        clearInvocations(mTabModel);

        // (c) Empty tabs.
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        mMediator.setReselectableSnapshotForTesting(armedSnapshot);
        assertFalse(
                dispatchUndoClosure(
                        mTabModel,
                        createGroupUndoClosureSnapshot(TAB_GROUP_ID, Collections.emptyList())));
        verify(mSnackbarManager, never()).showSnackbar(any(Snackbar.class));
        mMediator.onAction(armedSnapshot);
        verify(mTabModel)
                .restoreClosedTabsForUndo(
                        armedSnapshot, /* reselect= */ false, /* tabGroupUiActionHandler= */ null);
        clearInvocations(mTabModel);

        // (d) Ungrouped closure.
        mMediator.setReselectableSnapshotForTesting(armedSnapshot);
        assertFalse(dispatchUndoClosure(mTabModel, createUndoClosureSnapshot()));
        verify(mSnackbarManager, never()).showSnackbar(any(Snackbar.class));
        mMediator.onAction(armedSnapshot);
        verify(mTabModel)
                .restoreClosedTabsForUndo(
                        armedSnapshot, /* reselect= */ false, /* tabGroupUiActionHandler= */ null);
        clearInvocations(mTabModel);

        // (e) Different group.
        TabGroupId otherGroupId = TabGroupId.generateNew();
        mMediator.setReselectableSnapshotForTesting(armedSnapshot);
        assertFalse(
                dispatchUndoClosure(
                        mTabModel,
                        createGroupUndoClosureSnapshot(
                                otherGroupId,
                                List.of(
                                        createClosedTab(
                                                TAB3_ID,
                                                TAB3_TITLE,
                                                otherGroupId,
                                                /* wasSelected= */ true)))));
        verify(mSnackbarManager, never()).showSnackbar(any(Snackbar.class));
        mMediator.onAction(armedSnapshot);
        verify(mTabModel)
                .restoreClosedTabsForUndo(
                        armedSnapshot, /* reselect= */ false, /* tabGroupUiActionHandler= */ null);
        clearInvocations(mTabModel);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testUndoableTabClosureRework_legacyObserverCallbacksIgnored() {
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        TabModelObserver observer = mTabModelObserverCaptor.getValue();

        observer.onTabClosePending(
                List.of(mTab1), /* isAllTabs= */ false, TabClosingSource.UNKNOWN);
        observer.onTabClosePending(
                List.of(mTab1, mTab2), /* isAllTabs= */ false, TabClosingSource.UNKNOWN);
        observer.tabClosureUndone(mTab1);
        observer.tabClosureCommitted(mTab1);
        observer.onFinishingMultipleTabClosure(List.of(mTab1), /* canRestore= */ true);
        observer.onFinishingMultipleTabClosure(List.of(mTab1, mTab2), /* canRestore= */ true);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mSnackbarManager, never()).showSnackbar(any(Snackbar.class));
        verify(mSnackbarManager, never()).dismissSnackbars(any());
        verify(mSnackbarManager, never()).dismissSnackbars(any(), any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testUndoableTabClosureRework_didAddTabFromUndoClosureKeepsDialogVisible() {
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);
        when(mTabModel.isTabStateInitialized()).thenReturn(true);

        Tab restoredTab = prepareTab(TAB3_ID, TAB3_TITLE);
        mTabModelObserverCaptor
                .getValue()
                .didAddTab(
                        restoredTab,
                        TabLaunchType.FROM_UNDO_CLOSURE,
                        TabCreationState.LIVE_IN_FOREGROUND,
                        /* markedForSelection= */ false);

        assertTrue(mModel.get(TabGridDialogProperties.IS_DIALOG_VISIBLE));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testUndoableTabClosureRework_allTabsClosureCommittedDismissesAndDisarmsReselect() {
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        UndoClosureSnapshot snapshot =
                createGroupUndoClosureSnapshot(
                        TAB_GROUP_ID,
                        List.of(
                                createClosedTab(
                                        TAB1_ID,
                                        TAB1_TITLE,
                                        TAB_GROUP_ID,
                                        /* wasSelected= */ true)));
        dispatchUndoClosure(mTabModel, snapshot);

        mTabModelObserverCaptor.getValue().allTabsClosureCommitted(/* isIncognito= */ false);
        verify(mSnackbarManager).dismissSnackbars(mMediator);

        when(mTabModel.restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ false, /* tabGroupUiActionHandler= */ null))
                .thenReturn(new int[] {TAB1_ID});
        mMediator.onAction(snapshot);
        verify(mTabModel)
                .restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ false, /* tabGroupUiActionHandler= */ null);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testOnDidActiveStateChange_disarmsReselectWhenInactive() {
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);
        mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
        TabModelObserver observer = mTabModelObserverCaptor.getValue();
        when(mTabModel.restoreClosedTabsForUndo(any(), anyBoolean(), isNull()))
                .thenReturn(new int[] {TAB1_ID});

        UndoClosureSnapshot snapshotActive =
                createGroupUndoClosureSnapshot(
                        TAB_GROUP_ID,
                        List.of(
                                createClosedTab(
                                        TAB1_ID,
                                        TAB1_TITLE,
                                        TAB_GROUP_ID,
                                        /* wasSelected= */ true)));
        dispatchUndoClosure(mTabModel, snapshotActive);
        observer.onDidActiveStateChange(mTabModel, /* active= */ true);
        mMediator.onAction(snapshotActive);
        verify(mTabModel)
                .restoreClosedTabsForUndo(
                        snapshotActive, /* reselect= */ true, /* tabGroupUiActionHandler= */ null);

        UndoClosureSnapshot snapshotInactive =
                createGroupUndoClosureSnapshot(
                        TAB_GROUP_ID,
                        List.of(
                                createClosedTab(
                                        TAB2_ID,
                                        TAB2_TITLE,
                                        TAB_GROUP_ID,
                                        /* wasSelected= */ true)));
        dispatchUndoClosure(mTabModel, snapshotInactive);
        observer.onDidActiveStateChange(mTabModel, /* active= */ false);
        mMediator.onAction(snapshotInactive);
        verify(mTabModel)
                .restoreClosedTabsForUndo(
                        snapshotInactive,
                        /* reselect= */ false,
                        /* tabGroupUiActionHandler= */ null);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testOnTabModelChanged_updatesTabModelObserverAndDismissesSnackbars() {
        UserDataHost newUserDataHost = new UserDataHost();
        try {
            when(mNewTabModel.getUserDataHost()).thenReturn(newUserDataHost);
            mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);
            mMediator.setCurrentTabGroupIdForTesting(TAB_GROUP_ID);
            UndoClosureSnapshot oldSnapshot =
                    createGroupUndoClosureSnapshot(
                            TAB_GROUP_ID,
                            List.of(
                                    createClosedTab(
                                            TAB1_ID,
                                            TAB1_TITLE,
                                            TAB_GROUP_ID,
                                            /* wasSelected= */ true)));
            dispatchUndoClosure(mTabModel, oldSnapshot);
            clearInvocations(mSnackbarManager);

            mCurrentTabModelSupplier.set(mNewTabModel);

            verify(mTabModel).removeObserver(mTabModelObserverCaptor.getValue());
            verify(mNewTabModel).addObserver(mTabModelObserverCaptor.getValue());
            assertFalse(UndoBarCallbackHost.hasCallbacks(mTabModel));
            assertTrue(UndoBarCallbackHost.hasCallbacks(mNewTabModel));
            verify(mSnackbarManager).dismissSnackbars(mMediator);

            // Dispatches on the old model are ignored; dispatches on the new model show a snackbar
            // and restore onto the new model.
            dispatchUndoClosure(
                    mTabModel,
                    createGroupUndoClosureSnapshot(
                            TAB_GROUP_ID,
                            List.of(
                                    createClosedTab(
                                            TAB1_ID,
                                            TAB1_TITLE,
                                            TAB_GROUP_ID,
                                            /* wasSelected= */ true))));
            verify(mSnackbarManager, never()).showSnackbar(any(Snackbar.class));

            UndoClosureSnapshot newSnapshot =
                    createGroupUndoClosureSnapshot(
                            TAB_GROUP_ID,
                            List.of(
                                    createClosedTab(
                                            TAB2_ID,
                                            TAB2_TITLE,
                                            TAB_GROUP_ID,
                                            /* wasSelected= */ true)));
            dispatchUndoClosure(mNewTabModel, newSnapshot);
            verifyUndoSnackbarShown(
                    TAB2_TITLE,
                    Snackbar.UMA_TAB_CLOSE_UNDO,
                    R.string.undo_bar_close_message,
                    newSnapshot);

            when(mNewTabModel.restoreClosedTabsForUndo(
                            newSnapshot, /* reselect= */ true, /* tabGroupUiActionHandler= */ null))
                    .thenReturn(new int[] {TAB2_ID});
            mMediator.onAction(newSnapshot);
            verify(mNewTabModel)
                    .restoreClosedTabsForUndo(
                            newSnapshot, /* reselect= */ true, /* tabGroupUiActionHandler= */ null);

            mMediator.destroy();
            assertFalse(UndoBarCallbackHost.hasCallbacks(mNewTabModel));
        } finally {
            newUserDataHost.destroy();
        }
    }

    @Test
    public void testScrollToTab() {
        // Mock that tab1, tab2 and newTab are in the same group and newTab is the root tab.
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE);
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2, newTab));
        createTabGroup(tabGroup, TAB_GROUP_ID);

        // Mock that mTab2 is the current tab for the dialog.
        mCurrentTabSupplier.set(mTab2);
        mockTabsInGroup(TAB_GROUP_ID, tabGroup);
        // A message card sits above the tabs, so mTab2 (second in the group) is the third card.
        when(mDialogController.getIndexFromTabId(TAB2_ID)).thenReturn(2);

        // Reset and confirm the dialog scrolls to mTab2's card, not its position in the group.
        assertTrue(mMediator.onReset(tabGroup));

        assertEquals(2, mModel.get(TabGridDialogProperties.INITIAL_SCROLL_INDEX).intValue());
    }

    @Test
    public void testScrollToTab_NoCard_ScrollsToTop() {
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        createTabGroup(tabGroup, TAB_GROUP_ID);
        mCurrentTabSupplier.set(mTab2);
        // The list has no cards while tabs are still loading.
        when(mDialogController.getIndexFromTabId(TAB2_ID)).thenReturn(TabModel.INVALID_TAB_INDEX);

        assertTrue(mMediator.onReset(tabGroup));

        assertEquals(0, mModel.get(TabGridDialogProperties.INITIAL_SCROLL_INDEX).intValue());
    }

    @Test
    public void testScrollToTab_SharedGroup_AddsActivityCardBeforeLookup() {
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        createTabGroup(tabGroup, TAB_GROUP_ID);
        mCurrentTabSupplier.set(mTab2);
        setupSyncedGroup(/* isShared= */ true);
        when(mDialogController.getIndexFromTabId(TAB2_ID)).thenReturn(2);

        assertTrue(mMediator.onReset(tabGroup));

        InOrder inOrder = inOrder(mDialogController);
        inOrder.verify(mDialogController).addMessageCardItem(eq(0), any());
        inOrder.verify(mDialogController).getIndexFromTabId(TAB2_ID);
        assertEquals(2, mModel.get(TabGridDialogProperties.INITIAL_SCROLL_INDEX).intValue());
    }

    @Test
    public void testScrollToTab_RestoreCompleted_UpdatesScrollPositionWhenVisible() {
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        createTabGroup(tabGroup, TAB_GROUP_ID);
        mCurrentTabSupplier.set(mTab2);
        when(mDialogController.getIndexFromTabId(TAB2_ID)).thenReturn(TabModel.INVALID_TAB_INDEX);
        assertTrue(mMediator.onReset(tabGroup));
        assertEquals(0, mModel.get(TabGridDialogProperties.INITIAL_SCROLL_INDEX).intValue());

        when(mDialogController.getIndexFromTabId(TAB2_ID)).thenReturn(2);
        mTabModelObserverCaptor.getValue().restoreCompleted();
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(2, mModel.get(TabGridDialogProperties.INITIAL_SCROLL_INDEX).intValue());
    }

    @Test
    public void testScrollToTab_RestoreCompleted_IgnoredWhenHidden() {
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        createTabGroup(tabGroup, TAB_GROUP_ID);
        mCurrentTabSupplier.set(mTab2);
        when(mDialogController.getIndexFromTabId(TAB2_ID)).thenReturn(TabModel.INVALID_TAB_INDEX);
        assertTrue(mMediator.onReset(tabGroup));
        clearInvocations(mDialogController);
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, false);

        mTabModelObserverCaptor.getValue().restoreCompleted();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mDialogController, never()).getIndexFromTabId(anyInt());
    }

    @Test
    public void testTabUngroupBarText() {
        // Mock that tab1 and tab2 are in the same group.
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        createTabGroup(tabGroup, TAB_GROUP_ID);

        assertTrue(mMediator.onReset(tabGroup));
        // Check that the text indicates that this is not the last tab in the group.
        assertEquals(
                mActivity.getString(R.string.remove_tab_from_group),
                mModel.get(TabGridDialogProperties.DIALOG_UNGROUP_BAR_TEXT));

        // Mock that tab1 is the only tab that remains in the group.
        List<Tab> tabGroupAfterUngroup = new ArrayList<>(Arrays.asList(mTab1));
        mockTabsInGroup(TAB_GROUP_ID, tabGroupAfterUngroup);

        assertTrue(mMediator.onReset(tabGroupAfterUngroup));
        // Check that the text indicates that this is the last tab in the group.
        assertEquals(
                mActivity.getString(R.string.remove_last_tab_action),
                mModel.get(TabGridDialogProperties.DIALOG_UNGROUP_BAR_TEXT));
    }

    @Test
    public void testTabUngroupBarText_Member() {
        when(mCollaborationService.getCurrentUserRoleForGroup(any())).thenReturn(MemberRole.MEMBER);
        // Mock that tab1 and tab2 are in the same group.
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        createTabGroup(tabGroup, TAB_GROUP_ID);
        resetForDataSharing(/* isShared= */ true, GROUP_MEMBER1);

        // Check that the text indicates that this is not the last tab in the group.
        assertEquals(
                mActivity.getString(R.string.remove_tab_from_group),
                mModel.get(TabGridDialogProperties.DIALOG_UNGROUP_BAR_TEXT));

        // Mock that tab1 is the only tab that remains in the group.
        List<Tab> tabGroupAfterUngroup = new ArrayList<>(Arrays.asList(mTab1));
        mockTabsInGroup(TAB_GROUP_ID, tabGroupAfterUngroup);

        assertTrue(mMediator.onReset(tabGroupAfterUngroup));
        // Check that the text indicates that this is the last tab in the group.
        assertEquals(
                mActivity.getString(R.string.remove_last_tab_action_member),
                mModel.get(TabGridDialogProperties.DIALOG_UNGROUP_BAR_TEXT));
    }

    @Test
    public void testTabGroupColorUpdated() {
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        createTabGroup(tabGroup, TAB_GROUP_ID);

        assertTrue(mMediator.onReset(tabGroup));

        assertNotEquals(COLOR_3, mModel.get(TabGridDialogProperties.TAB_GROUP_COLOR_ID));

        mTabGroupObserverCaptor.getValue().didChangeTabGroupColor(TAB_GROUP_ID, COLOR_3);

        assertThat(mModel.get(TabGridDialogProperties.TAB_GROUP_COLOR_ID), equalTo(COLOR_3));
    }

    @Test
    public void testTabGroupTitleUpdated() {
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        createTabGroup(tabGroup, TAB_GROUP_ID);

        when(mTabModel.getTabGroupTitle(TAB_GROUP_ID)).thenReturn(CUSTOMIZED_DIALOG_TITLE);
        assertTrue(mMediator.onReset(tabGroup));

        assertEquals(CUSTOMIZED_DIALOG_TITLE, mModel.get(TabGridDialogProperties.HEADER_TITLE));

        String newTitle = "BAR";
        when(mTabModel.getTabGroupTitle(TAB_GROUP_ID)).thenReturn(newTitle);
        mTabGroupObserverCaptor.getValue().didChangeTabGroupTitle(TAB_GROUP_ID, newTitle);

        assertThat(mModel.get(TabGridDialogProperties.HEADER_TITLE), equalTo(newTitle));
    }

    @Test
    public void testTabGroupObserver_didMoveTabOutOfGroup() {
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        createTabGroup(tabGroup, TAB_GROUP_ID);
        assertTrue(mMediator.onReset(tabGroup));

        // Simulate moving mTab2 out of group so group now only has mTab1.
        List<Tab> remainingTabs = new ArrayList<>(Arrays.asList(mTab1));
        mockTabsInGroup(TAB_GROUP_ID, remainingTabs);

        mTabGroupObserverCaptor.getValue().didMoveTabOutOfGroup(mTab2, TAB_GROUP_ID);

        // Header title should update to reflect 1 tab.
        assertEquals(
                TabGroupTitleUtils.getDefaultTitle(mActivity, 1),
                mModel.get(TabGridDialogProperties.HEADER_TITLE));
    }

    @Test
    public void testTabGroupObserver_didMoveTabOutOfGroup_LastTabClosesDialog() {
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1));
        createTabGroup(tabGroup, TAB_GROUP_ID);
        assertTrue(mMediator.onReset(tabGroup));

        // Simulate moving the last tab out of the group.
        mockTabsInGroup(TAB_GROUP_ID, List.of());

        mTabGroupObserverCaptor.getValue().didMoveTabOutOfGroup(mTab1, TAB_GROUP_ID);

        // Verify dialog is hidden/dismissed.
        assertFalse(mModel.get(TabGridDialogProperties.IS_DIALOG_VISIBLE));
    }

    @Test
    public void testTabGroupObserver_didMoveTabOutOfGroup_DifferentGroup() {
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        createTabGroup(tabGroup, TAB_GROUP_ID);
        assertTrue(mMediator.onReset(tabGroup));

        String originalTitle = mModel.get(TabGridDialogProperties.HEADER_TITLE);

        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE);
        TabGroupId otherGroupId = TabGroupId.generateNew();
        mTabGroupObserverCaptor.getValue().didMoveTabOutOfGroup(tab3, otherGroupId);

        // Header title should remain unchanged since the tab was moved out of a different group.
        assertEquals(originalTitle, mModel.get(TabGridDialogProperties.HEADER_TITLE));
    }

    @Test
    public void testTabGroupObserver_didMergeTabToGroup() {
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1));
        createTabGroup(tabGroup, TAB_GROUP_ID);
        assertTrue(mMediator.onReset(tabGroup));

        // Merge mTab2 into the current group.
        List<Tab> mergedTabs = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        mockTabsInGroup(TAB_GROUP_ID, mergedTabs);
        when(mTab2.getTabGroupId()).thenReturn(TAB_GROUP_ID);

        mTabGroupObserverCaptor.getValue().didMergeTabToGroup(mTab2, /* isDestinationTab= */ false);

        // Header title should update to reflect 2 tabs.
        assertEquals(
                TabGroupTitleUtils.getDefaultTitle(mActivity, 2),
                mModel.get(TabGridDialogProperties.HEADER_TITLE));
    }

    @Test
    public void testTabGroupObserver_didMergeTabToGroup_DifferentGroup() {
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1));
        createTabGroup(tabGroup, TAB_GROUP_ID);
        assertTrue(mMediator.onReset(tabGroup));

        // Merge a tab into a different group.
        TabGroupId otherGroupId = TabGroupId.generateNew();
        when(mTab2.getTabGroupId()).thenReturn(otherGroupId);

        mTabGroupObserverCaptor.getValue().didMergeTabToGroup(mTab2, /* isDestinationTab= */ false);

        // Header title should remain 1 tab.
        assertEquals(
                TabGroupTitleUtils.getDefaultTitle(mActivity, 1),
                mModel.get(TabGridDialogProperties.HEADER_TITLE));
    }

    @Test
    public void destroy() {
        mMediator.destroy();

        verify(mTabModel).removeObserver(mTabModelObserverCaptor.capture());
        assertFalse(UndoBarCallbackHost.hasCallbacks(mTabModel));
        assertFalse(mCurrentTabModelSupplier.hasObservers());
        verify(mDesktopWindowStateManager).removeObserver(mMediator);
        verify(mMessagingBackendService).removePersistentMessageObserver(any());
    }

    @Test
    public void testUpdateShareData_OffTheRecord() {
        assertFalse(mModel.get(TabGridDialogProperties.SHOW_SHARE_BUTTON));
        assertFalse(mModel.get(TabGridDialogProperties.SHOW_IMAGE_TILES));
        assertFalse(mModel.get(TabGridDialogProperties.SHOW_SEND_FEEDBACK));

        resetForDataSharing(/* isShared= */ true, GROUP_MEMBER1);
        verify(mSharedImageTilesCoordinator)
                .onGroupMembersChanged(COLLABORATION_ID1, List.of(GROUP_MEMBER1));

        when(mTabModel.isOffTheRecord()).thenReturn(true);
        assertTrue(mMediator.onReset(new ArrayList<>(Arrays.asList(mTab1, mTab2))));
        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(mModel.get(TabGridDialogProperties.SHOW_SHARE_BUTTON));
        assertFalse(mModel.get(TabGridDialogProperties.SHOW_IMAGE_TILES));
        assertFalse(mModel.get(TabGridDialogProperties.SHOW_SEND_FEEDBACK));
        verify(mSharedImageTilesCoordinator).onGroupMembersChanged(null, null);
    }

    @Test
    public void testShowOrUpdateCollaborationActivityMessageCard() {
        assertFalse(mModel.get(TabGridDialogProperties.SHOW_SHARE_BUTTON));
        assertFalse(mModel.get(TabGridDialogProperties.SHOW_IMAGE_TILES));

        FeatureOverrides.newBuilder()
                .enable(ChromeFeatureList.DATA_SHARING)
                .param(TabGridDialogMediator.SHOW_SEND_FEEDBACK_PARAM, true)
                .apply();

        when(mDialogController.messageCardExists(MessageType.COLLABORATION_ACTIVITY))
                .thenReturn(true);
        resetForDataSharing(/* isShared= */ true, GROUP_MEMBER1, GROUP_MEMBER2);
        assertFalse(mModel.get(TabGridDialogProperties.SHOW_SHARE_BUTTON));
        assertTrue(mModel.get(TabGridDialogProperties.SHOW_IMAGE_TILES));
        assertTrue(mModel.get(TabGridDialogProperties.SHOW_SEND_FEEDBACK));
        verify(mSharedImageTilesCoordinator)
                .onGroupMembersChanged(COLLABORATION_ID1, List.of(GROUP_MEMBER1, GROUP_MEMBER2));
        verify(mDialogController, never()).addMessageCardItem(/* position= */ eq(0), any());

        // Reset with null first as reusing the same TabGroupId does not reset the observer.
        when(mServiceStatus.isAllowedToCreate()).thenReturn(false);
        assertFalse(mMediator.onReset(null));
        when(mDialogController.messageCardExists(MessageType.COLLABORATION_ACTIVITY))
                .thenReturn(false);
        resetForDataSharing(/* isShared= */ false);
        verify(mDialogController).removeMessageCardItem(MessageType.COLLABORATION_ACTIVITY);
        verify(mSharedImageTilesCoordinator).onGroupMembersChanged(null, null);
        assertFalse(mModel.get(TabGridDialogProperties.SHOW_SHARE_BUTTON));
        assertEquals(
                R.string.tab_grid_share_button_text,
                mModel.get(TabGridDialogProperties.SHARE_BUTTON_STRING_RES));
        assertFalse(mModel.get(TabGridDialogProperties.SHOW_IMAGE_TILES));
        when(mServiceStatus.isAllowedToCreate()).thenReturn(true);

        // Reset with null first as reusing the same TabGroupId does not reset the observer.
        assertFalse(mMediator.onReset(null));
        when(mDialogController.messageCardExists(MessageType.COLLABORATION_ACTIVITY))
                .thenReturn(false);
        resetForDataSharing(/* isShared= */ false);
        verify(mDialogController).removeMessageCardItem(MessageType.COLLABORATION_ACTIVITY);
        verify(mSharedImageTilesCoordinator).onGroupMembersChanged(null, null);
        assertTrue(mModel.get(TabGridDialogProperties.SHOW_SHARE_BUTTON));
        assertEquals(
                R.string.tab_grid_share_button_text,
                mModel.get(TabGridDialogProperties.SHARE_BUTTON_STRING_RES));
        assertFalse(mModel.get(TabGridDialogProperties.SHOW_IMAGE_TILES));
        assertFalse(mModel.get(TabGridDialogProperties.SHOW_SEND_FEEDBACK));

        FeatureOverrides.newBuilder()
                .enable(ChromeFeatureList.DATA_SHARING)
                .param(TabGridDialogMediator.SHOW_SEND_FEEDBACK_PARAM, false)
                .apply();

        // Reset with null first as reusing the same TabGroupId does not reset the observer.
        assertFalse(mMediator.onReset(null));
        when(mDialogController.messageCardExists(MessageType.COLLABORATION_ACTIVITY))
                .thenReturn(false);
        resetForDataSharing(/* isShared= */ true, GROUP_MEMBER1);
        verify(mDialogController)
                .addMessageCardItem(/* position= */ eq(0), mMessageCardModelCaptor.capture());
        assertFalse(mModel.get(TabGridDialogProperties.SHOW_SHARE_BUTTON));
        assertFalse(mModel.get(TabGridDialogProperties.SHOW_SEND_FEEDBACK));
        assertTrue(mModel.get(TabGridDialogProperties.SHOW_IMAGE_TILES));
        String text = mMessageCardModelCaptor.getValue().get(DESCRIPTION_TEXT).toString();
        assertTrue(text, text.contains("4"));

        reset(mDialogController);
        mockPersistentMessages(/* added= */ 1, /* navigated= */ 2, /* removed= */ 5);
        verify(mMessagingBackendService)
                .addPersistentMessageObserver(mPersistentMessageObserverCaptor.capture());
        mPersistentMessageObserverCaptor
                .getValue()
                .displayPersistentMessage(makePersistentMessage(CollaborationEvent.TAB_REMOVED));
        verify(mDialogController)
                .addMessageCardItem(/* position= */ eq(0), mMessageCardModelCaptor.capture());
        text = mMessageCardModelCaptor.getValue().get(DESCRIPTION_TEXT).toString();
        assertFalse(text, text.contains("4"));
        assertTrue(text, text.contains("5"));

        reset(mDialogController);
        mockPersistentMessages(/* added= */ 0, /* navigated= */ 2, /* removed= */ 5);
        mPersistentMessageObserverCaptor
                .getValue()
                .hidePersistentMessage(makePersistentMessage(CollaborationEvent.TAB_ADDED));
        verify(mDialogController)
                .addMessageCardItem(/* position= */ eq(0), mMessageCardModelCaptor.capture());
        text = mMessageCardModelCaptor.getValue().get(DESCRIPTION_TEXT).toString();
        // Shows "new" as a combination of added (1 -> 0) and navigated (2 -> 2).
        assertFalse(text, text.contains("3"));
        assertTrue(text, text.contains("2"));
    }

    @Test
    public void testShowSendFeedback_PolicyDisabled() {
        FeatureOverrides.newBuilder()
                .enable(ChromeFeatureList.DATA_SHARING)
                .param(TabGridDialogMediator.SHOW_SEND_FEEDBACK_PARAM, true)
                .apply();

        when(mFeedbackPolicyManager.isUserFeedbackAllowed()).thenReturn(false);

        resetForDataSharing(/* isShared= */ true, GROUP_MEMBER1, GROUP_MEMBER2);
        assertFalse(mModel.get(TabGridDialogProperties.SHOW_SEND_FEEDBACK));
        mModel.get(TabGridDialogProperties.SEND_FEEDBACK_RUNNABLE).run();
        verify(mHelpAndFeedbackLauncher, never()).showFeedback(any(), any(), any());
        assertEquals(0, mActionTester.getActionCount("TabGridDialog.SendFeedback"));
    }

    @Test
    public void testCollaborationActivityMessageCard_Dismiss() {
        when(mDialogController.messageCardExists(MessageType.COLLABORATION_ACTIVITY))
                .thenReturn(false);
        resetForDataSharing(/* isShared= */ true, GROUP_MEMBER1);
        verify(mDialogController)
                .addMessageCardItem(
                        /* position= */ eq(0), mCollaborationActivityMessageCardCaptor.capture());

        mCollaborationActivityMessageCardCaptor
                .getValue()
                .get(MESSAGE_SERVICE_DISMISS_ACTION_PROVIDER)
                .dismiss(MessageType.COLLABORATION_ACTIVITY);

        verify(mDialogController).removeMessageCardItem(MessageType.COLLABORATION_ACTIVITY);
        verifyClearDirtyMessagesForGroup();
        assertEquals(
                1,
                mActionTester.getActionCount("TabGridDialog.CollaborationActivityCard.Dismissed"));
        assertEquals(
                0, mActionTester.getActionCount("TabGridDialog.CollaborationActivityCard.Clicked"));
    }

    @Test
    public void testCollaborationActivityMessageCard_ClickNoCollaboration() {
        resetForDataSharing(/* isShared= */ true, GROUP_MEMBER1);
        verify(mDialogController)
                .addMessageCardItem(
                        /* position= */ eq(0), mCollaborationActivityMessageCardCaptor.capture());

        verify(mDataSharingService).addObserver(mSharingObserverCaptor.capture());
        mSharingObserverCaptor.getValue().onGroupRemoved(COLLABORATION_ID1);

        mCollaborationActivityMessageCardCaptor
                .getValue()
                .get(MESSAGE_SERVICE_ACTION_PROVIDER)
                .action();

        verify(mDataSharingTabManager, never()).showRecentActivity(any(), anyString());
        verify(mDialogController, atLeastOnce())
                .removeMessageCardItem(MessageType.COLLABORATION_ACTIVITY);
        verifyClearDirtyMessagesForGroup();
    }

    @Test
    public void testBottomSheetTriggered() {
        when(mTracker.wouldTriggerHelpUi(FeatureConstants.TAB_GROUP_SHARE_NOTICE_FEATURE))
                .thenReturn(true);
        when(mTracker.shouldTriggerHelpUi(FeatureConstants.TAB_GROUP_SHARE_NOTICE_FEATURE))
                .thenReturn(true);
        when(mBottomSheetController.requestShowContentWithResult(any(), eq(true)))
                .thenReturn(ShowContentResult.SHOWN);
        resetForDataSharing(/* isShared= */ true, GROUP_MEMBER1);
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        createTabGroup(tabGroup, TAB_GROUP_ID);

        assertTrue(mMediator.onReset(tabGroup));
        RobolectricUtil.runAllBackgroundAndUi();

        // We expect 2 invocations due to the #resetForDataSharing call.
        verify(mBottomSheetController, times(2)).requestShowContentWithResult(any(), eq(true));
        verify(mTracker, times(2))
                .shouldTriggerHelpUi(FeatureConstants.TAB_GROUP_SHARE_NOTICE_FEATURE);
    }

    @Test
    public void testBottomSheetNotTriggered() {
        resetForDataSharing(/* isShared= */ false, GROUP_MEMBER1);
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        createTabGroup(tabGroup, TAB_GROUP_ID);

        assertTrue(mMediator.onReset(tabGroup));
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mBottomSheetController, never()).requestShowContentWithResult(any(), anyBoolean());
        verify(mTracker, never()).wouldTriggerHelpUi(anyString());
        verify(mTracker, never()).shouldTriggerHelpUi(anyString());
    }

    @Test
    public void testCollaborationActivityMessageCard_Click() {
        when(mDialogController.messageCardExists(MessageType.COLLABORATION_ACTIVITY))
                .thenReturn(false);
        resetForDataSharing(/* isShared= */ true, GROUP_MEMBER1);
        verify(mDialogController)
                .addMessageCardItem(
                        /* position= */ eq(0), mCollaborationActivityMessageCardCaptor.capture());

        mCollaborationActivityMessageCardCaptor
                .getValue()
                .get(MESSAGE_SERVICE_ACTION_PROVIDER)
                .action();

        verify(mDataSharingTabManager).showRecentActivity(mActivity, COLLABORATION_ID1);
        verifyClearDirtyMessagesForGroup();
        assertEquals(
                1, mActionTester.getActionCount("TabGridDialog.CollaborationActivityCard.Clicked"));
        assertEquals(
                0,
                mActionTester.getActionCount("TabGridDialog.CollaborationActivityCard.Dismissed"));
    }

    @Test
    public void testSetGridContentSensitivity() {
        assertFalse(mModel.get(TabGridDialogProperties.IS_CONTENT_SENSITIVE));
        mMediator.setGridContentSensitivity(/* contentIsSensitive= */ true);
        assertTrue(mModel.get(TabGridDialogProperties.IS_CONTENT_SENSITIVE));
        mMediator.setGridContentSensitivity(/* contentIsSensitive= */ false);
        assertFalse(mModel.get(TabGridDialogProperties.IS_CONTENT_SENSITIVE));
    }

    private void remakeMediator(@TabComponentId int componentId, boolean withAnimSource) {
        if (mMediator != null) {
            mMediator.destroy();
        }
        mMediator =
                new TabGridDialogMediator(
                        mActivity,
                        mWindowAndroid,
                        mDialogController,
                        mModel,
                        mCurrentTabModelSupplier,
                        mRecyclerViewPositionSupplier,
                        withAnimSource ? mAnimationSourceViewProvider : null,
                        mSnackbarManager,
                        mBottomSheetController,
                        mSharedImageTilesCoordinator,
                        mDataSharingTabManager,
                        componentId,
                        mShowColorPickerPopupRunnable,
                        mModalDialogManager,
                        mDesktopWindowStateManager,
                        mTabBookmarkerSupplier,
                        mShareDelegateSupplier);
    }

    @Test
    public void onReset_NullAfterSharedGroup() {
        resetForDataSharing(/* isShared= */ true, GROUP_MEMBER1);
        assertFalse(mMediator.onReset(null));

        verify(mDialogController).removeMessageCardItem(MessageType.COLLABORATION_ACTIVITY);
    }

    @Test
    public void onAppHeaderStateChange_setAppHeaderHeight() {
        // App header height not set.
        assertThat(mModel.get(TabGridDialogProperties.APP_HEADER_HEIGHT), equalTo(0));
        // Rect with height = 10.
        Rect headerRect = new Rect(0, 0, 10, 10);
        AppHeaderState state = new AppHeaderState(headerRect, headerRect, true);
        when(mDesktopWindowStateManager.getAppHeaderState()).thenReturn(state);

        mMediator.onAppHeaderStateChanged(state);

        assertThat(mModel.get(TabGridDialogProperties.APP_HEADER_HEIGHT), equalTo(10));
    }

    @Test
    public void onLongPress_tabGroupParityEnabled() {
        CancelLongPressTabItemEventListener cancelLongPress =
                TabGridDialogMediator.onLongPressEvent(
                        TAB1_ID, mCardView, mTabGridContextMenuCoordinator);
        verify(mTabGridContextMenuCoordinator).showMenu(any(), eq(TAB1_ID), anyBoolean());

        assertNotNull(cancelLongPress);
        cancelLongPress.cancelLongPress();
        verify(mTabGridContextMenuCoordinator).dismiss();
    }

    @Test
    public void testSuppressAccessibility() {
        assertFalse(mModel.get(SUPPRESS_ACCESSIBILITY));

        verify(mBottomSheetController).addObserver(mBottomSheetObserverCaptor.capture());
        mBottomSheetObserverCaptor.getValue().onSheetOpened(StateChangeReason.NONE);
        assertTrue(mModel.get(SUPPRESS_ACCESSIBILITY));

        mBottomSheetObserverCaptor.getValue().onSheetClosed(StateChangeReason.NONE);
        assertFalse(mModel.get(SUPPRESS_ACCESSIBILITY));
    }

    private void resetForDataSharing(boolean isShared, GroupMember... members) {
        List<Tab> tabGroup = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        createTabGroup(tabGroup, TAB_GROUP_ID);

        GroupData groupData = SharedGroupTestHelper.newGroupData(COLLABORATION_ID1, members);
        if (isShared) {
            when(mCollaborationService.getGroupData(COLLABORATION_ID1)).thenReturn(groupData);
        } else {
            when(mCollaborationService.getGroupData(any())).thenReturn(null);
        }

        setupSyncedGroup(isShared);

        assertTrue(mMediator.onReset(tabGroup));
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mDataSharingService, atLeastOnce())
                .addObserver(mDataSharingServiceObserverCaptor.capture());
        DataSharingService.Observer observer = mDataSharingServiceObserverCaptor.getValue();
        assertNotNull(observer);
        if (isShared) {
            observer.onGroupChanged(groupData);
        } else {
            observer.onGroupRemoved(COLLABORATION_ID1);
        }
    }

    private void setupSyncedGroup(boolean isShared) {
        SavedTabGroup savedTabGroup = new SavedTabGroup();
        savedTabGroup.title = GROUP_TITLE;
        savedTabGroup.collaborationId = isShared ? COLLABORATION_ID1 : null;
        when(mTabGroupSyncService.getGroup(any(LocalTabGroupId.class))).thenReturn(savedTabGroup);
    }

    private Tab prepareTab(int id, String title) {
        Tab tab = TabUiUnitTestUtils.prepareTab(id, title, GURL.emptyGURL());
        when(tab.isIncognito()).thenReturn(true);
        return tab;
    }

    private TabGridDialogMediator.LegacyUndoEntry showLegacyUndoSnackbar(Tab... tabs) {
        mModel.set(TabGridDialogProperties.IS_DIALOG_VISIBLE, true);
        mTabModelObserverCaptor
                .getValue()
                .onTabClosePending(Arrays.asList(tabs), false, TabClosingSource.UNKNOWN);
        verify(mSnackbarManager, atLeastOnce()).showSnackbar(mSnackbarCaptor.capture());
        return (TabGridDialogMediator.LegacyUndoEntry) mSnackbarCaptor.getValue().getActionData();
    }

    private void verifyUndoSnackbarShown(
            String expectedContent,
            int expectedUmaIdentifier,
            @StringRes int expectedTemplateRes,
            Object expectedActionData) {
        verify(mSnackbarManager).showSnackbar(mSnackbarCaptor.capture());
        Snackbar expectedSnackbar =
                Snackbar.make(
                                expectedContent,
                                mMediator,
                                Snackbar.TYPE_ACTION,
                                expectedUmaIdentifier)
                        .setTemplateText(mActivity.getString(expectedTemplateRes))
                        .setAction(mActivity.getString(R.string.undo), expectedActionData);
        assertEquals(expectedSnackbar, mSnackbarCaptor.getValue());
    }

    private static ClosedTab createClosedTab(
            int id, String title, @Nullable TabGroupId groupId, boolean wasSelected) {
        return new ClosedTab(
                id,
                title,
                groupId,
                /* indexInGroup= */ TabList.INVALID_TAB_INDEX,
                /* modelIndex= */ TabList.INVALID_TAB_INDEX,
                /* pinned= */ false,
                wasSelected);
    }

    private static UndoClosureSnapshot createUndoClosureSnapshot() {
        return UndoClosureSnapshot.forTabModel(
                List.of(
                        createClosedTab(
                                TAB1_ID, "title", /* groupId= */ null, /* wasSelected= */ false)),
                /* groups= */ Collections.emptyMap(),
                /* isTabGroupSyncEnabled= */ false,
                /* isAllTabs= */ false,
                /* entryId= */ TabRestoreEntryId.INVALID_TAB_RESTORE_ENTRY_ID,
                /* closingSource= */ TabClosingSource.UNKNOWN,
                /* undoCallback= */ null);
    }

    private static UndoClosureSnapshot createGroupUndoClosureSnapshot(
            TabGroupId groupId, List<ClosedTab> closedTabs) {
        UndoClosureSnapshot.GroupData groupData =
                new UndoClosureSnapshot.GroupData(
                        GROUP_TITLE,
                        TabGroupColorId.GREY,
                        /* collapsed= */ false,
                        /* isHiding= */ false,
                        /* survivesInModel= */ true,
                        /* savedTabGroupSyncId= */ null);
        return UndoClosureSnapshot.forTabModel(
                closedTabs,
                Map.of(groupId, groupData),
                /* isTabGroupSyncEnabled= */ false,
                /* isAllTabs= */ false,
                /* entryId= */ 1,
                TabClosingSource.UNKNOWN,
                /* undoCallback= */ null);
    }

    private boolean dispatchUndoClosure(TabModel tabModel, UndoClosureSnapshot snapshot) {
        return dispatchUndoClosure(tabModel, snapshot, CallbackUtils.emptyRunnable());
    }

    private boolean dispatchUndoClosure(
            TabModel tabModel, UndoClosureSnapshot snapshot, Runnable cleanupRunnable) {
        mDispatchedSnapshots.add(snapshot);
        UndoBarCallbackHost.setPendingClosure(tabModel, snapshot);
        return UndoBarCallbackHost.dispatchPendingClosure(tabModel, cleanupRunnable);
    }

    private void mockTabsInGroup(TabGroupId tabGroupId, List<Tab> tabs) {
        when(mTabModel.getTabsInGroup(tabGroupId)).thenReturn(tabs);
        when(mTabModel.getTabCountForGroup(tabGroupId)).thenAnswer(inv -> tabs.size());
    }

    private void createTabGroup(List<Tab> tabs, TabGroupId tabGroupId) {
        when(mTabModel.containsTabGroup(tabGroupId)).thenReturn(true);
        mockTabsInGroup(tabGroupId, tabs);
        for (Tab tab : tabs) {
            when(mTabModel.isTabInTabGroup(tab)).thenReturn(true);
            when(tab.getTabGroupId()).thenReturn(tabGroupId);
        }
    }

    private PersistentMessage makePersistentMessage(@CollaborationEvent int collaborationEvent) {
        MessageAttribution attribution = new MessageAttribution();
        attribution.tabMetadata = new TabMessageMetadata();
        attribution.tabMetadata.localTabId = TAB1_ID;
        attribution.tabGroupMetadata = new TabGroupMessageMetadata();
        attribution.tabGroupMetadata.localTabGroupId = LOCAL_TAB_GROUP_ID;
        PersistentMessage message = new PersistentMessage();
        message.attribution = attribution;
        message.collaborationEvent = collaborationEvent;
        return message;
    }

    private void mockPersistentMessages(int added, int navigated, int removed) {
        List<PersistentMessage> messageList = new ArrayList<>();
        for (int i = 0; i < added; i++) {
            messageList.add(makePersistentMessage(CollaborationEvent.TAB_ADDED));
        }
        for (int i = 0; i < navigated; i++) {
            messageList.add(makePersistentMessage(CollaborationEvent.TAB_UPDATED));
        }
        when(mMessagingBackendService.getMessagesForGroup(
                        any(), eq(PersistentNotificationType.DIRTY_TAB)))
                .thenReturn(messageList);

        List<PersistentMessage> tombstonedMessageList = new ArrayList<>();
        for (int i = 0; i < removed; i++) {
            tombstonedMessageList.add(makePersistentMessage(CollaborationEvent.TAB_REMOVED));
        }
        when(mMessagingBackendService.getMessages(eq(PersistentNotificationType.TOMBSTONED)))
                .thenReturn(tombstonedMessageList);
    }

    private void verifyClearDirtyMessagesForGroup() {
        verify(mMessagingBackendService)
                .clearDirtyTabMessagesForGroup(
                        argThat(collaborationId -> collaborationId.equals(COLLABORATION_ID1)));
    }

    private static class TestKeyboardVisibilityDelegate extends KeyboardVisibilityDelegate {
        void notifyForTesting(boolean isObscuring) {
            notifyListeners(isObscuring);
        }
    }
}
