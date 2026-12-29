// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.ACTION_CLICK;
import static androidx.test.espresso.matcher.ViewMatchers.assertThat;

import static org.hamcrest.CoreMatchers.equalTo;
import static org.hamcrest.CoreMatchers.instanceOf;
import static org.hamcrest.CoreMatchers.not;
import static org.hamcrest.Matchers.contains;
import static org.hamcrest.Matchers.hasItems;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.ArgumentMatchers.argThat;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.refEq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.tabmodel.TabGroupTitleUtils.UNSET_TAB_GROUP_TITLE;
import static org.chromium.chrome.browser.tasks.tab_management.MessageCardViewProperties.MESSAGE_TYPE;
import static org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.CARD_ALPHA;
import static org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.CARD_TYPE;
import static org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.ModelType.ARCHIVED_TAB_GROUP;
import static org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.ModelType.MESSAGE;
import static org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.ModelType.TAB;
import static org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.ModelType.TAB_GROUP;
import static org.chromium.chrome.browser.tasks.tab_management.TabSwitcherMessageManager.MessageType.ARCHIVED_TABS_MESSAGE;
import static org.chromium.chrome.browser.tasks.tab_management.TabSwitcherMessageManager.MessageType.FOR_TESTING;
import static org.chromium.chrome.browser.tasks.tab_management.TabSwitcherMessageManager.MessageType.IPH;
import static org.chromium.chrome.browser.tasks.tab_management.TabSwitcherMessageManager.MessageType.PRICE_MESSAGE;
import static org.chromium.chrome.browser.tasks.tab_management.UiTypeHelper.isMessageCard;

import android.app.Activity;
import android.content.ComponentCallbacks;
import android.content.Context;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.graphics.Bitmap;
import android.graphics.Rect;
import android.os.Build;
import android.os.Bundle;
import android.os.SystemClock;
import android.util.Pair;
import android.util.Size;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.accessibility.AccessibilityNodeInfo;
import android.view.accessibility.AccessibilityNodeInfo.AccessibilityAction;

import androidx.annotation.IdRes;
import androidx.annotation.IntDef;
import androidx.annotation.Nullable;
import androidx.annotation.StringRes;
import androidx.core.view.accessibility.AccessibilityNodeInfoCompat;
import androidx.recyclerview.widget.GridLayoutManager;
import androidx.recyclerview.widget.ItemTouchHelper;
import androidx.recyclerview.widget.RecyclerView;
import androidx.test.core.app.ApplicationProvider;

import com.google.protobuf.ByteString;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.Spy;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.mockito.stubbing.Answer;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;

import org.chromium.base.Callback;
import org.chromium.base.CallbackUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.FeatureOverrides;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.build.BuildConfig;
import org.chromium.chrome.browser.actor.ui.ActorUiTabController;
import org.chromium.chrome.browser.actor.ui.ActorUiTabController.ActorOverlayState;
import org.chromium.chrome.browser.actor.ui.ActorUiTabController.HandoffButtonState;
import org.chromium.chrome.browser.actor.ui.ActorUiTabController.UiTabState;
import org.chromium.chrome.browser.actor.ui.TabIndicatorStatus;
import org.chromium.chrome.browser.collaboration.CollaborationServiceFactory;
import org.chromium.chrome.browser.compositor.overlays.strip.TabUnderlineManager;
import org.chromium.chrome.browser.data_sharing.DataSharingServiceFactory;
import org.chromium.chrome.browser.data_sharing.DataSharingTabManager;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestrator;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.optimization_guide.OptimizationGuideBridge;
import org.chromium.chrome.browser.optimization_guide.OptimizationGuideBridge.OptimizationGuideCallback;
import org.chromium.chrome.browser.optimization_guide.OptimizationGuideBridgeFactory;
import org.chromium.chrome.browser.optimization_guide.OptimizationGuideBridgeFactoryJni;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.price_tracking.PriceTrackingFeatures;
import org.chromium.chrome.browser.price_tracking.PriceTrackingUtilities;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.UnifiedConsentServiceBridge;
import org.chromium.chrome.browser.tab.SplitViewPosition;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab.state.PersistedTabDataConfiguration;
import org.chromium.chrome.browser.tab.state.ShoppingPersistedTabData;
import org.chromium.chrome.browser.tab.state.ShoppingPersistedTabData.PriceDrop;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeatures;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeaturesJni;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tab_ui.TabContentManagerThumbnailProvider;
import org.chromium.chrome.browser.tab_ui.TabListFaviconProvider;
import org.chromium.chrome.browser.tab_ui.TabListFaviconProvider.TabFavicon;
import org.chromium.chrome.browser.tab_ui.TabListFaviconProvider.TabFaviconMetadata;
import org.chromium.chrome.browser.tab_ui.TabListMode;
import org.chromium.chrome.browser.tab_ui.ThumbnailFetcher;
import org.chromium.chrome.browser.tab_ui.ThumbnailProvider;
import org.chromium.chrome.browser.tab_ui.ThumbnailProvider.MultiThumbnailMetadata;
import org.chromium.chrome.browser.tab_ui.undo_tab_close_snackbar.UndoBarExplicitTrigger;
import org.chromium.chrome.browser.tabmodel.SplitTabData;
import org.chromium.chrome.browser.tabmodel.TabClosingSource;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabGroupMergeNotificationType;
import org.chromium.chrome.browser.tabmodel.TabGroupObserver;
import org.chromium.chrome.browser.tabmodel.TabGroupObserver.DidRemoveTabGroupReason;
import org.chromium.chrome.browser.tabmodel.TabGroupTitleUtils;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelActionListener;
import org.chromium.chrome.browser.tabmodel.TabModelActionListener.DialogType;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.tabmodel.TabRemover;
import org.chromium.chrome.browser.tabmodel.TabUiUnitTestUtils;
import org.chromium.chrome.browser.tabmodel.TabUngrouper;
import org.chromium.chrome.browser.tasks.tab_management.PriceMessageService.PriceTabData;
import org.chromium.chrome.browser.tasks.tab_management.TabActionButtonData.TabActionButtonType;
import org.chromium.chrome.browser.tasks.tab_management.TabGridItemLongPressOrchestrator.OnLongPressTabItemEventListener;
import org.chromium.chrome.browser.tasks.tab_management.TabGridItemTouchHelperCallback.UngroupBarStatusHandler;
import org.chromium.chrome.browser.tasks.tab_management.TabListMediator.ShoppingPersistedTabDataFetcher;
import org.chromium.chrome.browser.tasks.tab_management.TabListMediator.TabListItemOnClickListenerProvider;
import org.chromium.chrome.browser.tasks.tab_management.TabListMediator.TabListLayoutType;
import org.chromium.chrome.browser.tasks.tab_management.TabListModel.AnimationStatus;
import org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties;
import org.chromium.chrome.browser.tasks.tab_management.TabProperties.TabActionState;
import org.chromium.chrome.browser.tasks.tab_management.TabProperties.UiType;
import org.chromium.chrome.browser.tasks.tab_management.TabSwitcherMessageManager.MessageType;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.FlatTabListDataProvider;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.GroupedTabListDataProvider;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.TabGroupItem;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.TabItem;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.TabListDataObserver;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.TabListDataObserver.PayloadType;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.TabListDataProvider;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.TabListItem;
import org.chromium.chrome.browser.tasks.tab_management.labels.TabCardLabelData;
import org.chromium.chrome.browser.tasks.tab_management.labels.TabCardLabelType;
import org.chromium.chrome.browser.tasks.tab_management.vertical_tabs.VerticalTabItemHoverController.TabHoverListener;
import org.chromium.chrome.browser.tasks.tab_management.vertical_tabs.VerticalTabListProperties.RailCollapseState;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.browser_ui.util.motion.MotionEventInfo;
import org.chromium.components.browser_ui.util.motion.MotionEventTestUtils;
import org.chromium.components.browser_ui.widget.ActionConfirmationResult;
import org.chromium.components.browser_ui.widget.BrowserUiListMenuUtils;
import org.chromium.components.browser_ui.widget.list_view.FakeListViewTouchTracker;
import org.chromium.components.browser_ui.widget.list_view.ListViewTouchTracker;
import org.chromium.components.browser_ui.widget.selectable_list.SelectionDelegate;
import org.chromium.components.collaboration.CollaborationService;
import org.chromium.components.collaboration.CollaborationServiceShareOrManageEntryPoint;
import org.chromium.components.collaboration.ServiceStatus;
import org.chromium.components.commerce.PriceTracking.BuyableProduct;
import org.chromium.components.commerce.PriceTracking.PriceTrackingData;
import org.chromium.components.commerce.PriceTracking.ProductPrice;
import org.chromium.components.data_sharing.DataSharingService;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.optimization_guide.OptimizationGuideDecision;
import org.chromium.components.optimization_guide.proto.CommonTypesProto.Any;
import org.chromium.components.optimization_guide.proto.HintsProto;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.split_tabs.SplitTabLayout;
import org.chromium.components.split_tabs.SplitTabVisualData;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupColorPickerUtils;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tabs.TabAlert;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.content_public.browser.NavigationController;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.ListObservable;
import org.chromium.ui.modelutil.ListObservable.ListObserver;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModel.ReadableObjectPropertyKey;
import org.chromium.ui.modelutil.PropertyObservable;
import org.chromium.ui.modelutil.SimpleRecyclerViewAdapter;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.Collection;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.TreeMap;
import java.util.concurrent.TimeUnit;
import java.util.function.Supplier;

/** Tests for {@link TabListMediator}. */
// TODO(567604165): Remove mocking of Views / Activities
@SuppressWarnings({"ConstantConditions", "DirectInvocationOnMock", "DoNotMock"})
@RunWith(BaseRobolectricTestRunner.class)
@Config(
        instrumentedPackages = {
            "androidx.recyclerview.widget.RecyclerView" // required to mock final
        })
@EnableFeatures(ChromeFeatureList.ANDROID_TAB_UI_REFACTOR)
@DisableFeatures({
    ChromeFeatureList.DATA_SHARING,
    ChromeFeatureList.DATA_SHARING_JOIN_ONLY,
    ChromeFeatureList.GLIC
})
public class TabListMediatorUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.LENIENT);

    private static final String TAB1_TITLE = "Tab1";
    private static final String TAB2_TITLE = "Tab2";
    private static final String TAB3_TITLE = "Tab3";
    private static final String TAB4_TITLE = "Tab4";
    private static final String TAB5_TITLE = "Tab5";
    private static final String TAB6_TITLE = "Tab6";
    private static final String TAB7_TITLE = "Tab7";
    private static final String NEW_TITLE = "New title";
    private static final String CUSTOMIZED_DIALOG_TITLE1 = "Cool Tabs";
    private static final GURL TAB1_URL = JUnitTestGURLs.URL_1;
    private static final GURL TAB2_URL = JUnitTestGURLs.URL_2;
    private static final GURL TAB3_URL = JUnitTestGURLs.URL_3;
    private static final GURL TAB4_URL = JUnitTestGURLs.RED_1;
    private static final GURL TAB5_URL = JUnitTestGURLs.RED_2;
    private static final GURL TAB6_URL = JUnitTestGURLs.RED_3;
    private static final GURL TAB7_URL = JUnitTestGURLs.URL_1;
    private static final String NEW_URL = JUnitTestGURLs.EXAMPLE_URL.getSpec();
    private static final int COLOR_2 = 1;
    private static final int TAB1_ID = 456;
    private static final int TAB2_ID = 789;
    private static final int TAB3_ID = 123;
    private static final int TAB4_ID = 290;
    private static final int TAB5_ID = 147;
    private static final int TAB6_ID = 258;
    private static final int TAB7_ID = 369;
    private static final int POSITION1 = 0;
    private static final int POSITION2 = 1;
    private static final String COLLABORATION_ID1 = "A";
    private static final String GROUP_TITLE = "My Group";
    private static final TabGroupId TAB_GROUP_ID = TabGroupId.generateNew();
    private static final SplitTabId SPLIT_TAB_ID = SplitTabId.generateNew();
    private static final SplitTabVisualData SPLIT_VISUAL_DATA =
            new SplitTabVisualData(
                    SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);
    private static final String SYNC_GROUP_ID1 = "sync_group_id1";
    private static final String SYNC_GROUP_ID2 = "sync_group_id2";
    private static final @TabGroupColorId int SYNC_GROUP_COLOR1 = TabGroupColorId.BLUE;
    private static final @TabGroupColorId int SYNC_GROUP_COLOR2 = TabGroupColorId.RED;
    private static final TabListEditorItemSelectionId ITEM1_ID =
            TabListEditorItemSelectionId.createTabId(TAB1_ID);
    private static final TabListEditorItemSelectionId ITEM2_ID =
            TabListEditorItemSelectionId.createTabId(TAB2_ID);
    private static final TabListEditorItemSelectionId ITEM3_ID =
            TabListEditorItemSelectionId.createTabId(TAB3_ID);
    private static final TabListEditorItemSelectionId ITEM4_ID =
            TabListEditorItemSelectionId.createTabGroupSyncId(SYNC_GROUP_ID1);
    private static final TabListEditorItemSelectionId ITEM_GROUP_ID =
            TabListEditorItemSelectionId.createTabGroupId(TAB_GROUP_ID);

    public static final PropertyKey[] TAB_GRID_SELECTABLE_KEYS =
            new PropertyKey[] {
                TabProperties.TAB_ACTION_BUTTON_DATA,
                TabProperties.TAB_CLICK_LISTENER,
                TabProperties.TAB_LONG_CLICK_LISTENER,
                TabProperties.IS_SELECTED,
            };

    public static final PropertyKey[] TAB_GRID_CLOSABLE_KEYS =
            new PropertyKey[] {
                TabProperties.TAB_ACTION_BUTTON_DATA,
                TabProperties.TAB_CLICK_LISTENER,
                TabProperties.TAB_LONG_CLICK_LISTENER,
                TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER,
                TabProperties.ACTION_BUTTON_DESCRIPTION_TEXT_RESOLVER,
                TabProperties.IS_SELECTED,
            };

    private static final BuyableProduct BUYABLE_PRODUCT_PROTO_INITIAL =
            BuyableProduct.newBuilder()
                    .setCurrentPrice(createProductPrice(123456789012345L, "USD"))
                    .build();

    private static final PriceTrackingData PRICE_TRACKING_BUYABLE_PRODUCT_INITIAL =
            PriceTrackingData.newBuilder().setBuyableProduct(BUYABLE_PRODUCT_PROTO_INITIAL).build();
    private static final Any ANY_BUYABLE_PRODUCT_INITIAL =
            Any.newBuilder()
                    .setValue(
                            ByteString.copyFrom(
                                    PRICE_TRACKING_BUYABLE_PRODUCT_INITIAL.toByteArray()))
                    .build();
    private static final Any ANY_EMPTY = Any.newBuilder().build();

    @IntDef({
        TabListMediatorType.TAB_SWITCHER,
        TabListMediatorType.TAB_STRIP,
        TabListMediatorType.TAB_GRID_DIALOG,
        TabListMediatorType.VERTICAL_TABS
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface TabListMediatorType {
        int TAB_SWITCHER = 0;
        int TAB_STRIP = 1;
        int TAB_GRID_DIALOG = 2;
        int VERTICAL_TABS = 3;
    }

    @Mock TabContentManager mTabContentManager;
    @Spy TabModel mTabModel;
    @Spy TabModel mIncognitoTabModel;
    @Mock TabListFaviconProvider mTabListFaviconProvider;
    @Mock TabListFaviconProvider.TabFaviconFetcher mTabFaviconFetcher;
    @Mock RecyclerView mRecyclerView;
    @Mock TabListRecyclerView mTabListRecyclerView;
    @Mock RecyclerView.Adapter mAdapter;
    @Mock TabUngrouper mTabUngrouper;
    @Mock TabUngrouper mIncognitoTabUngrouper;
    @Mock TabRemover mTabRemover;
    @Mock TabRemover mIncognitoTabRemover;
    @Mock UngroupBarStatusHandler mUngroupBarStatusHandler;
    @Mock TabListMediator.TabListItemOnClickListenerProvider mTabListItemOnClickListenerProvider;
    @Mock TabFavicon mFavicon;
    @Mock Bitmap mFaviconBitmap;
    @Mock Activity mActivity;
    @Mock TabActionListener mOpenGroupActionListener;
    @Mock GridLayoutManager mGridLayoutManager;
    @Mock GridLayoutManager.SpanSizeLookup mSpanSizeLookup;
    @Mock Profile mProfile;
    @Mock Tracker mTracker;
    @Mock OptimizationGuideBridgeFactory.Natives mOptimizationGuideBridgeFactoryJniMock;
    @Mock OptimizationGuideBridge mOptimizationGuideBridge;
    @Mock TabListMediator.TabGridAccessibilityHelper mTabGridAccessibilityHelper;
    @Mock TemplateUrlService mTemplateUrlService;
    @Mock PriceWelcomeMessageController mPriceWelcomeMessageController;
    @Mock ShoppingPersistedTabData mShoppingPersistedTabData;
    @Mock SelectionDelegate<TabListEditorItemSelectionId> mSelectionDelegate;
    @Mock ModalDialogManager mModalDialogManager;
    @Mock TabGroupCreationDialogManager mTabGroupCreationDialogManager;
    @Mock DataSharingTabManager mDataSharingTabManager;
    @Mock TabGroupSyncFeatures.Natives mTabGroupSyncFeaturesJniMock;
    @Mock IdentityServicesProvider mIdentityServicesProvider;
    @Mock IdentityManager mIdentityManager;
    @Mock TabGroupSyncService mTabGroupSyncService;
    @Mock DataSharingService mDataSharingService;
    @Mock CollaborationService mCollaborationService;
    @Mock ServiceStatus mServiceStatus;
    @Mock ActorUiTabController mActorUiTabController;
    @Mock ActorOverlayState mActorOverlayState;
    @Mock HandoffButtonState mHandoffButtonState;
    @Mock UndoBarExplicitTrigger mUndoBarExplicitTrigger;
    @Mock SnackbarManager mSnackbarManager;
    @Mock MultiInstanceOrchestrator mMultiInstanceOrchestrator;
    @Mock PropertyObservable.PropertyObserver<PropertyKey> mPropertyObserver;
    @Mock MotionEvent mMotionEvent;
    @Mock View mItemView1;
    @Mock View mItemView2;
    @Mock View mItemView3;
    @Mock View mItemView4;
    @Mock View mTabView;
    @Mock TabGroupColorViewProvider mTabGroupColorViewProvider;
    @Mock NavigationController mNavigationController;
    @Mock NavigationHandle mNavigationHandle;
    @Mock WebContents mWebContents;
    @Mock PropertyModel mPropertyModel;
    @Mock ThumbnailFetcher mThumbnailFetcher1;
    @Mock ThumbnailFetcher mThumbnailFetcher2;
    @Mock AccessibilityNodeInfo mAccessibilityNodeInfo;
    @Mock Bundle mBundle;
    @Mock ListObserver<Void> mListObserver;
    @Mock TabCardLabelData mTabCardLabelData;
    @Mock SimpleRecyclerViewAdapter.ViewHolder mViewHolder1;
    @Mock SimpleRecyclerViewAdapter.ViewHolder mViewHolder2;
    @Mock TabUnderlineManager mTabUnderlineManager;
    @Mock TabListDataProvider mTabListDataProvider;
    @Mock TabListMediator.RecyclerViewItemAnimationToggle mItemAnimationToggle;

    @Captor ArgumentCaptor<TabModelObserver> mTabModelObserverCaptor;
    @Captor ArgumentCaptor<TabObserver> mTabObserverCaptor;
    @Captor ArgumentCaptor<Callback<TabFavicon>> mCallbackCaptor;
    @Captor ArgumentCaptor<TabGroupObserver> mTabGroupObserverCaptor;
    @Captor ArgumentCaptor<ComponentCallbacks> mComponentCallbacksCaptor;
    @Captor ArgumentCaptor<TabModelActionListener> mTabModelActionListenerCaptor;

    @Captor
    ArgumentCaptor<TemplateUrlService.TemplateUrlServiceObserver> mTemplateUrlServiceObserver;

    @Captor ArgumentCaptor<TabUnderlineManager.Observer> mTabUnderlineObserverCaptor;
    @Captor ArgumentCaptor<TabListDataObserver> mTabListDataObserverCaptor;
    @Captor ArgumentCaptor<MultiThumbnailMetadata> mMultiThumbnailMetadataCaptor;

    private final SettableNullableObservableSupplier<TabModel> mCurrentTabModelSupplier =
            ObservableSuppliers.createNullable();
    private final SettableNonNullObservableSupplier<List<Tab>> mForegroundTabsSupplier =
            ObservableSuppliers.createNonNull(List.of());

    private TabListDataObserver mDataObserver;
    private Tab mTab1;
    private Tab mTab2;
    private TabListMediator mMediator;
    private PrefService mPricePrefs;
    private TabListModel mModelList;
    private TabListConfig mTabListConfig;
    private RecyclerView.ViewHolder mFakeViewHolder1;
    private RecyclerView.ViewHolder mFakeViewHolder2;
    private PriceTabData mPriceTabData;
    private GURL mFaviconUrl;
    private Resources mResources;
    private Context mContext;
    private SavedTabGroup mSavedTabGroup1;
    private SavedTabGroup mSavedTabGroup2;
    private @Nullable ThumbnailProvider mThumbnailProvider;

    private class MediatorBuilder {
        private @Nullable ThumbnailProvider mThumbnailProvider =
                TabListMediatorUnitTest.this.mThumbnailProvider;
        private @Nullable TabListItemOnClickListenerProvider mTabListItemOnClickListenerProvider =
                TabListMediatorUnitTest.this.mTabListItemOnClickListenerProvider;
        private @Nullable TabListConfig mTabListConfig =
                TabListMediatorUnitTest.this.mTabListConfig;
        private @Nullable UngroupBarStatusHandler mUngroupBarStatusHandler;
        private @TabComponentId int mComponentId = TabComponentId.GRID_TAB_SWITCHER;
        private @TabActionState int mTabActionState = TabActionState.CLOSABLE;
        private @Nullable UndoBarExplicitTrigger mUndoBarExplicitTrigger =
                TabListMediatorUnitTest.this.mUndoBarExplicitTrigger;
        private @Nullable SnackbarManager mSnackbarManager;
        private int mAllowedSelectionCount;

        public MediatorBuilder setThumbnailProvider(@Nullable ThumbnailProvider thumbnailProvider) {
            mThumbnailProvider = thumbnailProvider;
            return this;
        }

        public MediatorBuilder setTabListItemOnClickListenerProvider(
                @Nullable TabListItemOnClickListenerProvider provider) {
            mTabListItemOnClickListenerProvider = provider;
            return this;
        }

        public MediatorBuilder setTabListConfig(@Nullable TabListConfig tabListConfig) {
            mTabListConfig = tabListConfig;
            return this;
        }

        public MediatorBuilder setUngroupBarStatusHandler(
                @Nullable UngroupBarStatusHandler ungroupBarStatusHandler) {
            mUngroupBarStatusHandler = ungroupBarStatusHandler;
            return this;
        }

        public MediatorBuilder setComponentId(@TabComponentId int componentId) {
            mComponentId = componentId;
            return this;
        }

        public MediatorBuilder setTabActionState(@TabActionState int tabActionState) {
            mTabActionState = tabActionState;
            return this;
        }

        public MediatorBuilder setUndoBarExplicitTrigger(
                @Nullable UndoBarExplicitTrigger undoBarExplicitTrigger) {
            mUndoBarExplicitTrigger = undoBarExplicitTrigger;
            return this;
        }

        public MediatorBuilder setSnackbarManager(@Nullable SnackbarManager snackbarManager) {
            mSnackbarManager = snackbarManager;
            return this;
        }

        public MediatorBuilder setAllowedSelectionCount(int allowedSelectionCount) {
            mAllowedSelectionCount = allowedSelectionCount;
            return this;
        }

        public TabListMediator build() {
            return new TabListMediator(
                    mActivity,
                    mModelList,
                    mModalDialogManager,
                    mCurrentTabModelSupplier,
                    mThumbnailProvider,
                    mTabListFaviconProvider,
                    () -> mSelectionDelegate,
                    mTabListItemOnClickListenerProvider,
                    mTabListConfig,
                    mUngroupBarStatusHandler,
                    /* priceWelcomeMessageControllerSupplier= */ null,
                    mComponentId,
                    mTabActionState,
                    mDataSharingTabManager,
                    /* onTabGroupCreation= */ null,
                    mUndoBarExplicitTrigger,
                    mSnackbarManager,
                    mAllowedSelectionCount,
                    /* onDragStateChangedListener= */ CallbackUtils.emptyRunnable());
        }
    }

    @Before
    public void setUp() {
        mPricePrefs = PriceTrackingUtilities.createPrefServiceForTesting();
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        UserPrefs.setPrefServiceForTesting(mProfile, mPricePrefs);
        OptimizationGuideBridgeFactoryJni.setInstanceForTesting(
                mOptimizationGuideBridgeFactoryJniMock);
        TabGroupSyncFeaturesJni.setInstanceForTesting(mTabGroupSyncFeaturesJniMock);
        when(mOptimizationGuideBridgeFactoryJniMock.getForProfile(mProfile))
                .thenReturn(mOptimizationGuideBridge);

        IdentityServicesProvider.setInstanceForTests(mIdentityServicesProvider);
        when(mIdentityServicesProvider.getIdentityManager(any())).thenReturn(mIdentityManager);
        MultiInstanceOrchestratorFactory.setInstanceForTesting(mMultiInstanceOrchestrator);
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        DataSharingServiceFactory.setForTesting(mDataSharingService);
        CollaborationServiceFactory.setForTesting(mCollaborationService);
        TabListMediator.setTabGroupCreationDialogManagerForTesting(mTabGroupCreationDialogManager);
        when(mCollaborationService.getServiceStatus()).thenReturn(mServiceStatus);
        when(mServiceStatus.isAllowedToJoin()).thenReturn(true);

        mResources = spy(RuntimeEnvironment.getApplication().getResources());
        mContext = ApplicationProvider.getApplicationContext();
        mContext.setTheme(R.style.Theme_BrowserUI_DayNight);
        when(mActivity.getResources()).thenReturn(mResources);
        when(mActivity.getTheme()).thenReturn(mContext.getTheme());
        when(mResources.getInteger(R.integer.min_screen_width_bucket)).thenReturn(1);

        mFaviconUrl = JUnitTestGURLs.RED_1;

        mTab1 = prepareTab(TAB1_ID, TAB1_TITLE, TAB1_URL);
        mTab2 = prepareTab(TAB2_ID, TAB2_TITLE, TAB2_URL);
        prepareViewHolder(mViewHolder1, TAB1_ID, POSITION1);
        prepareViewHolder(mViewHolder2, TAB2_ID, POSITION2);
        mFakeViewHolder1 = prepareFakeViewHolder(mItemView1, POSITION1);
        mFakeViewHolder2 = prepareFakeViewHolder(mItemView2, POSITION2);
        when(mItemView1.isAttachedToWindow()).thenReturn(true);
        when(mItemView2.isAttachedToWindow()).thenReturn(true);
        List<Tab> tabs1 = List.of(mTab1);
        List<Tab> tabs2 = List.of(mTab2);
        mSavedTabGroup1 = prepareSavedTabGroup(SYNC_GROUP_ID1, GROUP_TITLE, SYNC_GROUP_COLOR1, 1);
        mSavedTabGroup2 = prepareSavedTabGroup(SYNC_GROUP_ID2, "", SYNC_GROUP_COLOR2, 2);

        doNothing().when(mTabContentManager).getTabThumbnailWithCallback(anyInt(), any(), any());
        // Mock that tab restoring stage is over.
        when(mTabModel.isTabStateInitialized()).thenReturn(true);
        when(mIncognitoTabModel.isTabStateInitialized()).thenReturn(true);
        when(mTabModel.getProfile()).thenReturn(mProfile);

        when(mTabModel.getTabUngrouper()).thenReturn(mTabUngrouper);
        when(mIncognitoTabModel.getTabUngrouper()).thenReturn(mIncognitoTabUngrouper);
        when(mTabModel.getTabRemover()).thenReturn(mTabRemover);
        when(mIncognitoTabModel.getTabRemover()).thenReturn(mIncognitoTabRemover);
        when(mTabModel.getForegroundTabsSupplier()).thenReturn(mForegroundTabsSupplier);
        when(mIncognitoTabModel.getForegroundTabsSupplier()).thenReturn(mForegroundTabsSupplier);
        mCurrentTabModelSupplier.set(mTabModel);
        doNothing().when(mTabModel).addObserver(mTabModelObserverCaptor.capture());
        when(mTabModel.getTabAt(POSITION1)).thenReturn(mTab1);
        when(mTabModel.getTabAt(POSITION2)).thenReturn(mTab2);
        when(mTabModel.indexOf(mTab1)).thenReturn(POSITION1);
        when(mTabModel.indexOf(mTab2)).thenReturn(POSITION2);
        when(mTabModel.index()).thenReturn(POSITION1);
        when(mIncognitoTabModel.getTabAt(POSITION1)).thenReturn(mTab1);
        when(mIncognitoTabModel.getTabAt(POSITION2)).thenReturn(mTab2);
        doNothing().when(mTab1).addObserver(mTabObserverCaptor.capture());
        when(mTabModel.index()).thenReturn(0);
        when(mTabModel.iterator()).thenAnswer(_ -> List.of(mTab1, mTab2).iterator());
        when(mTabModel.getCount()).thenReturn(2);
        when(mIncognitoTabModel.iterator()).thenAnswer(_ -> List.of(mTab1, mTab2).iterator());
        when(mIncognitoTabModel.getCount()).thenReturn(2);
        doNothing()
                .when(mTabListFaviconProvider)
                .getFaviconForTabAsync(any(TabFaviconMetadata.class), mCallbackCaptor.capture());
        when(mTabListFaviconProvider.getFaviconFromBitmap(any(Bitmap.class), any(GURL.class)))
                .thenReturn(mFavicon);
        doNothing().when(mTabFaviconFetcher).fetch(mCallbackCaptor.capture());
        when(mTabListFaviconProvider.getDefaultFaviconFetcher(anyBoolean()))
                .thenReturn(mTabFaviconFetcher);
        when(mTabListFaviconProvider.getFaviconForTabFetcher(any(Tab.class)))
                .thenReturn(mTabFaviconFetcher);
        when(mTabListFaviconProvider.getFaviconFromBitmapFetcher(
                        any(Bitmap.class), any(GURL.class)))
                .thenReturn(mTabFaviconFetcher);
        when(mTabModel.getRelatedTabList(TAB1_ID)).thenReturn(tabs1);
        when(mTabModel.getRelatedTabList(TAB2_ID)).thenReturn(tabs2);
        when(mTabListItemOnClickListenerProvider.onTabGroupClicked(any(TabGroupId.class)))
                .thenReturn(mOpenGroupActionListener);
        when(mTabListItemOnClickListenerProvider.onTabGroupClicked(anyString()))
                .thenReturn(mOpenGroupActionListener);
        doAnswer(
                        invocation -> {
                            Supplier<TabActionListener> defaultListenerSupplier =
                                    invocation.getArgument(2);
                            return new TabActionButtonData(
                                    TabActionButtonType.OVERFLOW, defaultListenerSupplier.get());
                        })
                .when(mTabListItemOnClickListenerProvider)
                .getTabGroupActionButtonData(any(), any(), any());
        doNothing().when(mActivity).registerComponentCallbacks(mComponentCallbacksCaptor.capture());
        when(mRecyclerView.getLayoutManager()).thenReturn(mGridLayoutManager);
        when(mGridLayoutManager.getSpanCount())
                .thenReturn(TabListCoordinator.GRID_LAYOUT_SPAN_COUNT_COMPACT);
        when(mGridLayoutManager.getSpanSizeLookup()).thenReturn(mSpanSizeLookup);
        doNothing().when(mTemplateUrlService).addObserver(mTemplateUrlServiceObserver.capture());
        when(mTabListFaviconProvider.isInitialized()).thenReturn(true);
        when(mTabGroupSyncService.getGroup(SYNC_GROUP_ID1)).thenReturn(mSavedTabGroup1);
        when(mTabGroupSyncService.getGroup(SYNC_GROUP_ID2)).thenReturn(mSavedTabGroup2);
        when(mTabModel.getTabGroupTitle(any(TabGroupId.class))).thenReturn(UNSET_TAB_GROUP_TITLE);
        when(mAccessibilityNodeInfo.getExtras()).thenReturn(new Bundle());

        mModelList = new TabListModel();
        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);
        PriceTrackingFeatures.setPriceAnnotationsEnabledForTesting(false);
        GlicEnabling.setEnabledForTesting(false);
        ActorUiTabController.setActorUiSupportedForTesting(false);
        mTabListConfig = null;

        setUpTabListMediator(TabListMediatorType.TAB_SWITCHER, TabListMode.GRID);

        doAnswer(
                        invocation -> {
                            int position = invocation.getArgument(0);
                            @UiType int itemType = mModelList.get(position).type;
                            if (isMessageCard(itemType)) {
                                return mGridLayoutManager.getSpanCount();
                            }
                            return 1;
                        })
                .when(mSpanSizeLookup)
                .getSpanSize(anyInt());

        doAnswer(
                        invocation -> {
                            TabGroupId tabGroupId = invocation.getArgument(0);
                            String title = invocation.getArgument(1);
                            when(mTabModel.getTabGroupTitle(tabGroupId)).thenReturn(title);
                            return null;
                        })
                .when(mTabModel)
                .setTabGroupTitle(any(), anyString());
    }

    @Test
    public void initializesWithCurrentTabs() {
        initAndAssertAllProperties();
    }

    @Test
    public void resetWithNullTabs() {
        mMediator.resetWithListOfTabs(null, null, false);

        verify(mTabModel).removeObserver(any());
        verify(mTabModel).removeTabGroupObserver(any());
    }

    @Test
    public void updatesTitle_WithoutStoredTitle_Tab() {
        PropertyModel model = mModelList.get(0).model;
        assertThat(model.get(TabProperties.TITLE), equalTo(TAB1_TITLE));
        var oldActionButtonResolver =
                model.get(TabProperties.ACTION_BUTTON_DESCRIPTION_TEXT_RESOLVER);

        when(mTab1.getTitle()).thenReturn(NEW_TITLE);
        mTabObserverCaptor.getValue().onTitleUpdated(mTab1);

        assertThat(model.get(TabProperties.TITLE), equalTo(NEW_TITLE));
        assertNotEquals(
                oldActionButtonResolver,
                model.get(TabProperties.ACTION_BUTTON_DESCRIPTION_TEXT_RESOLVER));
        assertEquals(
                mContext.getString(R.string.accessibility_tabstrip_btn_close_tab, NEW_TITLE),
                model.get(TabProperties.ACTION_BUTTON_DESCRIPTION_TEXT_RESOLVER).resolve(mContext));
    }

    @Test
    public void updatesTitle_WithoutStoredTitle_TabGroup() {
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, newTab);
        createTabGroup(tabs, TAB_GROUP_ID);

        mMediator.resetWithListOfTabs(tabs, null, false);

        String defaultTitle = TabGroupTitleUtils.getDefaultTitle(mActivity, tabs.size());
        assertThat(mModelList.get(0).model.get(TabProperties.TITLE), equalTo(defaultTitle));
    }

    @Test
    public void updatesTitle_WithStoredTitle_TabGroup() {
        // Mock that tab1 and new tab are in the same group with root ID as TAB1_ID.
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, newTab);
        createTabGroup(tabs, TAB_GROUP_ID);

        // Mock that we have a stored title stored with reference to root ID of tab1.
        mTabModel.setTabGroupTitle(TAB_GROUP_ID, CUSTOMIZED_DIALOG_TITLE1);
        assertThat(mModelList.get(0).model.get(TabProperties.TITLE), equalTo(TAB1_TITLE));

        mTabObserverCaptor.getValue().onTitleUpdated(mTab1);

        assertThat(
                mModelList.get(0).model.get(TabProperties.TITLE),
                equalTo(CUSTOMIZED_DIALOG_TITLE1));
    }

    @Test
    public void updatesTitle_OnTabGroupTitleChange_GroupedLayout() {
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, newTab);
        createTabGroup(tabs, TAB_GROUP_ID);

        mTabModel.setTabGroupTitle(TAB_GROUP_ID, CUSTOMIZED_DIALOG_TITLE1);
        assertThat(mModelList.get(0).model.get(TabProperties.TITLE), equalTo(TAB1_TITLE));
        mMediator.updateTabGroupTitle(mTab1.getTabGroupId());

        assertThat(
                mModelList.get(0).model.get(TabProperties.TITLE),
                equalTo(CUSTOMIZED_DIALOG_TITLE1));
    }

    @Test
    public void updatesTitle_OnTabGroupTitleChange_Tab_GroupedLayout() {
        mTabModel.setTabGroupTitle(TAB_GROUP_ID, CUSTOMIZED_DIALOG_TITLE1);
        assertThat(mModelList.get(0).model.get(TabProperties.TITLE), equalTo(TAB1_TITLE));
        mMediator.updateTabGroupTitle(mTab1.getTabGroupId());

        // Ignored as the tab is not in a group.
        assertThat(mModelList.get(0).model.get(TabProperties.TITLE), equalTo(TAB1_TITLE));
    }

    @Test
    public void updatesTitle_OnTabGroupTitleChange_Empty_GroupedLayout() {
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, newTab);
        createTabGroup(tabs, TAB_GROUP_ID);

        mTabModel.setTabGroupTitle(TAB_GROUP_ID, "");
        mMediator.updateTabGroupTitle(mTab1.getTabGroupId());
        assertThat(mModelList.get(0).model.get(TabProperties.TITLE), equalTo("2 tabs"));
    }

    @Test
    public void updatesColor_OnTabGroupColorChange_Group_Grid() {
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, newTab);
        createTabGroup(tabs, TAB_GROUP_ID);

        mTabModel.setTabGroupColor(TAB_GROUP_ID, TabGroupColorId.BLUE);
        PropertyModel model = mModelList.get(0).model;
        mMediator.updateTabGroupProperties(model, TAB_GROUP_ID, TabGroupColorId.BLUE);
        mMediator.updateFaviconForTab(model, mTab1, null, null);

        assertNull(mModelList.get(0).model.get(TabProperties.FAVICON_FETCHER));
        var provider = mModelList.get(0).model.get(TabProperties.TAB_GROUP_COLOR_VIEW_PROVIDER);
        assertNotNull(provider);
        assertEquals(TabGroupColorId.BLUE, provider.getTabGroupColorIdForTesting());
    }

    @Test
    public void tabGroupColorViewProviderDestroyed_Reset() {
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, newTab);
        createTabGroup(tabs, TAB_GROUP_ID);

        mTabModel.setTabGroupColor(TAB_GROUP_ID, TabGroupColorId.BLUE);
        PropertyModel modelToUpdate = mModelList.get(0).model;
        mMediator.updateTabGroupProperties(modelToUpdate, TAB_GROUP_ID, TabGroupColorId.BLUE);
        mMediator.updateFaviconForTab(modelToUpdate, mTab1, null, null);

        PropertyModel model = mModelList.get(0).model;
        var provider = spy(model.get(TabProperties.TAB_GROUP_COLOR_VIEW_PROVIDER));
        model.set(TabProperties.TAB_GROUP_COLOR_VIEW_PROVIDER, provider);

        mMediator.resetWithListOfTabs(null, null, false);
        verify(provider).destroy();
    }

    @Test
    public void tabGroupColorViewProviderDestroyed_Remove() {
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, newTab);
        createTabGroup(tabs, TAB_GROUP_ID);

        mTabModel.setTabGroupColor(TAB_GROUP_ID, TabGroupColorId.BLUE);
        PropertyModel modelToUpdate = mModelList.get(0).model;
        mMediator.updateTabGroupProperties(modelToUpdate, TAB_GROUP_ID, TabGroupColorId.BLUE);
        mMediator.updateFaviconForTab(modelToUpdate, mTab1, null, null);

        PropertyModel model = mModelList.get(0).model;
        var provider = spy(model.get(TabProperties.TAB_GROUP_COLOR_VIEW_PROVIDER));
        model.set(TabProperties.TAB_GROUP_COLOR_VIEW_PROVIDER, provider);

        mModelList.removeAt(0);
        verify(provider).destroy();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_TAB_UI_REFACTOR)
    public void tabGroupColorViewProviderDestroyed_Ungroup_featureDisabled() {
        mockRepresentativeTabs(mTab1, mTab2);
        mMediator.resetWithListOfTabs(List.of(mTab1, mTab2), null, false);

        PropertyModel model = mModelList.get(0).model;
        model.set(TabProperties.TAB_GROUP_COLOR_VIEW_PROVIDER, mTabGroupColorViewProvider);

        when(mTabModel.getGroupLastShownTabId(TAB_GROUP_ID)).thenReturn(TAB1_ID);
        mTabGroupObserverCaptor.getValue().didMoveTabOutOfGroup(mTab2, TAB_GROUP_ID);

        assertNull(model.get(TabProperties.TAB_GROUP_COLOR_VIEW_PROVIDER));
        verify(mTabGroupColorViewProvider).destroy();
    }

    @Test
    public void tabGroupColorViewProviderDestroyed_Ungroup() {
        mMediator.resetWithListOfTabs(List.of(mTab1, mTab2), null, false);

        PropertyModel model = mModelList.get(0).model;
        model.set(CARD_TYPE, TAB_GROUP);
        model.set(TabProperties.TAB_GROUP_HEADER_ID, TAB_GROUP_ID);
        model.set(TabProperties.TAB_GROUP_COLOR_VIEW_PROVIDER, mTabGroupColorViewProvider);

        mTabGroupObserverCaptor
                .getValue()
                .didRemoveTabGroup(TAB_GROUP_ID, DidRemoveTabGroupReason.UNGROUP);

        verify(mTabGroupColorViewProvider).destroy();
    }

    @Test
    public void clearTabGroupProperties_ResetsCardTypeToTab() {
        PropertyModel model = mModelList.get(0).model;
        model.set(CARD_TYPE, TAB_GROUP);
        model.set(TabProperties.TAB_GROUP_ID, TAB_GROUP_ID);
        model.set(TabProperties.TAB_GROUP_HEADER_ID, TAB_GROUP_ID);
        model.set(TabProperties.TAB_GROUP_COLOR_VIEW_PROVIDER, mTabGroupColorViewProvider);

        mMediator.clearTabGroupProperties(model);

        assertEquals(TAB, model.get(CARD_TYPE));
        assertNull(model.get(TabProperties.TAB_GROUP_HEADER_ID));
        assertNull(model.get(TabProperties.TAB_GROUP_ID));
        assertNull(model.get(TabProperties.TAB_GROUP_COLOR_VIEW_PROVIDER));
        verify(mTabGroupColorViewProvider).destroy();
    }

    @Test
    public void testUpdateColorForChildTabs() {
        PropertyModel childModel = mModelList.get(0).model;
        PropertyModel ungroupedModel = mModelList.get(1).model;
        childModel.set(TabProperties.TAB_GROUP_ID, TAB_GROUP_ID);

        mMediator.updateColorForChildTabs(TAB_GROUP_ID, TabGroupColorId.BLUE);

        var provider = childModel.get(TabProperties.TAB_GROUP_COLOR_VIEW_PROVIDER);
        assertNotNull(provider);
        assertEquals(TabGroupColorId.BLUE, provider.getTabGroupColorIdForTesting());
        assertNull(ungroupedModel.get(TabProperties.TAB_GROUP_COLOR_VIEW_PROVIDER));
    }

    @Test
    public void updatesFaviconFetcher_SingleTab_GroupedLayout() {
        mModelList.get(0).model.set(TabProperties.FAVICON_FETCHER, null);
        assertNull(mModelList.get(0).model.get(TabProperties.FAVICON_FETCHER));

        mTabObserverCaptor.getValue().onFaviconUpdated(mTab1, mFaviconBitmap, mFaviconUrl);

        assertNotNull(mModelList.get(0).model.get(TabProperties.FAVICON_FETCHER));
        TabListFaviconProvider.TabFavicon[] favicon = new TabListFaviconProvider.TabFavicon[1];
        mModelList
                .get(0)
                .model
                .get(TabProperties.FAVICON_FETCHER)
                .fetch(tabFavicon -> favicon[0] = tabFavicon);
        mCallbackCaptor.getValue().onResult(mFavicon);
        assertEquals(favicon[0], mFavicon);
    }

    @Test
    public void updatesFaviconFetcher_SingleTabGroup_GroupedLayout() {
        mModelList.get(0).model.set(TabProperties.FAVICON_FETCHER, null);
        assertNull(mModelList.get(0).model.get(TabProperties.FAVICON_FETCHER));

        createTabGroup(List.of(mTab1), TAB_GROUP_ID);

        var oldThumbnailFetcher = mModelList.get(0).model.get(TabProperties.THUMBNAIL_FETCHER);
        mTabObserverCaptor.getValue().onFaviconUpdated(mTab1, mFaviconBitmap, mFaviconUrl);

        assertNull(mModelList.get(0).model.get(TabProperties.FAVICON_FETCHER));
        assertNotEquals(
                oldThumbnailFetcher, mModelList.get(0).model.get(TabProperties.THUMBNAIL_FETCHER));
    }

    @Test
    public void updatesFaviconFetcher_SingleTab_FlatLayout() {
        mModelList.get(0).model.set(TabProperties.FAVICON_FETCHER, null);
        assertNull(mModelList.get(0).model.get(TabProperties.FAVICON_FETCHER));

        mTabObserverCaptor.getValue().onFaviconUpdated(mTab1, mFaviconBitmap, mFaviconUrl);

        assertNotNull(mModelList.get(0).model.get(TabProperties.FAVICON_FETCHER));
        TabListFaviconProvider.TabFavicon[] favicon = new TabListFaviconProvider.TabFavicon[1];
        mModelList
                .get(0)
                .model
                .get(TabProperties.FAVICON_FETCHER)
                .fetch(tabFavicon -> favicon[0] = tabFavicon);
        mCallbackCaptor.getValue().onResult(mFavicon);
        assertEquals(favicon[0], mFavicon);
    }

    @Test
    public void updatesFaviconFetcher_TabGroup_GroupedLayout() {
        assertNotNull(mModelList.get(0).model.get(TabProperties.FAVICON_FETCHER));
        mModelList.get(0).model.set(TabProperties.FAVICON_FETCHER, null);
        // Assert that tab1 is in a tab group.
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        createTabGroup(List.of(mTab1, newTab), TAB_GROUP_ID);

        var oldThumbnailFetcher = mModelList.get(0).model.get(TabProperties.THUMBNAIL_FETCHER);
        mModelList.get(0).model.set(TabProperties.FAVICON_FETCHER, null);
        mTabObserverCaptor.getValue().onFaviconUpdated(mTab1, mFaviconBitmap, mFaviconUrl);

        assertNull(mModelList.get(0).model.get(TabProperties.FAVICON_FETCHER));
        assertNotEquals(
                oldThumbnailFetcher, mModelList.get(0).model.get(TabProperties.THUMBNAIL_FETCHER));
    }

    @Test
    public void updatesFaviconFetcher_TabGroup_NestedLayout() {
        setUpNestedLayoutWithTwoTabGroup(/* isCollapsed= */ false);

        PropertyModel child1 = mModelList.get(1).model;
        child1.set(TabProperties.FAVICON_FETCHER, null);
        assertNull(child1.get(TabProperties.FAVICON_FETCHER));

        mTabObserverCaptor.getValue().onFaviconUpdated(mTab1, mFaviconBitmap, mFaviconUrl);

        assertNotNull(child1.get(TabProperties.FAVICON_FETCHER));
    }

    @Test
    public void updatesFaviconFetcher_Navigation_NoOpSameDocument() {
        when(mTabListFaviconProvider.getDefaultFavicon(anyBoolean())).thenReturn(mFavicon);

        mModelList.get(0).model.set(TabProperties.FAVICON_FETCHER, null);
        assertNull(mModelList.get(0).model.get(TabProperties.FAVICON_FETCHER));

        when(mNavigationHandle.getUrl()).thenReturn(TAB2_URL);
        when(mNavigationHandle.isSameDocument()).thenReturn(true);

        mTabObserverCaptor
                .getValue()
                .onDidStartNavigationInPrimaryMainFrame(mTab1, mNavigationHandle);
        assertNull(mModelList.get(0).model.get(TabProperties.FAVICON_FETCHER));
    }

    @Test
    public void updatesFaviconFetcher_Navigation_NoOpSameUrl() {
        when(mTabListFaviconProvider.getDefaultFavicon(anyBoolean())).thenReturn(mFavicon);

        mModelList.get(0).model.set(TabProperties.FAVICON_FETCHER, null);
        assertNull(mModelList.get(0).model.get(TabProperties.FAVICON_FETCHER));

        when(mNavigationHandle.getUrl()).thenReturn(TAB1_URL);
        when(mNavigationHandle.isSameDocument()).thenReturn(false);

        mTabObserverCaptor
                .getValue()
                .onDidStartNavigationInPrimaryMainFrame(mTab1, mNavigationHandle);
        assertNull(mModelList.get(0).model.get(TabProperties.FAVICON_FETCHER));
    }

    @Test
    public void updatesFaviconFetcher_Navigation_NoOpNtpUrl() {
        when(mTabListFaviconProvider.getDefaultFavicon(anyBoolean())).thenReturn(mFavicon);

        GURL ntpUrl = JUnitTestGURLs.NTP_URL;
        when(mNavigationHandle.getUrl()).thenReturn(TAB2_URL);
        when(mNavigationHandle.isSameDocument()).thenReturn(false);

        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, ntpUrl);
        mockTabIndexes(mTab1, mTab2, newTab);
        assertThat(mModelList.size(), equalTo(2));

        mTabModelObserverCaptor
                .getValue()
                .didAddTab(
                        newTab,
                        TabLaunchType.FROM_CHROME_UI,
                        TabCreationState.LIVE_IN_FOREGROUND,
                        false);

        assertThat(mModelList.size(), equalTo(3));
        assertThat(mModelList.get(2).model.get(TabProperties.TAB_ID), equalTo(TAB3_ID));
        assertThat(mModelList.get(2).model.get(TabProperties.TITLE), equalTo(TAB3_TITLE));
        verify(newTab).addObserver(mTabObserverCaptor.getValue());

        mModelList.get(2).model.set(TabProperties.FAVICON_FETCHER, null);
        assertNull(mModelList.get(2).model.get(TabProperties.FAVICON_FETCHER));

        mTabObserverCaptor
                .getValue()
                .onDidStartNavigationInPrimaryMainFrame(newTab, mNavigationHandle);
        assertNull(mModelList.get(2).model.get(TabProperties.FAVICON_FETCHER));
    }

    @Test
    public void updatesFaviconFetcher_Navigation() {
        mModelList.get(0).model.set(TabProperties.FAVICON_FETCHER, null);
        assertNull(mModelList.get(0).model.get(TabProperties.FAVICON_FETCHER));

        when(mNavigationHandle.isSameDocument()).thenReturn(false);
        when(mNavigationHandle.getUrl()).thenReturn(TAB2_URL);
        mTabObserverCaptor
                .getValue()
                .onDidStartNavigationInPrimaryMainFrame(mTab1, mNavigationHandle);

        assertNotNull(mModelList.get(0).model.get(TabProperties.FAVICON_FETCHER));
    }

    @Test
    public void updatesFaviconFetcher_Navigation_NoOpGroupedLayout() {
        mModelList.get(0).model.set(TabProperties.FAVICON_FETCHER, null);
        assertNull(mModelList.get(0).model.get(TabProperties.FAVICON_FETCHER));
        when(mTab1.getTabGroupId()).thenReturn(TAB_GROUP_ID);

        when(mNavigationHandle.isSameDocument()).thenReturn(false);
        when(mNavigationHandle.getUrl()).thenReturn(TAB2_URL);
        mTabObserverCaptor
                .getValue()
                .onDidStartNavigationInPrimaryMainFrame(mTab1, mNavigationHandle);

        assertNull(mModelList.get(0).model.get(TabProperties.FAVICON_FETCHER));
    }

    @Test
    public void updatesFaviconFetcher_Navigation_NestedLayout() {
        setUpNestedLayoutWithTwoTabGroup(/* isCollapsed= */ false);

        PropertyModel child1 = mModelList.get(1).model;
        child1.set(TabProperties.FAVICON_FETCHER, null);
        assertNull(child1.get(TabProperties.FAVICON_FETCHER));

        when(mNavigationHandle.isSameDocument()).thenReturn(false);
        when(mNavigationHandle.getUrl()).thenReturn(TAB2_URL);
        mTabObserverCaptor
                .getValue()
                .onDidStartNavigationInPrimaryMainFrame(mTab1, mNavigationHandle);

        assertNotNull(child1.get(TabProperties.FAVICON_FETCHER));
    }

    @Test
    public void updatesLoadingState_ObserverEvents_VerticalTab() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);
        PropertyModel model = mModelList.get(0).model;
        assertFalse(model.get(TabProperties.IS_LOADING));

        // Same document navigation should not trigger loading state
        mTabObserverCaptor.getValue().onLoadStarted(mTab1, false);
        assertFalse(model.get(TabProperties.IS_LOADING));

        // Different document navigation should trigger loading state
        mTabObserverCaptor.getValue().onLoadStarted(mTab1, true);
        assertTrue(model.get(TabProperties.IS_LOADING));

        // Same document load stopped should not change state
        mTabObserverCaptor.getValue().onLoadStopped(mTab1, false);
        assertTrue(model.get(TabProperties.IS_LOADING));

        // Different document load stopped should reset state
        mTabObserverCaptor.getValue().onLoadStopped(mTab1, true);
        assertFalse(model.get(TabProperties.IS_LOADING));

        // Crash should reset state
        mTabObserverCaptor.getValue().onLoadStarted(mTab1, true);
        assertTrue(model.get(TabProperties.IS_LOADING));
        mTabObserverCaptor.getValue().onCrash(mTab1);
        assertFalse(model.get(TabProperties.IS_LOADING));
    }

    @Test
    public void updatesLoadingState_NtpIgnored_VerticalTab() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);
        when(mTab1.getUrl()).thenReturn(new GURL("chrome-native://newtab/"));
        mMediator.resetWithListOfTabs(List.of(mTab1), null, false);

        PropertyModel model = mModelList.get(0).model;
        assertFalse(model.get(TabProperties.IS_LOADING));

        mTabObserverCaptor.getValue().onLoadStarted(mTab1, true);
        assertFalse(model.get(TabProperties.IS_LOADING));
    }

    @Test
    public void updatesLoadingState_DisabledWhenUnsupported() {
        setUpTabListMediator(TabListMediatorType.TAB_SWITCHER, TabListMode.GRID);
        assertFalse(mTabListConfig.supportsTabLoadingState);

        PropertyModel model = mModelList.get(0).model;
        assertFalse(model.get(TabProperties.IS_LOADING));

        mTabObserverCaptor.getValue().onLoadStarted(mTab1, /* toDifferentDocument= */ true);
        assertFalse(model.get(TabProperties.IS_LOADING));
    }

    @Test
    public void sendsSelectSignalCorrectly() {
        mModelList
                .get(1)
                .model
                .get(TabProperties.TAB_CLICK_LISTENER)
                .run(
                        mItemView2,
                        mModelList.get(1).model.get(TabProperties.TAB_ID),
                        /* triggeringMotion= */ null);

        verify(mTabListItemOnClickListenerProvider)
                .onTabSelecting(mModelList.get(1).model.get(TabProperties.TAB_ID));
    }

    @Test
    public void testTabSelection_LogsUserAction_Vertical() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);

        mMediator.resetWithListOfTabs(List.of(mTab1), null, false);

        UserActionTester userActionTester = new UserActionTester();

        mModelList
                .get(0)
                .model
                .get(TabProperties.TAB_CLICK_LISTENER)
                .run(
                        mItemView1,
                        mModelList.get(0).model.get(TabProperties.TAB_ID),
                        /* triggeringMotion= */ null);

        assertTrue(userActionTester.getActions().contains("MobileTabSwitched.VerticalTabs"));
        userActionTester.tearDown();
    }

    @Test
    public void testTabSelection_LogsUserAction_Vertical_Pinned() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);
        when(mTab1.getIsPinned()).thenReturn(true);

        mMediator.resetWithListOfTabs(List.of(mTab1), null, false);

        UserActionTester userActionTester = new UserActionTester();

        mModelList
                .get(0)
                .model
                .get(TabProperties.TAB_CLICK_LISTENER)
                .run(
                        mItemView1,
                        mModelList.get(0).model.get(TabProperties.TAB_ID),
                        /* triggeringMotion= */ null);

        assertTrue(userActionTester.getActions().contains("MobileTabSwitched.VerticalTabsPinned"));
        userActionTester.tearDown();
    }

    @Test
    public void testTabSelection_MultiSelect_ShiftClick_Vertical() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);
        mMediator.resetWithListOfTabs(List.of(mTab1, mTab2), null, false);

        when(mMotionEvent.getMetaState()).thenReturn(KeyEvent.META_SHIFT_ON);
        when(mMotionEvent.getPointerCount()).thenReturn(0);
        MotionEventInfo info = MotionEventInfo.fromMotionEvent(mMotionEvent);

        mModelList
                .get(0)
                .model
                .get(TabProperties.TAB_CLICK_LISTENER)
                .run(mItemView1, mTab1.getId(), info);

        // Verify normal selection is bypassed when multi-selecting.
        verify(mTabModel, never()).setIndex(anyInt(), anyInt());
    }

    @Test
    public void testTabSelection_MultiSelectDisabled_ShiftClick_SelectsTab() {
        setUpTabListMediator(TabListMediatorType.TAB_SWITCHER, TabListMode.GRID);
        assertFalse(mTabListConfig.supportsModifierMultiSelect);
        mMediator.resetWithListOfTabs(List.of(mTab1, mTab2), null, false);

        when(mMotionEvent.getMetaState()).thenReturn(KeyEvent.META_SHIFT_ON);
        when(mMotionEvent.getPointerCount()).thenReturn(0);
        MotionEventInfo info = MotionEventInfo.fromMotionEvent(mMotionEvent);

        mModelList
                .get(0)
                .model
                .get(TabProperties.TAB_CLICK_LISTENER)
                .run(mItemView1, mTab1.getId(), info);

        // Verify normal selection occurs when modifier multi-selection is disabled.
        verify(mTabListItemOnClickListenerProvider).onTabSelecting(mTab1.getId());
    }

    @Test
    public void testOnTabsSelectionChanged_MultiSelectEnabled_UpdatesProperty() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);
        assertTrue(mTabListConfig.supportsModifierMultiSelect);
        mMediator.resetWithListOfTabs(List.of(mTab1, mTab2), null, false);

        when(mTabModel.isTabMultiSelected(mTab1.getId())).thenReturn(true);
        when(mTabModel.isTabMultiSelected(mTab2.getId())).thenReturn(false);

        mTabModelObserverCaptor.getValue().onTabsSelectionChanged();

        assertTrue(mModelList.get(0).model.get(TabProperties.IS_MULTI_SELECTED));
        assertFalse(mModelList.get(1).model.get(TabProperties.IS_MULTI_SELECTED));
    }

    @Test
    public void testOnTabsSelectionChanged_MultiSelectDisabled_NoOp() {
        setUpTabListMediator(TabListMediatorType.TAB_SWITCHER, TabListMode.GRID);
        assertFalse(mTabListConfig.supportsModifierMultiSelect);
        mMediator.resetWithListOfTabs(List.of(mTab1, mTab2), null, false);

        when(mTabModel.isTabMultiSelected(anyInt())).thenReturn(true);

        mTabModelObserverCaptor.getValue().onTabsSelectionChanged();

        verify(mTabModel, never()).isTabMultiSelected(anyInt());
    }

    @Test
    public void sendsOpenGroupSignalCorrectly_SingleTabGroup() {
        List<Tab> tabs = List.of(mTab1);
        createTabGroup(tabs, TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(List.of(mTab1, mTab2), null, false);
        mModelList
                .get(0)
                .model
                .get(TabProperties.TAB_CLICK_LISTENER)
                .run(
                        mItemView1,
                        mModelList.get(0).model.get(TabProperties.TAB_ID),
                        /* triggeringMotion= */ null);

        verify(mTabListItemOnClickListenerProvider).onTabGroupClicked(TAB_GROUP_ID);
        verify(mOpenGroupActionListener).run(mItemView1, TAB1_ID, /* triggeringMotion= */ null);
    }

    @Test
    public void sendsOpenGroupSignalCorrectly_TabGroup() {
        List<Tab> tabs = List.of(mTab1, mTab2);
        createTabGroup(tabs, TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(List.of(mTab1), null, false);
        mModelList
                .get(0)
                .model
                .get(TabProperties.TAB_CLICK_LISTENER)
                .run(
                        mItemView1,
                        mModelList.get(0).model.get(TabProperties.TAB_ID),
                        /* triggeringMotion= */ null);

        verify(mTabListItemOnClickListenerProvider).onTabGroupClicked(TAB_GROUP_ID);
        verify(mOpenGroupActionListener).run(mItemView1, TAB1_ID, /* triggeringMotion= */ null);
    }

    @Test
    public void sendsCloseSignalCorrectly() {
        setUpTabListMediator(TabListMediatorType.TAB_GRID_DIALOG, TabListMode.GRID);
        initAndAssertAllProperties();
        mModelList
                .get(1)
                .model
                .get(TabProperties.TAB_ACTION_BUTTON_DATA)
                .tabActionListener
                .run(
                        mItemView2,
                        mModelList.get(1).model.get(TabProperties.TAB_ID),
                        /* triggeringMotion= */ null);

        TabClosureParams params = TabClosureParams.closeTab(mTab2).allowUndo(true).build();
        verify(mTabRemover)
                .closeTabs(
                        eq(params),
                        /* allowDialog= */ eq(true),
                        mTabModelActionListenerCaptor.capture());
        assertTrue(mModelList.get(1).model.get(TabProperties.USE_SHRINK_CLOSE_ANIMATION));

        when(mTabModel.getRelatedTabList(anyInt())).thenReturn(new ArrayList<>());
        TabModelActionListener listener = mTabModelActionListenerCaptor.getValue();
        listener.onConfirmationDialogResult(
                DialogType.SYNC, ActionConfirmationResult.CONFIRMATION_POSITIVE);
        assertTrue(mModelList.get(1).model.get(TabProperties.USE_SHRINK_CLOSE_ANIMATION));

        listener.onConfirmationDialogResult(
                DialogType.SYNC, ActionConfirmationResult.CONFIRMATION_NEGATIVE);
        assertFalse(mModelList.get(1).model.get(TabProperties.USE_SHRINK_CLOSE_ANIMATION));
    }

    @Test
    public void sendsCloseSignalCorrectly_TriggeringMotionFromMouse_DisallowUndo() {
        setUpTabListMediator(TabListMediatorType.TAB_GRID_DIALOG, TabListMode.GRID);
        initAndAssertAllProperties();
        mModelList
                .get(1)
                .model
                .get(TabProperties.TAB_ACTION_BUTTON_DATA)
                .tabActionListener
                .run(
                        mItemView2,
                        mModelList.get(1).model.get(TabProperties.TAB_ID),
                        MotionEventTestUtils.createMouseMotionInfo(
                                /* downTime= */ SystemClock.uptimeMillis(),
                                /* eventTime= */ SystemClock.uptimeMillis() + 200,
                                MotionEvent.ACTION_UP));

        verify(mTabRemover)
                .closeTabs(
                        eq(TabClosureParams.closeTab(mTab2).allowUndo(false).build()),
                        /* allowDialog= */ eq(true),
                        /* listener= */ any());
    }

    @Test
    public void sendsCloseSignalCorrectly_Group_TriggeringMotionFromMouse_DisallowUndo() {
        createTabGroup(List.of(mTab1, mTab2), TAB_GROUP_ID);
        mModelList
                .get(0)
                .model
                .get(TabProperties.TAB_ACTION_BUTTON_DATA)
                .tabActionListener
                .run(
                        mItemView1,
                        mModelList.get(0).model.get(TabProperties.TAB_ID),
                        MotionEventTestUtils.createMouseMotionInfo(
                                /* downTime= */ SystemClock.uptimeMillis(),
                                /* eventTime= */ SystemClock.uptimeMillis() + 200,
                                MotionEvent.ACTION_UP));

        verify(mTabRemover)
                .closeTabs(
                        argThat(params -> params.isTabGroup && !params.allowUndo),
                        /* allowDialog= */ eq(true),
                        /* listener= */ any());
    }

    @Test
    public void sendsCloseSignalCorrectly_Group_TriggeringMotionFromTouch_AllowUndo() {
        createTabGroup(List.of(mTab1, mTab2), TAB_GROUP_ID);
        mModelList
                .get(0)
                .model
                .get(TabProperties.TAB_ACTION_BUTTON_DATA)
                .tabActionListener
                .run(
                        mItemView1,
                        mModelList.get(0).model.get(TabProperties.TAB_ID),
                        MotionEventTestUtils.createTouchMotionInfo(
                                /* downTime= */ SystemClock.uptimeMillis(),
                                /* eventTime= */ SystemClock.uptimeMillis() + 200,
                                MotionEvent.ACTION_UP));

        verify(mTabRemover)
                .closeTabs(
                        argThat(params -> params.isTabGroup && params.allowUndo),
                        /* allowDialog= */ eq(true),
                        /* listener= */ any());
    }

    @Test
    public void sendsCloseSignalCorrectly_ActionOnAllRelatedTabs() {
        mModelList
                .get(1)
                .model
                .get(TabProperties.TAB_ACTION_BUTTON_DATA)
                .tabActionListener
                .run(
                        mItemView2,
                        mModelList.get(1).model.get(TabProperties.TAB_ID),
                        /* triggeringMotion= */ null);

        verify(mTabRemover)
                .closeTabs(
                        argThat(params -> params.tabs.get(0) == mTab2),
                        /* allowDialog= */ eq(true),
                        any());
    }

    @Test
    public void sendsCloseSignalCorrectly_Incognito() {
        setUpTabListMediator(TabListMediatorType.TAB_GRID_DIALOG, TabListMode.GRID);
        initAndAssertAllProperties();
        when(mTabModel.isIncognito()).thenReturn(true);
        mModelList
                .get(1)
                .model
                .get(TabProperties.TAB_ACTION_BUTTON_DATA)
                .tabActionListener
                .run(
                        mItemView2,
                        mModelList.get(1).model.get(TabProperties.TAB_ID),
                        /* triggeringMotion= */ null);

        verify(mTabRemover)
                .closeTabs(
                        argThat(params -> params.tabs.get(0) == mTab2),
                        /* allowDialog= */ eq(true),
                        any());
    }

    @Test
    public void sendsCloseSignalCorrectly_VerticalTabs() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);
        initAndAssertAllProperties();
        mModelList
                .get(1)
                .model
                .get(TabProperties.TAB_ACTION_BUTTON_DATA)
                .tabActionListener
                .run(
                        mItemView2,
                        mModelList.get(1).model.get(TabProperties.TAB_ID),
                        /* triggeringMotion= */ null);

        TabClosureParams params =
                TabClosureParams.closeTab(mTab2)
                        .allowUndo(true)
                        .tabClosingSource(TabClosingSource.VERTICAL_TAB_STRIP)
                        .build();
        verify(mTabRemover)
                .closeTabs(
                        eq(params),
                        /* allowDialog= */ eq(true),
                        mTabModelActionListenerCaptor.capture());
    }

    @Test
    public void swipeToClose_LastTabCard_DisablesItemAnimationsUntilRemoved() {
        mMediator.setRecyclerViewItemAnimationToggle(mItemAnimationToggle);
        mMediator.resetWithListOfTabs(
                List.of(mTab1), /* tabGroupSyncIds= */ null, /* quickMode= */ false);

        getItemTouchHelperCallback().onSwiped(mViewHolder1, ItemTouchHelper.START);

        verify(mItemAnimationToggle).setDisableItemAnimations(true);
        verify(mItemAnimationToggle, never()).setDisableItemAnimations(false);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mItemAnimationToggle).setDisableItemAnimations(false);
    }

    @Test
    public void swipeToClose_NotLastTabCard_KeepsItemAnimations() {
        mMediator.setRecyclerViewItemAnimationToggle(mItemAnimationToggle);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        // The current TabModel holds one tab, like when another TabModel adds the second card.
        when(mTabModel.getCount()).thenReturn(1);

        getItemTouchHelperCallback().onSwiped(mViewHolder1, ItemTouchHelper.START);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mItemAnimationToggle, never()).setDisableItemAnimations(anyBoolean());
    }

    @Test
    public void sendsMoveTabSignalCorrectlyWithGroup() {
        TabGroupId groupId = TabGroupId.generateNew();
        when(mTab1.getTabGroupId()).thenReturn(groupId);
        TabGridItemTouchHelperCallback itemTouchHelperCallback = getItemTouchHelperCallback();

        itemTouchHelperCallback.onMove(mRecyclerView, mViewHolder1, mViewHolder2);

        verify(mTabModel).moveGroupToIndex(eq(groupId), eq(1));
    }

    @Test
    public void sendsMoveTabSignalCorrectlyWithSingleTab() {
        TabGridItemTouchHelperCallback itemTouchHelperCallback = getItemTouchHelperCallback();

        itemTouchHelperCallback.onMove(mRecyclerView, mViewHolder1, mViewHolder2);

        verify(mTabModel).moveTab(eq(TAB1_ID), eq(1));
    }

    @Test
    public void sendsMoveTabSignalCorrectlyWithinGroup() {
        setUpTabListMediator(TabListMediatorType.TAB_GRID_DIALOG, TabListMode.GRID);
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.generateNew());

        getItemTouchHelperCallback().onMove(mRecyclerView, mViewHolder1, mViewHolder2);

        verify(mTabModel).moveTab(eq(TAB1_ID), eq(1));
    }

    @Test
    public void sendsMergeTabSignalCorrectly() {
        stubMergeOntoTab(mTab1, TAB_GROUP_ID);
        TabGridItemTouchHelperCallback itemTouchHelperCallback = getItemTouchHelperCallback();
        itemTouchHelperCallback.setHoveredTabIndexForTesting(POSITION1);
        itemTouchHelperCallback.setSelectedTabIndexForTesting(POSITION2);
        itemTouchHelperCallback.setRecyclerView(mRecyclerView);

        when(mRecyclerView.getAdapter()).thenReturn(mAdapter);

        // Simulate the drop action.
        itemTouchHelperCallback.onSelectedChanged(
                mFakeViewHolder2, ItemTouchHelper.ACTION_STATE_IDLE);

        verify(mTabModel)
                .mergeListOfTabsToGroup(
                        List.of(mTab2),
                        mTab1,
                        TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
        verify(mGridLayoutManager).removeView(mItemView2);
        verify(mTracker).notifyEvent(eq(EventConstants.TAB_DRAG_AND_DROP_TO_GROUP));
        verify(mTabGroupCreationDialogManager).showDialog(TAB_GROUP_ID, mTabModel);
    }

    // Regression test for https://crbug.com/40871078
    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_TAB_UI_REFACTOR)
    public void handlesGroupMergeCorrectly_InOrder_featureDisabled() {
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        Tab tab4 = prepareTab(TAB4_ID, TAB4_TITLE, TAB4_URL);
        when(mTabModel.getTabAt(2)).thenReturn(tab3);
        when(mTabModel.getTabAt(3)).thenReturn(tab4);
        when(mItemView3.isAttachedToWindow()).thenReturn(true);
        when(mItemView4.isAttachedToWindow()).thenReturn(true);

        RecyclerView.ViewHolder fakeViewHolder3 = prepareFakeViewHolder(mItemView3, 2);
        RecyclerView.ViewHolder fakeViewHolder4 = prepareFakeViewHolder(mItemView4, 3);

        mockRepresentativeTabs(mTab1, mTab2);
        List<Tab> tabs = List.of(mTab1, mTab2, tab3, tab4);
        mMediator.resetWithListOfTabs(tabs, null, false);
        assertThat(mModelList.size(), equalTo(4));

        TabGroupId tabGroupId2 = TabGroupId.generateNew();
        stubMergeOntoTab(mTab1, TAB_GROUP_ID);
        stubMergeOntoTab(tab3, tabGroupId2);

        // Merge 2 to 1.
        TabGridItemTouchHelperCallback itemTouchHelperCallback = getItemTouchHelperCallback();
        itemTouchHelperCallback.setHoveredTabIndexForTesting(POSITION1);
        itemTouchHelperCallback.setSelectedTabIndexForTesting(POSITION2);
        itemTouchHelperCallback.setRecyclerView(mRecyclerView);

        when(mRecyclerView.getAdapter()).thenReturn(mAdapter);

        itemTouchHelperCallback.onSelectedChanged(
                mFakeViewHolder2, ItemTouchHelper.ACTION_STATE_IDLE);

        verify(mTabModel)
                .mergeListOfTabsToGroup(
                        List.of(mTab2),
                        mTab1,
                        TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
        verify(mGridLayoutManager).removeView(mItemView2);
        verify(mTracker).notifyEvent(eq(EventConstants.TAB_DRAG_AND_DROP_TO_GROUP));

        createTabGroup(List.of(mTab1, mTab2), TAB_GROUP_ID);
        when(mTabModel.indexOf(mTab1)).thenReturn(POSITION1);
        when(mTabModel.indexOf(mTab2)).thenReturn(POSITION2);
        mTabGroupObserverCaptor.getValue().didMergeTabToGroup(mTab2, /* isDestinationTab= */ false);

        assertThat(mModelList.size(), equalTo(3));
        mFakeViewHolder1 = prepareFakeViewHolder(mItemView1, 0);
        fakeViewHolder3 = prepareFakeViewHolder(mItemView3, 1);
        fakeViewHolder4 = prepareFakeViewHolder(mItemView4, 2);

        // Merge 4 to 3.
        mockRepresentativeTabs(mTab1, tab3, tab4);
        itemTouchHelperCallback.setHoveredTabIndexForTesting(1);
        itemTouchHelperCallback.setSelectedTabIndexForTesting(2);
        itemTouchHelperCallback.setRecyclerView(mRecyclerView);

        itemTouchHelperCallback.onSelectedChanged(
                fakeViewHolder4, ItemTouchHelper.ACTION_STATE_IDLE);

        verify(mTabModel)
                .mergeListOfTabsToGroup(
                        List.of(tab4), tab3, TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
        verify(mGridLayoutManager).removeView(mItemView4);
        verify(mTracker, times(2)).notifyEvent(eq(EventConstants.TAB_DRAG_AND_DROP_TO_GROUP));

        createTabGroup(List.of(tab3, tab4), tabGroupId2);
        when(mTabModel.indexOf(tab3)).thenReturn(2);
        when(mTabModel.indexOf(tab4)).thenReturn(3);
        mTabGroupObserverCaptor.getValue().didMergeTabToGroup(tab4, /* isDestinationTab= */ false);

        assertThat(mModelList.size(), equalTo(2));
        mFakeViewHolder1 = prepareFakeViewHolder(mItemView1, 0);
        fakeViewHolder3 = prepareFakeViewHolder(mItemView3, 1);

        // Merge 3 to 1.
        mockRepresentativeTabs(mTab1, tab3);
        itemTouchHelperCallback.setHoveredTabIndexForTesting(0);
        itemTouchHelperCallback.setSelectedTabIndexForTesting(1);
        itemTouchHelperCallback.setRecyclerView(mRecyclerView);

        itemTouchHelperCallback.onSelectedChanged(
                fakeViewHolder3, ItemTouchHelper.ACTION_STATE_IDLE);

        verify(mTabModel)
                .mergeListOfTabsToGroup(
                        List.of(tab3, tab4),
                        mTab1,
                        TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
        verify(mGridLayoutManager).removeView(mItemView3);
        verify(mTracker, times(3)).notifyEvent(eq(EventConstants.TAB_DRAG_AND_DROP_TO_GROUP));
        // Only the two drops between standalone tabs created a group.
        verify(mTabGroupCreationDialogManager).showDialog(TAB_GROUP_ID, mTabModel);
        verify(mTabGroupCreationDialogManager).showDialog(tabGroupId2, mTabModel);

        createTabGroup(List.of(mTab1, mTab2, tab3, tab4), TAB_GROUP_ID);
        mTabGroupObserverCaptor.getValue().didMergeTabToGroup(tab3, /* isDestinationTab= */ false);

        assertThat(mModelList.size(), equalTo(1));
    }

    // Regression test for https://crbug.com/40871078
    @Test
    public void handlesGroupMergeCorrectly_InOrder() {
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        Tab tab4 = prepareTab(TAB4_ID, TAB4_TITLE, TAB4_URL);
        when(mTabModel.getTabAt(2)).thenReturn(tab3);
        when(mTabModel.getTabAt(3)).thenReturn(tab4);
        when(mItemView3.isAttachedToWindow()).thenReturn(true);
        when(mItemView4.isAttachedToWindow()).thenReturn(true);

        RecyclerView.ViewHolder fakeViewHolder3 = prepareFakeViewHolder(mItemView3, 2);
        RecyclerView.ViewHolder fakeViewHolder4 = prepareFakeViewHolder(mItemView4, 3);

        List<Tab> tabs = List.of(mTab1, mTab2, tab3, tab4);
        mMediator.resetWithListOfTabs(tabs, null, false);
        assertThat(mModelList.size(), equalTo(4));

        TabGroupId tabGroupId2 = TabGroupId.generateNew();
        stubMergeOntoTab(mTab1, TAB_GROUP_ID);
        stubMergeOntoTab(tab3, tabGroupId2);

        // Merge 2 to 1.
        TabGridItemTouchHelperCallback itemTouchHelperCallback = getItemTouchHelperCallback();
        itemTouchHelperCallback.setHoveredTabIndexForTesting(POSITION1);
        itemTouchHelperCallback.setSelectedTabIndexForTesting(POSITION2);
        itemTouchHelperCallback.setRecyclerView(mRecyclerView);

        when(mRecyclerView.getAdapter()).thenReturn(mAdapter);

        itemTouchHelperCallback.onSelectedChanged(
                mFakeViewHolder2, ItemTouchHelper.ACTION_STATE_IDLE);

        verify(mTabModel)
                .mergeListOfTabsToGroup(
                        List.of(mTab2),
                        mTab1,
                        TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
        verify(mGridLayoutManager).removeView(mItemView2);
        verify(mTracker).notifyEvent(eq(EventConstants.TAB_DRAG_AND_DROP_TO_GROUP));

        createTabGroup(List.of(mTab1, mTab2), TAB_GROUP_ID);
        when(mTabModel.indexOf(mTab1)).thenReturn(POSITION1);
        when(mTabModel.indexOf(mTab2)).thenReturn(POSITION2);
        mTabGroupObserverCaptor.getValue().didMergeTabToGroup(mTab1, /* isDestinationTab= */ true);
        mTabGroupObserverCaptor.getValue().didMergeTabToGroup(mTab2, /* isDestinationTab= */ false);

        assertThat(mModelList.size(), equalTo(3));
        mFakeViewHolder1 = prepareFakeViewHolder(mItemView1, 0);
        fakeViewHolder3 = prepareFakeViewHolder(mItemView3, 1);
        fakeViewHolder4 = prepareFakeViewHolder(mItemView4, 2);

        // Merge 4 to 3.
        itemTouchHelperCallback.setHoveredTabIndexForTesting(1);
        itemTouchHelperCallback.setSelectedTabIndexForTesting(2);
        itemTouchHelperCallback.setRecyclerView(mRecyclerView);

        itemTouchHelperCallback.onSelectedChanged(
                fakeViewHolder4, ItemTouchHelper.ACTION_STATE_IDLE);

        verify(mTabModel)
                .mergeListOfTabsToGroup(
                        List.of(tab4), tab3, TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
        verify(mGridLayoutManager).removeView(mItemView4);
        verify(mTracker, times(2)).notifyEvent(eq(EventConstants.TAB_DRAG_AND_DROP_TO_GROUP));

        createTabGroup(List.of(tab3, tab4), tabGroupId2);
        when(mTabModel.indexOf(tab3)).thenReturn(2);
        when(mTabModel.indexOf(tab4)).thenReturn(3);
        mTabGroupObserverCaptor.getValue().didMergeTabToGroup(tab3, /* isDestinationTab= */ true);
        mTabGroupObserverCaptor.getValue().didMergeTabToGroup(tab4, /* isDestinationTab= */ false);

        assertThat(mModelList.size(), equalTo(2));
        mFakeViewHolder1 = prepareFakeViewHolder(mItemView1, 0);
        fakeViewHolder3 = prepareFakeViewHolder(mItemView3, 1);

        // Merge 3 to 1.
        itemTouchHelperCallback.setHoveredTabIndexForTesting(0);
        itemTouchHelperCallback.setSelectedTabIndexForTesting(1);
        itemTouchHelperCallback.setRecyclerView(mRecyclerView);

        itemTouchHelperCallback.onSelectedChanged(
                fakeViewHolder3, ItemTouchHelper.ACTION_STATE_IDLE);

        verify(mTabModel)
                .mergeListOfTabsToGroup(
                        List.of(tab3, tab4),
                        mTab1,
                        TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
        verify(mGridLayoutManager).removeView(mItemView3);
        verify(mTracker, times(3)).notifyEvent(eq(EventConstants.TAB_DRAG_AND_DROP_TO_GROUP));
        // Only the two drops between standalone tabs created a group.
        verify(mTabGroupCreationDialogManager).showDialog(TAB_GROUP_ID, mTabModel);
        verify(mTabGroupCreationDialogManager).showDialog(tabGroupId2, mTabModel);

        // Merge Group 2 (tab3, tab4) into Group 1 (mTab1, mTab2).
        // 1. tab3 moves from tabGroupId2 into TAB_GROUP_ID.
        createTabGroup(List.of(mTab1, mTab2, tab3), TAB_GROUP_ID);
        createTabGroup(List.of(tab4), tabGroupId2);
        mTabGroupObserverCaptor.getValue().didMoveTabOutOfGroup(tab3, tabGroupId2);
        mTabGroupObserverCaptor.getValue().didMergeTabToGroup(tab3, /* isDestinationTab= */ false);

        // 2. tab4 moves from tabGroupId2 into TAB_GROUP_ID, dissolving tabGroupId2.
        createTabGroup(List.of(mTab1, mTab2, tab3, tab4), TAB_GROUP_ID);
        when(mTabModel.getTabsInGroup(tabGroupId2)).thenReturn(List.of());
        mTabGroupObserverCaptor.getValue().didMoveTabOutOfGroup(tab4, tabGroupId2);
        mTabGroupObserverCaptor.getValue().didMergeTabToGroup(tab4, /* isDestinationTab= */ false);
        mTabGroupObserverCaptor
                .getValue()
                .didRemoveTabGroup(tabGroupId2, DidRemoveTabGroupReason.MERGE);

        assertThat(mModelList.size(), equalTo(1));
        assertThat(mModelList.indexFromTabGroupId(TAB_GROUP_ID), equalTo(0));
    }

    @Test
    public void sendsUngroupSignalCorrectly() {
        setUpTabListMediator(TabListMediatorType.TAB_GRID_DIALOG, TabListMode.GRID);
        TabGridItemTouchHelperCallback itemTouchHelperCallback = getItemTouchHelperCallback();
        itemTouchHelperCallback.setUnGroupTabIndexForTesting(POSITION1);
        itemTouchHelperCallback.setRecyclerView(mRecyclerView);

        when(mRecyclerView.getAdapter()).thenReturn(mAdapter);
        when(mAdapter.getItemCount()).thenReturn(1);

        // Simulate the ungroup action.
        itemTouchHelperCallback.onSelectedChanged(
                mFakeViewHolder1, ItemTouchHelper.ACTION_STATE_IDLE);

        verify(mTabUngrouper)
                .ungroupTabs(List.of(mTab1), /* trailing= */ true, /* allowDialog= */ true);
        verify(mGridLayoutManager).removeView(mItemView1);
    }

    @Test
    public void tabClosure() {
        assertThat(mModelList.size(), equalTo(2));

        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(mTab2);

        verify(mTab2).removeObserver(any());
        assertThat(mModelList.size(), equalTo(1));
        assertThat(mModelList.get(0).model.get(TabProperties.TAB_ID), equalTo(TAB1_ID));
    }

    @Test
    public void tabRemoval() {
        assertThat(mModelList.size(), equalTo(2));

        mTabModelObserverCaptor.getValue().tabRemoved(mTab2);

        verify(mTab2).removeObserver(any());
        assertThat(mModelList.size(), equalTo(1));
        assertThat(mModelList.get(0).model.get(TabProperties.TAB_ID), equalTo(TAB1_ID));
    }

    @Test
    public void tabClosure_IgnoresUpdatesForTabsOutsideOfModel() {
        mTabModelObserverCaptor
                .getValue()
                .didRemoveTabForClosure(prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL));

        assertThat(mModelList.size(), equalTo(2));
    }

    @Test
    public void tabAddition_Restore_SyncingTabListModelWithTabModel() {
        // Mock that tab1 and tab2 are in the same group, and they are being restored. The
        // TabListModel has been cleaned out before the restoring happens. This case could happen
        // within a incognito tab group when user switches between light/dark mode.
        createTabGroup(List.of(mTab1, mTab2), TAB_GROUP_ID);
        mModelList.clear();

        mTabModelObserverCaptor
                .getValue()
                .didAddTab(
                        mTab2,
                        TabLaunchType.FROM_RESTORE,
                        TabCreationState.LIVE_IN_FOREGROUND,
                        false);
        assertThat(mModelList.size(), equalTo(0));

        mTabModelObserverCaptor
                .getValue()
                .didAddTab(
                        mTab1,
                        TabLaunchType.FROM_RESTORE,
                        TabCreationState.LIVE_IN_FOREGROUND,
                        false);
        assertThat(mModelList.size(), equalTo(1));
    }

    @Test
    public void tabAddition_Restore_NestedLayout() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);

        createTabGroup(List.of(mTab1, mTab2), TAB_GROUP_ID);
        when(mTabModel.getTabGroupCollapsed(TAB_GROUP_ID)).thenReturn(false);
        mModelList.clear();

        mTabModelObserverCaptor
                .getValue()
                .didAddTab(
                        mTab2,
                        TabLaunchType.FROM_RESTORE,
                        TabCreationState.LIVE_IN_FOREGROUND,
                        false);

        // In nested layout, restoring the first tab in a group adds the group header
        // and the tab itself (2 cards).
        assertThat(mModelList.size(), equalTo(2));

        mTabModelObserverCaptor
                .getValue()
                .didAddTab(
                        mTab1,
                        TabLaunchType.FROM_RESTORE,
                        TabCreationState.LIVE_IN_FOREGROUND,
                        false);

        // Restoring the second tab adds its card to the list.
        assertThat(mModelList.size(), equalTo(3));
    }

    @Test
    public void tabAddition_GroupedLayout() {
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        mockTabIndexes(mTab1, mTab2, newTab);
        assertThat(mModelList.size(), equalTo(2));

        mTabModelObserverCaptor
                .getValue()
                .didAddTab(
                        newTab,
                        TabLaunchType.FROM_TAB_SWITCHER_UI,
                        TabCreationState.LIVE_IN_FOREGROUND,
                        false);

        assertThat(mModelList.size(), equalTo(3));
        assertThat(mModelList.get(2).model.get(TabProperties.TAB_ID), equalTo(TAB3_ID));
        assertThat(mModelList.get(2).model.get(TabProperties.TITLE), equalTo(TAB3_TITLE));
    }

    @Test
    public void tabAddition_GroupedLayout_Skip() {
        // Add a new tab to the group with mTab2.
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        when(mTab2.getTabGroupId()).thenReturn(TAB_GROUP_ID);
        when(newTab.getTabGroupId()).thenReturn(TAB_GROUP_ID);
        mockTabIndexes(mTab1, mTab2, newTab);
        assertThat(mModelList.size(), equalTo(2));

        mTabModelObserverCaptor
                .getValue()
                .didAddTab(
                        newTab,
                        TabLaunchType.FROM_TAB_SWITCHER_UI,
                        TabCreationState.LIVE_IN_FOREGROUND,
                        false);

        assertThat(mModelList.size(), equalTo(2));
    }

    @Test
    public void tabAddition_GroupedLayout_Middle() {
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        mockTabIndexes(mTab1, newTab, mTab2);
        assertThat(mModelList.size(), equalTo(2));

        mTabModelObserverCaptor
                .getValue()
                .didAddTab(
                        newTab,
                        TabLaunchType.FROM_CHROME_UI,
                        TabCreationState.LIVE_IN_FOREGROUND,
                        false);

        assertThat(mModelList.size(), equalTo(3));
        assertThat(mModelList.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB3_ID));
        assertThat(mModelList.get(1).model.get(TabProperties.TITLE), equalTo(TAB3_TITLE));
    }

    @Test
    public void tabAddition_FlatLayout_Dialog_End() {
        setUpTabListMediator(TabListMediatorType.TAB_GRID_DIALOG, TabListMode.GRID);

        when(mTabModel.isTabStateInitialized()).thenReturn(true);

        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        createTabGroup(List.of(mTab1, mTab2, newTab), TAB_GROUP_ID);
        when(mTabModel.iterator()).thenAnswer(_ -> List.of(mTab1, mTab2, newTab).iterator());
        when(mTabModel.getCount()).thenReturn(3);
        assertThat(mModelList.size(), equalTo(2));

        mTabModelObserverCaptor
                .getValue()
                .didAddTab(
                        newTab,
                        TabLaunchType.FROM_CHROME_UI,
                        TabCreationState.LIVE_IN_FOREGROUND,
                        false);

        assertThat(mModelList.size(), equalTo(3));
        assertThat(mModelList.get(2).model.get(TabProperties.TAB_ID), equalTo(TAB3_ID));
        assertThat(mModelList.get(2).model.get(TabProperties.TITLE), equalTo(TAB3_TITLE));
    }

    @Test
    public void tabAddition_FlatLayout_Dialog_Middle() {
        setUpTabListMediator(TabListMediatorType.TAB_GRID_DIALOG, TabListMode.GRID);

        when(mTabModel.isTabStateInitialized()).thenReturn(true);

        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        createTabGroup(List.of(mTab1, newTab, mTab2), TAB_GROUP_ID);
        when(mTabModel.iterator()).thenAnswer(_ -> List.of(mTab1, newTab, mTab2).iterator());
        when(mTabModel.getCount()).thenReturn(3);
        assertThat(mModelList.size(), equalTo(2));

        mTabModelObserverCaptor
                .getValue()
                .didAddTab(
                        newTab,
                        TabLaunchType.FROM_CHROME_UI,
                        TabCreationState.LIVE_IN_FOREGROUND,
                        false);

        assertThat(mModelList.size(), equalTo(3));
        assertThat(mModelList.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB3_ID));
        assertThat(mModelList.get(1).model.get(TabProperties.TITLE), equalTo(TAB3_TITLE));
    }

    @Test
    public void tabAddition_FlatLayout_Dialog_Skip() {
        setUpTabListMediator(TabListMediatorType.TAB_GRID_DIALOG, TabListMode.GRID);

        when(mTabModel.isTabStateInitialized()).thenReturn(true);

        createTabGroup(List.of(mTab1, mTab2), TAB_GROUP_ID);
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        // newTab is of another group.
        when(newTab.getTabGroupId()).thenReturn(TabGroupId.generateNew());
        assertThat(mModelList.size(), equalTo(2));

        mTabModelObserverCaptor
                .getValue()
                .didAddTab(
                        newTab,
                        TabLaunchType.FROM_CHROME_UI,
                        TabCreationState.LIVE_IN_FOREGROUND,
                        false);

        assertThat(mModelList.size(), equalTo(2));
    }

    @Test
    public void tabAddition_NestedLayout_ExpandedGroup() {
        Tab tab3 = setUpNestedLayoutWithTwoTabGroup(/* isCollapsed= */ false);

        assertThat(mModelList.size(), equalTo(3));

        // Create a new tab to add to the group.
        int newTabId = 789;
        Tab newTab = prepareTab(newTabId, "New Tab", JUnitTestGURLs.EXAMPLE_URL);
        when(newTab.getTabGroupId()).thenReturn(TAB_GROUP_ID);

        // Update the mock to include the new tab.
        List<Tab> tabs = List.of(mTab1, tab3, newTab);
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(tabs);
        when(mTabModel.getTabById(newTabId)).thenReturn(newTab);
        mockTabIndexes(mTab1, tab3, newTab);
        when(mTabModel.getRelatedTabList(newTabId)).thenReturn(tabs);
        when(mTabModel.isTabInTabGroup(newTab)).thenReturn(true);

        mTabModelObserverCaptor
                .getValue()
                .didAddTab(
                        newTab,
                        TabLaunchType.FROM_CHROME_UI,
                        TabCreationState.LIVE_IN_FOREGROUND,
                        false);

        // Verify it inserted the new tab as a child row, and did not create a second header.
        assertThat(mModelList.size(), equalTo(4));
        assertThat(
                mModelList.get(0).model.get(TabProperties.TAB_GROUP_HEADER_ID),
                equalTo(TAB_GROUP_ID));
        assertThat(mModelList.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB1_ID));
        assertThat(mModelList.get(2).model.get(TabProperties.TAB_ID), equalTo(TAB3_ID));
        assertThat(mModelList.get(3).model.get(TabProperties.TAB_ID), equalTo(newTabId));
    }

    @Test
    public void tabAddition_NestedLayout_CollapsedGroup() {
        Tab tab3 = setUpNestedLayoutWithTwoTabGroup(/* isCollapsed= */ true);

        assertThat(mModelList.size(), equalTo(1));

        int newTabId = 789;
        Tab newTab = prepareTab(newTabId, "New Tab", JUnitTestGURLs.EXAMPLE_URL);
        when(newTab.getTabGroupId()).thenReturn(TAB_GROUP_ID);

        // Update the mock to include the new tab.
        List<Tab> tabs = List.of(mTab1, tab3, newTab);
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(tabs);
        when(mTabModel.getTabById(newTabId)).thenReturn(newTab);
        mockTabIndexes(mTab1, tab3, newTab);
        when(mTabModel.getRelatedTabList(newTabId)).thenReturn(tabs);
        when(mTabModel.isTabInTabGroup(newTab)).thenReturn(true);

        // Add the tab.
        mTabModelObserverCaptor
                .getValue()
                .didAddTab(
                        newTab,
                        TabLaunchType.FROM_CHROME_UI,
                        TabCreationState.LIVE_IN_FOREGROUND,
                        false);

        // Verify it did not insert any child rows because the group is collapsed.
        assertThat(mModelList.size(), equalTo(1));
        assertThat(
                mModelList.get(0).model.get(TabProperties.TAB_GROUP_HEADER_ID),
                equalTo(TAB_GROUP_ID));
    }

    @Test
    public void tabAddition_NestedLayout_PinnedTab_ToBoundary() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);
        mMediator.initWithNative(mProfile);
        mMediator.resetWithListOfTabs(null, null, false);

        // Setup mTab1 as pinned, mTab2 as regular.
        when(mTab1.getIsPinned()).thenReturn(true);
        when(mTab2.getIsPinned()).thenReturn(false);

        // Prepare new tab: tab4 (pinned).
        Tab tab4 = prepareTab(TAB4_ID, TAB4_TITLE, TAB4_URL);
        when(tab4.getIsPinned()).thenReturn(true);

        mockTabIndexes(mTab1, mTab2);

        // Reset list with mTab1 (pinned) and mTab2 (regular).
        mMediator.resetWithListOfTabs(List.of(mTab1, mTab2), null, false);

        // List contains: [0] Pinned Tab 1, [1] Regular Tab 2.
        assertEquals(2, mModelList.size());

        mockTabIndexes(mTab1, tab4, mTab2);
        mTabModelObserverCaptor
                .getValue()
                .didAddTab(
                        tab4,
                        TabLaunchType.FROM_CHROME_UI,
                        TabCreationState.LIVE_IN_FOREGROUND,
                        false);

        // List should contain: [0] Pinned Tab 1, [1] Pinned Tab 4, [2] Regular Tab 2.
        assertEquals(3, mModelList.size());
        assertEquals(TAB4_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));
        assertTrue(mModelList.get(1).model.get(TabProperties.IS_PINNED));
        assertEquals(TAB2_ID, mModelList.get(2).model.get(TabProperties.TAB_ID));
    }

    @Test
    public void tabAddition_NestedLayout_RegularTab_AfterPinnedSection() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);
        mMediator.initWithNative(mProfile);
        mMediator.resetWithListOfTabs(null, null, false);

        // Setup mTab1 as pinned, mTab2 as regular.
        when(mTab1.getIsPinned()).thenReturn(true);
        when(mTab2.getIsPinned()).thenReturn(false);

        // Prepare new tab: tab3 (regular).
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        when(tab3.getIsPinned()).thenReturn(false);

        mockTabIndexes(mTab1, mTab2, tab3);

        // Reset list with mTab1 (pinned) and mTab2 (regular).
        mMediator.resetWithListOfTabs(List.of(mTab1, mTab2), null, false);

        // List contains: [0] Pinned Tab 1, [1] Regular Tab 2.
        assertEquals(2, mModelList.size());

        // Add regular tab3 (index 2). It should go after all regular tabs.
        mTabModelObserverCaptor
                .getValue()
                .didAddTab(
                        tab3,
                        TabLaunchType.FROM_CHROME_UI,
                        TabCreationState.LIVE_IN_FOREGROUND,
                        false);

        // List should contain: [0] Pinned Tab 1, [1] Regular Tab 2, [2] Regular Tab 3.
        assertEquals(3, mModelList.size());
        assertEquals(TAB3_ID, mModelList.get(2).model.get(TabProperties.TAB_ID));
    }

    @Test
    public void tabAddition_withArchivedTabsMessagePresent() {
        mModelList.clear();
        when(mPropertyModel.get(CARD_TYPE)).thenReturn(MESSAGE);
        when(mPropertyModel.get(MESSAGE_TYPE)).thenReturn(ARCHIVED_TABS_MESSAGE);
        when(mPropertyModel.containsKeyEqualTo(MESSAGE_TYPE, ARCHIVED_TABS_MESSAGE))
                .thenReturn(true);
        mMediator.addSpecialItemToModel(0, UiType.ARCHIVED_TABS_MESSAGE, mPropertyModel);

        assertThat(mModelList.size(), equalTo(1));

        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        mockTabIndexes(newTab);

        mTabModelObserverCaptor
                .getValue()
                .didAddTab(
                        newTab,
                        TabLaunchType.FROM_CHROME_UI,
                        TabCreationState.LIVE_IN_FOREGROUND,
                        false);

        assertThat(mModelList.size(), equalTo(2));
        assertThat(mModelList.get(0).model.get(MESSAGE_TYPE), equalTo(ARCHIVED_TABS_MESSAGE));
        assertThat(mModelList.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB3_ID));
    }

    @Test
    public void testDidMoveTab_NestedLayout_Standalone() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);

        // Assume that moveTab in TabModel is finished.
        mockTabIndexes(mTab2, mTab1);

        assertThat(mModelList.size(), equalTo(2));
        assertThat(mModelList.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB2_ID));
        assertThat(mModelList.get(1).model.get(TabProperties.TITLE), equalTo(TAB2_TITLE));

        mTabModelObserverCaptor.getValue().didMoveTab(mTab2, POSITION2, POSITION1);

        assertThat(mModelList.size(), equalTo(2));
        assertThat(mModelList.get(0).model.get(TabProperties.TAB_ID), equalTo(TAB2_ID));
        assertThat(mModelList.get(0).model.get(TabProperties.TITLE), equalTo(TAB2_TITLE));
    }

    @Test
    public void testDidMoveTab_GroupedLayout_Standalone() {
        setUpTabListMediator(TabListMediatorType.TAB_SWITCHER, TabListMode.GRID);

        // Assume that moveTab in TabModel is finished.
        mockTabIndexes(mTab2, mTab1);

        assertThat(mModelList.size(), equalTo(2));
        assertThat(mModelList.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB2_ID));
        assertThat(mModelList.get(1).model.get(TabProperties.TITLE), equalTo(TAB2_TITLE));

        mTabModelObserverCaptor.getValue().didMoveTab(mTab2, POSITION2, POSITION1);

        assertThat(mModelList.size(), equalTo(2));
        assertThat(mModelList.get(0).model.get(TabProperties.TAB_ID), equalTo(TAB2_ID));
        assertThat(mModelList.get(0).model.get(TabProperties.TITLE), equalTo(TAB2_TITLE));
    }

    @Test
    public void testDidMoveTab_FlatLayout_SkipStandalone() {
        setUpTabListMediator(TabListMediatorType.TAB_GRID_DIALOG, TabListMode.GRID);

        // Assume that moveTab in TabModel is finished.
        mockTabIndexes(mTab2, mTab1);

        assertThat(mModelList.size(), equalTo(2));
        assertThat(mModelList.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB2_ID));
        assertThat(mModelList.get(1).model.get(TabProperties.TITLE), equalTo(TAB2_TITLE));

        mTabModelObserverCaptor.getValue().didMoveTab(mTab2, POSITION2, POSITION1);

        // Should skip, so no change in ModelList.
        assertThat(mModelList.size(), equalTo(2));
        assertThat(mModelList.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB2_ID));
        assertThat(mModelList.get(1).model.get(TabProperties.TITLE), equalTo(TAB2_TITLE));
    }

    @Test
    public void testDidMoveTab_NestedLayout_SkipGrouped() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);

        // Assume that moveTab in TabModel is finished.
        mockTabIndexes(mTab2, mTab1);

        when(mTab2.getTabGroupId()).thenReturn(TabGroupId.generateNew());

        assertThat(mModelList.size(), equalTo(2));
        assertThat(mModelList.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB2_ID));
        assertThat(mModelList.get(1).model.get(TabProperties.TITLE), equalTo(TAB2_TITLE));

        mTabModelObserverCaptor.getValue().didMoveTab(mTab2, POSITION2, POSITION1);

        // Should skip, so no change in ModelList.
        assertThat(mModelList.size(), equalTo(2));
        assertThat(mModelList.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB2_ID));
        assertThat(mModelList.get(1).model.get(TabProperties.TITLE), equalTo(TAB2_TITLE));
    }

    @Test
    public void testDidMoveTab_NestedLayout_SkipUngrouping() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);

        // Assume that moveTab in TabModel is finished.
        mockTabIndexes(mTab2, mTab1);

        // Mock UI still thinking the tab is grouped.
        mModelList.get(1).model.set(TabProperties.TAB_GROUP_ID, TabGroupId.generateNew());

        assertThat(mModelList.size(), equalTo(2));
        assertThat(mModelList.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB2_ID));
        assertThat(mModelList.get(1).model.get(TabProperties.TITLE), equalTo(TAB2_TITLE));

        mTabModelObserverCaptor.getValue().didMoveTab(mTab2, POSITION2, POSITION1);

        // Should skip, so no change in ModelList.
        assertThat(mModelList.size(), equalTo(2));
        assertThat(mModelList.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB2_ID));
        assertThat(mModelList.get(1).model.get(TabProperties.TITLE), equalTo(TAB2_TITLE));
    }

    @Test
    public void testDidMoveTab_GroupedLayout_SkipUngrouping() {
        setUpTabListMediator(TabListMediatorType.TAB_SWITCHER, TabListMode.GRID);

        // Assume that moveTab in TabModel is finished.
        mockTabIndexes(mTab2, mTab1);

        // Mock UI still thinking the tab is grouped via group card.
        mModelList.get(1).model.set(TabProperties.TAB_GROUP_HEADER_ID, TabGroupId.generateNew());

        assertThat(mModelList.size(), equalTo(2));
        assertThat(mModelList.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB2_ID));
        assertThat(mModelList.get(1).model.get(TabProperties.TITLE), equalTo(TAB2_TITLE));

        mTabModelObserverCaptor.getValue().didMoveTab(mTab2, POSITION2, POSITION1);

        // Should skip, so no change in ModelList.
        assertThat(mModelList.size(), equalTo(2));
        assertThat(mModelList.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB2_ID));
        assertThat(mModelList.get(1).model.get(TabProperties.TITLE), equalTo(TAB2_TITLE));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_TAB_UI_REFACTOR)
    public void testUngroupAllTabs_GroupedLayout_featureDisabled() {
        setUpTabListMediator(TabListMediatorType.TAB_SWITCHER, TabListMode.GRID);
        mMediator.initWithNative(mProfile);

        initAndAssertAllProperties();

        // Group has mTab1 (representative) and mTab2.
        List<Tab> tabs = List.of(mTab1, mTab2);
        createTabGroup(tabs, TAB_GROUP_ID);
        mockRepresentativeTabs(mTab1);
        mMediator.resetWithListOfTabs(List.of(mTab1), null, false);

        assertEquals(1, mModelList.size());
        PropertyModel groupCardModel = mModelList.get(0).model;
        assertEquals(TAB1_ID, groupCardModel.get(TabProperties.TAB_ID));
        assertEquals(TAB_GROUP_ID, groupCardModel.get(TabProperties.TAB_GROUP_HEADER_ID));

        // Ungroup mTab2 (non-representative).
        when(mTab2.getTabGroupId()).thenReturn(null);
        mockTabIndexes(mTab1, mTab2);
        mockRepresentativeTabs(mTab1, mTab2);
        when(mTabModel.getTabCountForGroup(TAB_GROUP_ID)).thenReturn(1);
        mTabModelObserverCaptor.getValue().didMoveTab(mTab2, POSITION2, POSITION1);
        mTabGroupObserverCaptor.getValue().didMoveTabOutOfGroup(mTab2, TAB_GROUP_ID);

        // Group now only has mTab1, but in TabModel it's already ungrouped.
        when(mTab1.getTabGroupId()).thenReturn(null);
        when(mTabModel.getTabCountForGroup(TAB_GROUP_ID)).thenReturn(0);
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(false);
        when(mTabModel.getGroupLastShownTabId(TAB_GROUP_ID)).thenReturn(Tab.INVALID_TAB_ID);

        // Move the remaining representative tab.
        mTabModelObserverCaptor.getValue().didMoveTab(mTab1, POSITION2, POSITION1);

        // Call didMoveTabOutOfGroup for the last tab.
        mTabGroupObserverCaptor.getValue().didMoveTabOutOfGroup(mTab1, TAB_GROUP_ID);

        // Verify model list now contains two standalone tabs.
        assertEquals(2, mModelList.size());
        assertEquals(TAB1_ID, mModelList.get(0).model.get(TabProperties.TAB_ID));
        assertEquals(TAB2_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));
    }

    @Test
    public void testUngroupAllTabs_GroupedLayout() {
        setUpTabListMediator(TabListMediatorType.TAB_SWITCHER, TabListMode.GRID);
        mMediator.initWithNative(mProfile);

        initAndAssertAllProperties();

        // Group has mTab1 and mTab2.
        List<Tab> tabs = List.of(mTab1, mTab2);
        createTabGroup(tabs, TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(List.of(mTab1), null, false);

        assertEquals(1, mModelList.size());
        PropertyModel groupCardModel = mModelList.get(0).model;
        assertEquals(TAB_GROUP, groupCardModel.get(CARD_TYPE));
        assertEquals(TAB_GROUP_ID, groupCardModel.get(TabProperties.TAB_GROUP_HEADER_ID));

        // Ungroup mTab2.
        when(mTab2.getTabGroupId()).thenReturn(null);
        when(mTabModel.isTabInTabGroup(mTab2)).thenReturn(false);
        mockTabIndexes(mTab1, mTab2);
        when(mTabModel.getTabCountForGroup(TAB_GROUP_ID)).thenReturn(1);
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(List.of(mTab1));
        mTabModelObserverCaptor.getValue().didMoveTab(mTab2, POSITION2, POSITION1);
        mTabGroupObserverCaptor.getValue().didMoveTabOutOfGroup(mTab2, TAB_GROUP_ID);

        // Card for mTab2 is added, group card for TAB_GROUP_ID remains.
        assertEquals(2, mModelList.size());

        // Group dissolves when mTab1 is also ungrouped.
        when(mTab1.getTabGroupId()).thenReturn(null);
        when(mTabModel.isTabInTabGroup(mTab1)).thenReturn(false);
        when(mTabModel.getTabCountForGroup(TAB_GROUP_ID)).thenReturn(0);
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(List.of());
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(false);

        // Move mTab1 and notify didMoveTabOutOfGroup.
        mTabModelObserverCaptor.getValue().didMoveTab(mTab1, POSITION2, POSITION1);
        mTabGroupObserverCaptor.getValue().didMoveTabOutOfGroup(mTab1, TAB_GROUP_ID);

        // didRemoveTabGroup removes the TAB_GROUP card.
        mTabGroupObserverCaptor
                .getValue()
                .didRemoveTabGroup(TAB_GROUP_ID, DidRemoveTabGroupReason.UNGROUP);

        // Verify model list now contains two standalone tabs.
        assertEquals(2, mModelList.size());
        assertEquals(TAB1_ID, mModelList.get(0).model.get(TabProperties.TAB_ID));
        assertEquals(TAB, mModelList.get(0).model.get(CARD_TYPE));
        assertEquals(TAB2_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));
        assertEquals(TAB, mModelList.get(1).model.get(CARD_TYPE));
    }

    @Test
    public void testHidingClearsCardState() {
        initAndAssertAllProperties();
        TabGridItemTouchHelperCallback callback = getItemTouchHelperCallback();
        callback.setRecyclerView(mRecyclerView);

        when(mViewHolder1.getBindingAdapterPosition()).thenReturn(POSITION1);
        when(mViewHolder1.getItemViewType()).thenReturn(UiType.TAB);

        callback.onSelectedChanged(mViewHolder1, ItemTouchHelper.ACTION_STATE_DRAG);
        assertThat(
                mModelList.get(POSITION1).model.get(CardProperties.CARD_ANIMATION_STATUS),
                equalTo(AnimationStatus.SELECTED_CARD_ZOOM_IN));
        assertThat(mModelList.get(POSITION1).model.get(CARD_ALPHA), equalTo(0.8f));

        mMediator.postHiding();

        assertThat(
                mModelList.get(POSITION1).model.get(CardProperties.CARD_ANIMATION_STATUS),
                equalTo(AnimationStatus.SELECTED_CARD_ZOOM_OUT));
        assertThat(mModelList.get(POSITION1).model.get(CARD_ALPHA), equalTo(1f));
    }

    @Test
    public void testTabGroupIdAndHeaderIdMutualExclusivity() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);

        Tab childTab = prepareTab(TAB1_ID, TAB1_TITLE, TAB1_URL);
        when(mTabModel.isTabInTabGroup(childTab)).thenReturn(true);
        when(childTab.getTabGroupId()).thenReturn(TAB_GROUP_ID);
        when(mTabModel.getRelatedTabList(TAB1_ID)).thenReturn(List.of(childTab));
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(List.of(childTab));
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(true);

        // Force the group to be expanded so resetWithListOfTabs inserts both the header and the
        // child.
        when(mTabModel.getTabGroupCollapsed(TAB_GROUP_ID)).thenReturn(false);

        // Reset the mediator. It will process childTab, realize it's part of a group,
        // insert the header card first, and then since it's expanded, insert the child card.
        mMediator.resetWithListOfTabs(List.of(childTab), null, false);

        // The first card should be the group header.
        PropertyModel headerModel = mModelList.get(0).model;
        assertEquals(TAB_GROUP_ID, headerModel.get(TabProperties.TAB_GROUP_HEADER_ID));
        assertNull(headerModel.get(TabProperties.TAB_GROUP_ID));
        assertEquals(TAB_GROUP, headerModel.get(CARD_TYPE));
        assertEquals(TAB1_ID, headerModel.get(TabProperties.TAB_ID));

        // The second card should be the child tab.
        PropertyModel childModel = mModelList.get(1).model;
        assertEquals(TAB_GROUP_ID, childModel.get(TabProperties.TAB_GROUP_ID));
        assertNull(childModel.get(TabProperties.TAB_GROUP_HEADER_ID));
        assertEquals(TAB, childModel.get(CARD_TYPE));
        assertEquals(TAB1_ID, childModel.get(TabProperties.TAB_ID));

        // getIndexFromTabId should skip the header card and find the child tab.
        assertEquals(1, mMediator.getIndexFromTabId(TAB1_ID));
    }

    @Test
    public void tabSelection() {
        PropertyModel model0 = mModelList.get(0).model;
        PropertyModel model1 = mModelList.get(1).model;
        ThumbnailFetcher tab1Fetcher = model0.get(TabProperties.THUMBNAIL_FETCHER);
        ThumbnailFetcher tab2Fetcher = model1.get(TabProperties.THUMBNAIL_FETCHER);
        assertNotNull(tab1Fetcher);
        assertNotNull(tab2Fetcher);
        tab1Fetcher = mThumbnailFetcher1;
        model0.set(TabProperties.THUMBNAIL_FETCHER, tab1Fetcher);
        tab2Fetcher = mThumbnailFetcher2;
        model1.set(TabProperties.THUMBNAIL_FETCHER, tab2Fetcher);

        mTabModelObserverCaptor
                .getValue()
                .didSelectTab(mTab2, TabLaunchType.FROM_CHROME_UI, TAB1_ID);

        assertEquals(2, mModelList.size());
        assertFalse(model0.get(TabProperties.IS_SELECTED));
        assertNotEquals(model0.get(TabProperties.THUMBNAIL_FETCHER), tab1Fetcher);
        verify(tab1Fetcher).cancel();
        assertTrue(model1.get(TabProperties.IS_SELECTED));
        assertNotEquals(model1.get(TabProperties.THUMBNAIL_FETCHER), tab2Fetcher);
        verify(tab2Fetcher).cancel();
    }

    @Test
    public void tabSelection_Group() {
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab2, newTab);
        createTabGroup(tabs, TAB_GROUP_ID);

        ThumbnailFetcher tab1Fetcher = mModelList.get(0).model.get(TabProperties.THUMBNAIL_FETCHER);
        ThumbnailFetcher tab2Fetcher = mModelList.get(1).model.get(TabProperties.THUMBNAIL_FETCHER);

        // Select tab 3 although the represenative tab 2 should update.
        mTabModelObserverCaptor
                .getValue()
                .didSelectTab(newTab, TabLaunchType.FROM_CHROME_UI, TAB1_ID);

        assertThat(mModelList.size(), equalTo(2));
        assertThat(mModelList.get(0).model.get(TabProperties.IS_SELECTED), equalTo(false));
        assertNotEquals(mModelList.get(0).model.get(TabProperties.THUMBNAIL_FETCHER), tab1Fetcher);
        assertThat(mModelList.get(1).model.get(TabProperties.IS_SELECTED), equalTo(true));
        assertNotEquals(mModelList.get(1).model.get(TabProperties.THUMBNAIL_FETCHER), tab2Fetcher);
    }

    @Test
    public void tabSelection_Nested_Header() {
        Tab tab3 = setUpNestedLayoutWithTwoTabGroup(/* isCollapsed= */ false);
        int tab3Index = mMediator.getIndexFromTabId(TAB3_ID);
        mModelList.removeAt(tab3Index);

        PropertyModel headerModel = mModelList.get(0).model;

        mTabModelObserverCaptor
                .getValue()
                .didSelectTab(tab3, TabSelectionType.FROM_UNDO, mTab2.getId());

        // Verify the header is not selected.
        assertThat(headerModel.get(TabProperties.IS_SELECTED), equalTo(false));
    }

    // Regression test for: crbug.com/349773923.
    @Test
    public void tabSelection_LeaveGroupClears() {
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab2, newTab);
        createTabGroup(tabs, TAB_GROUP_ID);

        ThumbnailFetcher tab1Fetcher = mModelList.get(0).model.get(TabProperties.THUMBNAIL_FETCHER);
        ThumbnailFetcher tab2Fetcher = mModelList.get(1).model.get(TabProperties.THUMBNAIL_FETCHER);

        // Select tab 3 although the represenative tab 2 should update.
        mTabModelObserverCaptor
                .getValue()
                .didSelectTab(newTab, TabLaunchType.FROM_CHROME_UI, TAB1_ID);

        assertThat(mModelList.size(), equalTo(2));
        assertThat(mModelList.get(0).model.get(TabProperties.IS_SELECTED), equalTo(false));
        assertNotEquals(mModelList.get(0).model.get(TabProperties.THUMBNAIL_FETCHER), tab1Fetcher);
        assertThat(mModelList.get(1).model.get(TabProperties.IS_SELECTED), equalTo(true));
        assertNotEquals(mModelList.get(1).model.get(TabProperties.THUMBNAIL_FETCHER), tab2Fetcher);

        tab1Fetcher = mModelList.get(0).model.get(TabProperties.THUMBNAIL_FETCHER);
        tab2Fetcher = mModelList.get(1).model.get(TabProperties.THUMBNAIL_FETCHER);

        // Select tab 1 again and the other group should unselect.
        mTabModelObserverCaptor
                .getValue()
                .didSelectTab(mTab1, TabLaunchType.FROM_CHROME_UI, TAB3_ID);

        assertThat(mModelList.size(), equalTo(2));
        assertThat(mModelList.get(0).model.get(TabProperties.IS_SELECTED), equalTo(true));
        assertNotEquals(mModelList.get(0).model.get(TabProperties.THUMBNAIL_FETCHER), tab1Fetcher);
        assertThat(mModelList.get(1).model.get(TabProperties.IS_SELECTED), equalTo(false));
        assertNotEquals(mModelList.get(1).model.get(TabProperties.THUMBNAIL_FETCHER), tab2Fetcher);
    }

    @Test
    public void tabSelection_updatePreviousSelectedTabThumbnailFetcher() {
        mMediator = new MediatorBuilder().setUndoBarExplicitTrigger(null).build();
        mMediator.initWithNative(mProfile);

        initAndAssertAllProperties();
        // mTabModelObserverCaptor captures on every resetWithListOfTabs call.
        verify(mTabModel, times(2)).addObserver(mTabModelObserverCaptor.capture());

        ThumbnailFetcher tab1Fetcher = mModelList.get(0).model.get(TabProperties.THUMBNAIL_FETCHER);
        ThumbnailFetcher tab2Fetcher = mModelList.get(1).model.get(TabProperties.THUMBNAIL_FETCHER);

        mTabModelObserverCaptor
                .getValue()
                .didSelectTab(mTab2, TabLaunchType.FROM_CHROME_UI, TAB1_ID);

        assertThat(mModelList.size(), equalTo(2));
        assertThat(mModelList.get(0).model.get(TabProperties.IS_SELECTED), equalTo(false));
        assertNotEquals(tab1Fetcher, mModelList.get(0).model.get(TabProperties.THUMBNAIL_FETCHER));
        assertThat(mModelList.get(1).model.get(TabProperties.IS_SELECTED), equalTo(true));
        assertNotEquals(tab2Fetcher, mModelList.get(1).model.get(TabProperties.THUMBNAIL_FETCHER));
    }

    @Test
    public void tabClosureUndone() {
        assertThat(mModelList.size(), equalTo(2));

        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(mTab2);

        assertThat(mModelList.size(), equalTo(1));
        assertThat(mModelList.get(0).model.get(TabProperties.TAB_ID), equalTo(TAB1_ID));

        mTabModelObserverCaptor.getValue().tabClosureUndone(mTab2);

        assertThat(mModelList.size(), equalTo(2));
        assertThat(mModelList.get(0).model.get(TabProperties.TAB_ID), equalTo(TAB1_ID));
        assertThat(mModelList.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB2_ID));
        assertThat(mModelList.get(1).model.get(TabProperties.TITLE), equalTo(TAB2_TITLE));
    }

    @Test
    public void tabClosureUndone_SingleTabGroup() {
        assertThat(mModelList.size(), equalTo(2));

        createTabGroup(List.of(mTab2), TAB_GROUP_ID);

        mTabModel.setTabGroupTitle(TAB_GROUP_ID, CUSTOMIZED_DIALOG_TITLE1);
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(false);
        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(mTab2);

        assertThat(mModelList.size(), equalTo(1));
        assertThat(mModelList.get(0).model.get(TabProperties.TAB_ID), equalTo(TAB1_ID));

        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(true);
        mTabModelObserverCaptor.getValue().tabClosureUndone(mTab2);

        assertThat(mModelList.size(), equalTo(2));
        assertThat(mModelList.get(0).model.get(TabProperties.TAB_ID), equalTo(TAB1_ID));
        assertThat(mModelList.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB2_ID));
        assertThat(
                mModelList.get(1).model.get(TabProperties.TITLE),
                equalTo(CUSTOMIZED_DIALOG_TITLE1));
    }

    @Test
    public void tabClosureUndone_Nested_ExpandedGroup() {
        Tab tab3 = setUpNestedLayoutWithTwoTabGroup(/* isCollapsed= */ false);

        assertThat(mModelList.size(), equalTo(3));
        assertThat(
                mModelList.get(0).model.get(TabProperties.TAB_GROUP_HEADER_ID),
                equalTo(TAB_GROUP_ID));
        assertThat(mModelList.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB1_ID));
        assertThat(mModelList.get(2).model.get(TabProperties.TAB_ID), equalTo(TAB3_ID));

        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(tab3);
        assertThat(mModelList.size(), equalTo(2)); // Header, tab1

        // Simulate closing last tab in group. This should also remove the header.
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(false);
        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(mTab1);
        mTabGroupObserverCaptor
                .getValue()
                .didRemoveTabGroup(TAB_GROUP_ID, DidRemoveTabGroupReason.CLOSE);
        assertThat(mModelList.size(), equalTo(0));

        // Simulate undoing the closure of the group.
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(true);
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(List.of(mTab1));
        when(mTabModel.getTabGroupTitle(TAB_GROUP_ID)).thenReturn(CUSTOMIZED_DIALOG_TITLE1);

        mTabModelObserverCaptor.getValue().tabClosureUndone(mTab1);

        // Verify it created exactly one header and inserted tab1.
        assertThat(mModelList.size(), equalTo(2));
        assertThat(
                mModelList.get(0).model.get(TabProperties.TAB_GROUP_HEADER_ID),
                equalTo(TAB_GROUP_ID));
        assertThat(
                mModelList.get(0).model.get(TabProperties.TITLE),
                equalTo(CUSTOMIZED_DIALOG_TITLE1));
        assertThat(mModelList.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB1_ID));

        // Undo tab3
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(List.of(mTab1, tab3));

        mTabModelObserverCaptor.getValue().tabClosureUndone(tab3);

        // Verify it inserted tab3 as a child row, and did not create a second header.
        assertThat(mModelList.size(), equalTo(3));
        assertThat(
                mModelList.get(0).model.get(TabProperties.TAB_GROUP_HEADER_ID),
                equalTo(TAB_GROUP_ID));
        assertThat(
                mModelList.get(0).model.get(TabProperties.TITLE),
                equalTo(CUSTOMIZED_DIALOG_TITLE1));
        assertThat(mModelList.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB1_ID));
        assertThat(mModelList.get(2).model.get(TabProperties.TAB_ID), equalTo(TAB3_ID));
    }

    @Test
    public void tabClosureUndone_Nested_CollapsedGroup() {
        Tab tab3 = setUpNestedLayoutWithTwoTabGroup(/* isCollapsed= */ true);

        assertThat(mModelList.size(), equalTo(1));
        assertThat(
                mModelList.get(0).model.get(TabProperties.TAB_GROUP_HEADER_ID),
                equalTo(TAB_GROUP_ID));

        // Simulate closing the collapsed group.
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(false);
        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(mTab1);
        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(tab3);
        mTabGroupObserverCaptor
                .getValue()
                .didRemoveTabGroup(TAB_GROUP_ID, DidRemoveTabGroupReason.CLOSE);
        assertThat(mModelList.size(), equalTo(0));

        // Simulate undoing the closure of the group.
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(true);
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(List.of(mTab1));
        when(mTabModel.getTabGroupCollapsed(TAB_GROUP_ID)).thenReturn(true);
        when(mTabModel.getTabGroupTitle(TAB_GROUP_ID)).thenReturn(CUSTOMIZED_DIALOG_TITLE1);

        mTabModelObserverCaptor.getValue().tabClosureUndone(mTab1);

        // Verify it created exactly one header and no child tabs.
        assertThat(mModelList.size(), equalTo(1));
        assertThat(
                mModelList.get(0).model.get(TabProperties.TAB_GROUP_HEADER_ID),
                equalTo(TAB_GROUP_ID));
        assertThat(
                mModelList.get(0).model.get(TabProperties.TITLE),
                equalTo(CUSTOMIZED_DIALOG_TITLE1));

        // Undo tab3.
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(List.of(mTab1, tab3));
        mTabModelObserverCaptor.getValue().tabClosureUndone(tab3);

        // Verify it still only has one header and no child tabs.
        assertThat(mModelList.size(), equalTo(1));
        assertThat(
                mModelList.get(0).model.get(TabProperties.TAB_GROUP_HEADER_ID),
                equalTo(TAB_GROUP_ID));
        assertThat(
                mModelList.get(0).model.get(TabProperties.TITLE),
                equalTo(CUSTOMIZED_DIALOG_TITLE1));
    }

    @Test
    public void tabClosureUndone_RecordsUserAction_GridTabSwitcher() {
        var userActionTester = new UserActionTester();
        initAndAssertAllProperties();

        mModelList
                .get(1)
                .model
                .get(TabProperties.TAB_ACTION_BUTTON_DATA)
                .tabActionListener
                .run(mItemView2, TAB2_ID, /* triggeringMotion= */ null);

        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(mTab2);
        mTabModelObserverCaptor.getValue().tabClosureUndone(mTab2);

        assertTrue(userActionTester.getActions().contains("GridTabSwitch.UndoCloseTab"));
    }

    @Test
    public void tabClosureUndone_RecordsUserAction_VerticalTabs() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.GRID);
        var userActionTester = new UserActionTester();
        initAndAssertAllProperties();

        mModelList
                .get(1)
                .model
                .get(TabProperties.TAB_ACTION_BUTTON_DATA)
                .tabActionListener
                .run(mItemView2, TAB2_ID, /* triggeringMotion= */ null);

        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(mTab2);
        mTabModelObserverCaptor.getValue().tabClosureUndone(mTab2);

        assertTrue(userActionTester.getActions().contains("Android.VerticalTabs.UndoCloseTab"));
    }

    @Test
    public void destroy_ClearsTabClosedFromTracking() {
        var userActionTester = new UserActionTester();
        initAndAssertAllProperties();

        mModelList
                .get(1)
                .model
                .get(TabProperties.TAB_ACTION_BUTTON_DATA)
                .tabActionListener
                .run(mItemView2, TAB2_ID, /* triggeringMotion= */ null);

        mMediator.destroy();

        mTabModelObserverCaptor.getValue().tabClosureUndone(mTab2);

        assertFalse(userActionTester.getActions().contains("GridTabSwitch.UndoCloseTab"));
    }

    @Test
    public void testCloseTabInGroup_withArchivedTabsMessagePresent() {
        when(mTabModel.containsTabGroup(any())).thenReturn(true);

        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, newTab);
        createTabGroup(tabs, TAB_GROUP_ID);
        assertThat(mModelList.size(), equalTo(2));

        when(mPropertyModel.get(CARD_TYPE)).thenReturn(MESSAGE);
        when(mPropertyModel.get(MESSAGE_TYPE)).thenReturn(ARCHIVED_TABS_MESSAGE);
        mMediator.addSpecialItemToModel(0, UiType.ARCHIVED_TABS_MESSAGE, mPropertyModel);
        assertThat(mModelList.size(), equalTo(3));

        // This crashed previously when it tried to update the message instead of the tab group
        // (crbug.com/347970497).
        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(newTab);
        verify(mPropertyModel, times(0)).set(eq(TabProperties.TAB_ID), anyInt());
    }

    @Test
    public void testShoppingFetcherActiveForForUngroupedTabs() {
        prepareForPriceDrop();
        resetWithRegularTabs(false);

        assertThat(mModelList.size(), equalTo(2));
        assertThat(
                mModelList.get(0).model.get(TabProperties.SHOPPING_PERSISTED_TAB_DATA_FETCHER),
                instanceOf(TabListMediator.ShoppingPersistedTabDataFetcher.class));
        assertThat(
                mModelList.get(1).model.get(TabProperties.SHOPPING_PERSISTED_TAB_DATA_FETCHER),
                instanceOf(TabListMediator.ShoppingPersistedTabDataFetcher.class));
    }

    @Test
    public void testShoppingFetcherInactiveForForGroupedTabs() {
        prepareForPriceDrop();
        resetWithRegularTabs(true);

        assertThat(mModelList.size(), equalTo(2));
        assertNull(mModelList.get(0).model.get(TabProperties.SHOPPING_PERSISTED_TAB_DATA_FETCHER));
        assertNull(mModelList.get(1).model.get(TabProperties.SHOPPING_PERSISTED_TAB_DATA_FETCHER));
    }

    @Test
    public void testShoppingFetcherGroupedThenUngrouped() {
        prepareForPriceDrop();
        resetWithRegularTabs(true);

        assertThat(mModelList.size(), equalTo(2));
        assertNull(mModelList.get(0).model.get(TabProperties.SHOPPING_PERSISTED_TAB_DATA_FETCHER));
        assertNull(mModelList.get(1).model.get(TabProperties.SHOPPING_PERSISTED_TAB_DATA_FETCHER));
        resetWithRegularTabs(false);
        assertThat(mModelList.size(), equalTo(2));
        assertEquals(TAB, mModelList.get(0).model.get(CARD_TYPE));
        assertEquals(TAB, mModelList.get(1).model.get(CARD_TYPE));
        assertNull(mModelList.get(0).model.get(TabProperties.TAB_GROUP_HEADER_ID));
        assertNull(mModelList.get(1).model.get(TabProperties.TAB_GROUP_HEADER_ID));
        assertThat(
                mModelList.get(0).model.get(TabProperties.SHOPPING_PERSISTED_TAB_DATA_FETCHER),
                instanceOf(TabListMediator.ShoppingPersistedTabDataFetcher.class));
        assertThat(
                mModelList.get(1).model.get(TabProperties.SHOPPING_PERSISTED_TAB_DATA_FETCHER),
                instanceOf(TabListMediator.ShoppingPersistedTabDataFetcher.class));
    }

    @Test
    public void testShoppingFetcherUngroupedThenGrouped() {
        prepareForPriceDrop();
        resetWithRegularTabs(false);

        assertThat(mModelList.size(), equalTo(2));
        assertThat(
                mModelList.get(0).model.get(TabProperties.SHOPPING_PERSISTED_TAB_DATA_FETCHER),
                instanceOf(TabListMediator.ShoppingPersistedTabDataFetcher.class));
        assertThat(
                mModelList.get(1).model.get(TabProperties.SHOPPING_PERSISTED_TAB_DATA_FETCHER),
                instanceOf(TabListMediator.ShoppingPersistedTabDataFetcher.class));
        resetWithRegularTabs(true);
        assertThat(mModelList.size(), equalTo(2));
        assertEquals(TAB_GROUP, mModelList.get(0).model.get(CARD_TYPE));
        assertEquals(TAB_GROUP, mModelList.get(1).model.get(CARD_TYPE));
        assertEquals(TAB_GROUP_ID, mModelList.get(0).model.get(TabProperties.TAB_GROUP_HEADER_ID));
        assertEquals(TAB_GROUP_ID, mModelList.get(1).model.get(TabProperties.TAB_GROUP_HEADER_ID));
        assertNull(mModelList.get(0).model.get(TabProperties.SHOPPING_PERSISTED_TAB_DATA_FETCHER));
        assertNull(mModelList.get(1).model.get(TabProperties.SHOPPING_PERSISTED_TAB_DATA_FETCHER));
    }

    @Test
    public void didMoveTabOutOfGroup_CreatesSingleTabGroup() {
        List<Tab> tabs = List.of(mTab1, mTab2);
        createTabGroup(tabs, TAB_GROUP_ID);

        mTabGroupObserverCaptor.getValue().didMergeTabToGroup(mTab2, /* isDestinationTab= */ false);
        assertEquals(1, mModelList.size());

        // Mock that mTab2 is moved out of the group, but immediately put into a new single tab
        // group.
        TabGroupId newGroupId = TabGroupId.generateNew();
        when(mTabModel.isTabInTabGroup(mTab1)).thenReturn(true);
        when(mTabModel.isTabInTabGroup(mTab2)).thenReturn(true);
        when(mTab2.getTabGroupId()).thenReturn(newGroupId);
        when(mTabModel.getTabCountForGroup(TAB_GROUP_ID)).thenReturn(1);
        when(mTabModel.getTabCountForGroup(newGroupId)).thenReturn(1);
        when(mTabModel.containsTabGroup(newGroupId)).thenReturn(true);

        mTabGroupObserverCaptor.getValue().didMoveTabOutOfGroup(mTab2, TAB_GROUP_ID);

        assertEquals(2, mModelList.size());
        // Verify that mTab2's new card was created as a Tab Group Header card!
        assertNotNull(mModelList.get(POSITION2).model.get(TabProperties.TAB_GROUP_CARD_COLOR));
        assertNull(mModelList.get(POSITION2).model.get(TabProperties.TAB_GROUP_ID));
    }

    @Test
    public void didMoveTabOutOfGroup_UndoGrouped_OneAdjacentTab() {
        // Assume there are 3 tabs in TabModel, mTab2 just grouped with mTab1;
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, tab3);
        mMediator.resetWithListOfTabs(tabs, null, false);
        assertThat(mModelList.size(), equalTo(2));

        // Assume undo grouping mTab2 with mTab1.
        mockTabIndexes(mTab1, mTab2, tab3);

        mTabGroupObserverCaptor.getValue().didMoveTabOutOfGroup(mTab2, TAB_GROUP_ID);

        assertThat(mModelList.size(), equalTo(3));
        assertThat(mMediator.getIndexFromTabId(TAB1_ID), equalTo(0));
        assertThat(mMediator.getIndexFromTabId(TAB2_ID), equalTo(1));
        assertThat(mMediator.getIndexFromTabId(TAB3_ID), equalTo(2));
    }

    @Test
    public void didMoveTabOutOfGroup_UndoForwardGrouped_OneTab() {
        // Assume there are 3 tabs in TabModel, tab3 just grouped with mTab1;
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, mTab2);
        mMediator.resetWithListOfTabs(tabs, null, false);
        assertThat(mModelList.size(), equalTo(2));

        // Assume undo grouping tab3 with mTab1.
        mockTabIndexes(mTab1, mTab2, tab3);
        when(mTabModel.isTabInTabGroup(tab3)).thenReturn(false);

        mTabGroupObserverCaptor.getValue().didMoveTabOutOfGroup(tab3, TAB_GROUP_ID);

        assertThat(mModelList.size(), equalTo(3));
        assertThat(mMediator.getIndexFromTabId(TAB1_ID), equalTo(0));
        assertThat(mMediator.getIndexFromTabId(TAB2_ID), equalTo(1));
        assertThat(mMediator.getIndexFromTabId(TAB3_ID), equalTo(2));
    }

    @Test
    public void didMoveTabOutOfGroup_UndoBackwardGrouped_OneTab() {
        // Assume there are 3 tabs in TabModel, mTab1 just grouped with mTab2;
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab2, tab3);
        mMediator.resetWithListOfTabs(tabs, null, false);
        assertThat(mModelList.size(), equalTo(2));

        // Assume undo grouping mTab1 from mTab2.
        mockTabIndexes(mTab1, mTab2, tab3);
        when(mTabModel.isTabInTabGroup(mTab1)).thenReturn(false);

        mTabGroupObserverCaptor.getValue().didMoveTabOutOfGroup(mTab1, TAB_GROUP_ID);

        assertThat(mModelList.size(), equalTo(3));
        assertThat(mMediator.getIndexFromTabId(TAB1_ID), equalTo(0));
        assertThat(mMediator.getIndexFromTabId(TAB2_ID), equalTo(1));
        assertThat(mMediator.getIndexFromTabId(TAB3_ID), equalTo(2));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_TAB_UI_REFACTOR)
    public void didMoveTabOutOfGroup_UndoForwardGrouped_BetweenGroups_featureDisabled() {
        // Assume there are 3 tabs in TabModel, tab3, tab4, just grouped with mTab1;
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        Tab tab4 = prepareTab(TAB4_ID, TAB4_TITLE, TAB4_URL);
        when(mTabModel.iterator()).thenAnswer(_ -> List.of(mTab1, mTab2, tab3, tab4).iterator());
        when(mTabModel.getCount()).thenReturn(4);
        List<Tab> tabs = List.of(mTab1);
        mMediator.resetWithListOfTabs(tabs, null, false);
        assertThat(mModelList.size(), equalTo(1));

        // Assume undo grouping tab3 with mTab1.

        // Undo tab 3.
        mockRepresentativeTabs(mTab1, tab3);
        when(mTabModel.getTabAt(0)).thenReturn(mTab1);
        when(mTabModel.getTabAt(1)).thenReturn(mTab2);
        when(mTabModel.getTabAt(2)).thenReturn(tab4);
        when(mTabModel.getTabAt(3)).thenReturn(tab3);
        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        when(mTabModel.indexOf(mTab2)).thenReturn(1);
        when(mTabModel.indexOf(tab4)).thenReturn(2);
        when(mTabModel.indexOf(tab3)).thenReturn(3);
        when(mTabModel.isTabInTabGroup(tab3)).thenReturn(false);
        when(mTabModel.isTabInTabGroup(tab4)).thenReturn(true);
        TabGroupId groupId1 = TabGroupId.generateNew();
        when(mTabModel.getGroupLastShownTabId(groupId1)).thenReturn(TAB1_ID);
        mTabGroupObserverCaptor.getValue().didMoveTabOutOfGroup(tab3, groupId1);
        assertThat(mModelList.size(), equalTo(2));
        assertThat(mModelList.indexFromTabId(TAB1_ID), equalTo(0));
        assertThat(mModelList.indexFromTabId(TAB2_ID), equalTo(-1));
        assertThat(mModelList.indexFromTabId(TAB3_ID), equalTo(1));
        assertThat(mModelList.indexFromTabId(TAB4_ID), equalTo(-1));

        // Undo tab 4.
        when(mTabModel.indexOf(tab3)).thenReturn(2);
        when(mTabModel.indexOf(tab4)).thenReturn(3);
        when(mTabModel.isTabInTabGroup(tab3)).thenReturn(true);
        when(mTabModel.isTabInTabGroup(tab4)).thenReturn(true);
        when(mTabModel.getTabAt(2)).thenReturn(tab3);
        when(mTabModel.getTabAt(3)).thenReturn(tab4);
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(List.of(tab3, tab4));
        when(tab4.getTabGroupId()).thenReturn(TAB_GROUP_ID);
        when(mTabModel.getTabCountForGroup(TAB_GROUP_ID)).thenReturn(2);
        mTabGroupObserverCaptor.getValue().didMoveTabOutOfGroup(tab4, groupId1);
        assertThat(mModelList.size(), equalTo(2));

        mTabGroupObserverCaptor.getValue().didMergeTabToGroup(tab4, /* isDestinationTab= */ false);

        assertThat(mModelList.size(), equalTo(2));
        assertThat(mModelList.indexFromTabId(TAB1_ID), equalTo(0));
        assertThat(mModelList.indexFromTabId(TAB2_ID), equalTo(-1));
        assertThat(mModelList.indexFromTabId(TAB3_ID), equalTo(1));
        assertThat(mModelList.indexFromTabId(TAB4_ID), equalTo(-1));
    }

    @Test
    public void didMoveTabOutOfGroup_UndoForwardGrouped_BetweenGroups() {
        // Assume there are 4 tabs in TabModel, tab3, tab4, just grouped with mTab1, mTab2.
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        Tab tab4 = prepareTab(TAB4_ID, TAB4_TITLE, TAB4_URL);
        TabGroupId groupId1 = TabGroupId.generateNew();
        createTabGroup(List.of(mTab1, mTab2, tab3, tab4), groupId1);
        when(mTabModel.iterator()).thenAnswer(_ -> List.of(mTab1, mTab2, tab3, tab4).iterator());
        when(mTabModel.getCount()).thenReturn(4);
        List<Tab> tabs = List.of(mTab1);
        mMediator.resetWithListOfTabs(tabs, null, false);
        assertThat(mModelList.size(), equalTo(1));

        // Assume undo grouping tab3 with mTab1.

        // Undo tab 3.
        createTabGroup(List.of(mTab1, mTab2, tab4), groupId1);
        createTabGroup(List.of(tab3), TAB_GROUP_ID);
        mockTabIndexes(mTab1, mTab2, tab4, tab3);
        mTabGroupObserverCaptor.getValue().didMoveTabOutOfGroup(tab3, groupId1);
        mTabGroupObserverCaptor.getValue().didMergeTabToGroup(tab3, /* isDestinationTab= */ true);
        assertThat(mModelList.size(), equalTo(2));
        assertThat(mModelList.indexFromTabGroupId(groupId1), equalTo(0));
        assertThat(mModelList.indexFromTabGroupId(TAB_GROUP_ID), equalTo(1));

        // Undo tab 4.
        createTabGroup(List.of(mTab1, mTab2), groupId1);
        createTabGroup(List.of(tab3, tab4), TAB_GROUP_ID);
        when(mTabModel.indexOf(tab3)).thenReturn(2);
        when(mTabModel.indexOf(tab4)).thenReturn(3);
        when(mTabModel.getTabAt(2)).thenReturn(tab3);
        when(mTabModel.getTabAt(3)).thenReturn(tab4);
        mTabGroupObserverCaptor.getValue().didMoveTabOutOfGroup(tab4, groupId1);
        assertThat(mModelList.size(), equalTo(2));

        mTabGroupObserverCaptor.getValue().didMergeTabToGroup(tab4, /* isDestinationTab= */ false);

        assertThat(mModelList.size(), equalTo(2));
        assertThat(mModelList.indexFromTabGroupId(groupId1), equalTo(0));
        assertThat(mModelList.indexFromTabGroupId(TAB_GROUP_ID), equalTo(1));
        assertThat(mMediator.getIndexFromTabId(TAB1_ID), equalTo(0));
        assertThat(mMediator.getIndexFromTabId(TAB2_ID), equalTo(0));
        assertThat(mMediator.getIndexFromTabId(TAB3_ID), equalTo(1));
        assertThat(mMediator.getIndexFromTabId(TAB4_ID), equalTo(1));
    }

    @Test
    public void updateSpanCount_Portrait_SingleWindow() {
        initAndAssertAllProperties();
        // Mock that we are switching to portrait mode.
        Configuration configuration = new Configuration();
        configuration.orientation = Configuration.ORIENTATION_PORTRAIT;
        configuration.screenWidthDp = TabListCoordinator.MAX_SCREEN_WIDTH_COMPACT_DP - 1;

        mComponentCallbacksCaptor.getValue().onConfigurationChanged(configuration);

        verify(mGridLayoutManager).setSpanCount(TabListCoordinator.GRID_LAYOUT_SPAN_COUNT_COMPACT);
    }

    @Test
    public void updateSpanCount_Landscape_SingleWindow() {
        initAndAssertAllProperties();
        // Mock that we are switching to landscape mode.
        Configuration configuration = new Configuration();
        configuration.orientation = Configuration.ORIENTATION_LANDSCAPE;
        configuration.screenWidthDp = TabListCoordinator.MAX_SCREEN_WIDTH_MEDIUM_DP - 1;

        mComponentCallbacksCaptor.getValue().onConfigurationChanged(configuration);

        verify(mGridLayoutManager).setSpanCount(TabListCoordinator.GRID_LAYOUT_SPAN_COUNT_MEDIUM);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    public void updateSpanCount_onTablet_multipleScreenWidths() {
        initAndAssertAllProperties(3);
        // Mock tablet
        when(mResources.getInteger(R.integer.min_screen_width_bucket))
                .thenReturn(TabListCoordinator.MAX_SCREEN_WIDTH_MEDIUM_DP + 1);
        Configuration portraitConfiguration = new Configuration();
        portraitConfiguration.orientation = Configuration.ORIENTATION_LANDSCAPE;

        // Compact width
        portraitConfiguration.screenWidthDp = TabListCoordinator.MAX_SCREEN_WIDTH_COMPACT_DP - 1;
        mComponentCallbacksCaptor.getValue().onConfigurationChanged(portraitConfiguration);
        verify(mGridLayoutManager).setSpanCount(TabListCoordinator.GRID_LAYOUT_SPAN_COUNT_COMPACT);

        // Medium width
        portraitConfiguration.screenWidthDp = TabListCoordinator.MAX_SCREEN_WIDTH_MEDIUM_DP - 1;
        mComponentCallbacksCaptor.getValue().onConfigurationChanged(portraitConfiguration);
        verify(mGridLayoutManager).setSpanCount(TabListCoordinator.GRID_LAYOUT_SPAN_COUNT_MEDIUM);

        // Large width
        portraitConfiguration.screenWidthDp = TabListCoordinator.MAX_SCREEN_WIDTH_MEDIUM_DP + 1;
        mComponentCallbacksCaptor.getValue().onConfigurationChanged(portraitConfiguration);
        verify(mGridLayoutManager).setSpanCount(TabListCoordinator.GRID_LAYOUT_SPAN_COUNT_LARGE);
    }

    @Test
    public void getLatestTitle_NoTitleUrlFallback() {
        assertEquals(
                TAB1_TITLE,
                mMediator.getLatestTitleForTabOrGroup(mTab1, null, /* useDefault= */ true));

        when(mTab1.getTitle()).thenReturn("");
        assertEquals(
                TAB1_URL.getSpec(),
                mMediator.getLatestTitleForTabOrGroup(mTab1, null, /* useDefault= */ true));
    }

    @Test
    public void getLatestTitleForTabOrGroup_emptyTitle_initialNavigation() {
        when(mTab1.getTitle()).thenReturn("");
        when(mTab1.getWebContents()).thenReturn(mWebContents);
        when(mWebContents.getNavigationController()).thenReturn(mNavigationController);

        when(mNavigationController.isInitialNavigation()).thenReturn(true);
        assertEquals(
                "", mMediator.getLatestTitleForTabOrGroup(mTab1, null, /* useDefault= */ true));

        when(mNavigationController.isInitialNavigation()).thenReturn(false);
        assertEquals(
                TAB1_URL.getSpec(),
                mMediator.getLatestTitleForTabOrGroup(mTab1, null, /* useDefault= */ true));

        when(mNavigationController.isInitialNavigation()).thenReturn(true);
        when(mWebContents.isDestroyed()).thenReturn(true);
        assertEquals(
                TAB1_URL.getSpec(),
                mMediator.getLatestTitleForTabOrGroup(mTab1, null, /* useDefault= */ true));
    }

    @Test
    public void getLatestTitle_FlatLayout_Dialog() {
        setUpTabListMediator(TabListMediatorType.TAB_GRID_DIALOG, TabListMode.GRID);
        createTabGroup(Collections.singletonList(mTab1), TAB_GROUP_ID);

        // Mock that we have a stored title stored with reference to root ID of tab1.
        mTabModel.setTabGroupTitle(mTab1.getTabGroupId(), CUSTOMIZED_DIALOG_TITLE1);
        assertThat(
                mTabModel.getTabGroupTitle(mTab1.getTabGroupId()),
                equalTo(CUSTOMIZED_DIALOG_TITLE1));

        // Mock that tab1 and tab2 are in the same group and group root id is TAB1_ID.
        List<Tab> tabs = List.of(mTab1, mTab2);
        createTabGroup(tabs, TAB_GROUP_ID);

        // Even if we have a stored title, we only show it in tab switcher.
        assertThat(
                mMediator.getLatestTitleForTabOrGroup(mTab1, null, /* useDefault= */ true),
                equalTo(TAB1_TITLE));
    }

    @Test
    public void getLatestTitle_SingleTabGroupSupported_GroupedLayout() {
        createTabGroup(Collections.singletonList(mTab1), TAB_GROUP_ID);
        // Mock that we have a stored title stored with reference to root ID of tab1.
        mTabModel.setTabGroupTitle(mTab1.getTabGroupId(), CUSTOMIZED_DIALOG_TITLE1);
        assertThat(
                mTabModel.getTabGroupTitle(mTab1.getTabGroupId()),
                equalTo(CUSTOMIZED_DIALOG_TITLE1));

        // Mock that tab1 is a single tab.
        List<Tab> tabs = List.of(mTab1);
        createTabGroup(tabs, TAB_GROUP_ID);

        // We never show stored title for single tab.
        assertThat(
                mMediator.getLatestTitleForTabOrGroup(mTab1, null, /* useDefault= */ true),
                equalTo(CUSTOMIZED_DIALOG_TITLE1));
    }

    @Test
    public void getLatestTitle_SingleTabGroupNotSupported_GroupedLayout() {
        createTabGroup(Collections.singletonList(mTab1), TAB_GROUP_ID);
        // Mock that we have a stored title stored with reference to root ID of tab1.
        mTabModel.setTabGroupTitle(mTab1.getTabGroupId(), CUSTOMIZED_DIALOG_TITLE1);
        assertThat(
                mTabModel.getTabGroupTitle(mTab1.getTabGroupId()),
                equalTo(CUSTOMIZED_DIALOG_TITLE1));

        // Mock that tab1 is a single tab.
        List<Tab> tabs = List.of(mTab1);
        createTabGroup(tabs, null);
        when(mTabModel.isTabInTabGroup(mTab1)).thenReturn(false);

        // We never show stored title for single tab.
        assertThat(
                mMediator.getLatestTitleForTabOrGroup(mTab1, null, /* useDefault= */ true),
                equalTo(TAB1_TITLE));
    }

    @Test
    public void getLatestTitle_Stored_GroupedLayout() {
        createTabGroup(Collections.singletonList(mTab1), TAB_GROUP_ID);
        // Mock that we have a stored title stored with reference to root ID of tab1.
        mTabModel.setTabGroupTitle(mTab1.getTabGroupId(), CUSTOMIZED_DIALOG_TITLE1);
        assertThat(
                mTabModel.getTabGroupTitle(mTab1.getTabGroupId()),
                equalTo(CUSTOMIZED_DIALOG_TITLE1));

        // Mock that tab1 and tab2 are in the same group and group root id is TAB1_ID.
        List<Tab> tabs = List.of(mTab1, mTab2);
        createTabGroup(tabs, TAB_GROUP_ID);

        assertThat(
                mMediator.getLatestTitleForTabOrGroup(mTab1, null, /* useDefault= */ true),
                equalTo(CUSTOMIZED_DIALOG_TITLE1));
    }

    @Test
    public void getLatestTitle_Default_GroupedLayout() {
        // Mock that tab1 and tab2 are in the same group and group root id is TAB1_ID.
        List<Tab> tabs = List.of(mTab1, mTab2);
        createTabGroup(tabs, TAB_GROUP_ID);

        assertThat(
                mMediator.getLatestTitleForTabOrGroup(mTab1, null, /* useDefault= */ true),
                equalTo("2 tabs"));
    }

    @Test
    public void getLatestTitle_NoDefault_GroupedLayout() {
        // Mock that tab1 and tab2 are in the same group and group root id is TAB1_ID.
        List<Tab> tabs = List.of(mTab1, mTab2);
        createTabGroup(tabs, TAB_GROUP_ID);

        assertThat(
                mMediator.getLatestTitleForTabOrGroup(mTab1, null, /* useDefault= */ false),
                equalTo(""));
    }

    @Test
    public void updateTabGroupTitle_GroupedLayout() {
        setUpTabGroupCardDescriptionString();
        String targetString = "Expand Cool Tabs tab group with 2 tabs, color Grey.";
        assertThat(mModelList.get(POSITION1).model.get(TabProperties.TITLE), equalTo(TAB1_TITLE));

        // Mock that tab1 and newTab are in the same group and group root id is TAB1_ID.
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, newTab);
        createTabGroup(tabs, TAB_GROUP_ID);

        mTabModel.setTabGroupTitle(TAB_GROUP_ID, CUSTOMIZED_DIALOG_TITLE1);
        mMediator.updateTabGroupTitle(mTab1.getTabGroupId());

        assertThat(
                mModelList.get(POSITION1).model.get(TabProperties.TITLE),
                equalTo(CUSTOMIZED_DIALOG_TITLE1));
        assertThat(
                mModelList
                        .get(POSITION1)
                        .model
                        .get(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext),
                equalTo(targetString));
    }

    @Test
    public void updateTabGroupTitle_SingleTab_GroupedLayout() {
        setUpTabGroupCardDescriptionString();
        String targetString = "Expand Cool Tabs tab group with 1 tab, color Grey.";
        assertThat(mModelList.get(POSITION1).model.get(TabProperties.TITLE), equalTo(TAB1_TITLE));

        createTabGroup(List.of(mTab1), TAB_GROUP_ID);

        mTabModel.setTabGroupTitle(TAB_GROUP_ID, CUSTOMIZED_DIALOG_TITLE1);
        mMediator.updateTabGroupTitle(mTab1.getTabGroupId());

        assertThat(
                mModelList.get(POSITION1).model.get(TabProperties.TITLE),
                equalTo(CUSTOMIZED_DIALOG_TITLE1));
        assertThat(
                mModelList
                        .get(POSITION1)
                        .model
                        .get(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext),
                equalTo(targetString));
    }

    @Test
    public void addSpecialItem() {
        mMediator.resetWithListOfTabs(null, null, false);

        when(mPropertyModel.get(CARD_TYPE)).thenReturn(MESSAGE);
        mMediator.addSpecialItemToModel(0, UiType.PRICE_MESSAGE, mPropertyModel);

        assertFalse(mModelList.isEmpty());
        assertEquals(UiType.PRICE_MESSAGE, mModelList.get(0).type);
    }

    @Test
    public void addSpecialItem_notPersistOnReset() {
        mMediator.resetWithListOfTabs(null, null, false);

        when(mPropertyModel.get(CARD_TYPE)).thenReturn(MESSAGE);
        mMediator.addSpecialItemToModel(0, UiType.PRICE_MESSAGE, mPropertyModel);
        assertEquals(UiType.PRICE_MESSAGE, mModelList.get(0).type);

        List<Tab> tabs = List.of(mTab1, mTab2);
        mMediator.resetWithListOfTabs(tabs, null, /* quickMode= */ false);
        assertThat(mModelList.size(), equalTo(2));
        assertNotEquals(UiType.PRICE_MESSAGE, mModelList.get(0).type);
        assertNotEquals(UiType.PRICE_MESSAGE, mModelList.get(1).type);

        mMediator.addSpecialItemToModel(1, UiType.PRICE_MESSAGE, mPropertyModel);
        assertThat(mModelList.size(), equalTo(3));
        assertEquals(UiType.PRICE_MESSAGE, mModelList.get(1).type);
    }

    @Test
    public void addSpecialItem_withoutTabListModelProperties() {
        if (!BuildConfig.ENABLE_ASSERTS) return;

        mMediator.resetWithListOfTabs(null, null, false);

        try {
            mMediator.addSpecialItemToModel(0, UiType.PRICE_MESSAGE, new PropertyModel());
        } catch (AssertionError e) {
            return;
        }
        fail("PropertyModel#validateKey() assert should have failed.");
    }

    @Test
    public void removeSpecialItem_Message() {
        mMediator.resetWithListOfTabs(null, null, false);

        @MessageType int expectedMessageType = IPH;
        @MessageType int wrongMessageType = PRICE_MESSAGE;
        when(mPropertyModel.get(CARD_TYPE)).thenReturn(MESSAGE);
        when(mPropertyModel.get(MESSAGE_TYPE)).thenReturn(expectedMessageType);
        when(mPropertyModel.containsKeyEqualTo(MESSAGE_TYPE, IPH)).thenReturn(true);
        mMediator.addSpecialItemToModel(0, UiType.IPH_MESSAGE, mPropertyModel);
        assertEquals(1, mModelList.size());

        mMediator.removeSpecialItemFromModelList(UiType.IPH_MESSAGE, wrongMessageType);
        assertEquals(1, mModelList.size());

        mMediator.removeSpecialItemFromModelList(UiType.IPH_MESSAGE, expectedMessageType);
        assertEquals(0, mModelList.size());
    }

    @Test
    public void removeSpecialItem_Message_PriceMessage() {
        mMediator.resetWithListOfTabs(null, null, false);

        @MessageType int expectedMessageType = PRICE_MESSAGE;
        @MessageType int wrongMessageType = IPH;
        when(mPropertyModel.get(CARD_TYPE)).thenReturn(MESSAGE);
        when(mPropertyModel.get(MESSAGE_TYPE)).thenReturn(expectedMessageType);
        when(mPropertyModel.containsKeyEqualTo(MESSAGE_TYPE, PRICE_MESSAGE)).thenReturn(true);
        mMediator.addSpecialItemToModel(0, UiType.PRICE_MESSAGE, mPropertyModel);
        assertEquals(1, mModelList.size());

        mMediator.removeSpecialItemFromModelList(UiType.IPH_MESSAGE, wrongMessageType);
        assertEquals(1, mModelList.size());

        mMediator.removeSpecialItemFromModelList(UiType.PRICE_MESSAGE, expectedMessageType);
        assertEquals(0, mModelList.size());
    }

    @Test
    public void removeSpecialItem_Message_CustomMessage() {
        mMediator.resetWithListOfTabs(null, null, false);

        @MessageType int expectedMessageType = ARCHIVED_TABS_MESSAGE;
        @MessageType int wrongMessageType = IPH;
        when(mPropertyModel.get(CARD_TYPE)).thenReturn(MESSAGE);
        when(mPropertyModel.get(MESSAGE_TYPE)).thenReturn(expectedMessageType);
        when(mPropertyModel.containsKeyEqualTo(MESSAGE_TYPE, ARCHIVED_TABS_MESSAGE))
                .thenReturn(true);
        mMediator.addSpecialItemToModel(0, UiType.ARCHIVED_TABS_MESSAGE, mPropertyModel);
        assertEquals(1, mModelList.size());

        mMediator.removeSpecialItemFromModelList(UiType.IPH_MESSAGE, wrongMessageType);
        assertEquals(1, mModelList.size());

        mMediator.removeSpecialItemFromModelList(UiType.ARCHIVED_TABS_MESSAGE, expectedMessageType);
        assertEquals(0, mModelList.size());
    }

    @Test
    public void urlUpdated_forSingleTab_GroupedLayout() {
        when(mTab1.getUrl()).thenReturn(new GURL(NEW_URL));

        PropertyModel model1 = mModelList.get(POSITION1).model;
        var oldThumbnailFetcher = model1.get(TabProperties.THUMBNAIL_FETCHER);
        // Set to null to see if an update happens.
        model1.set(TabProperties.FAVICON_FETCHER, null);
        mTabObserverCaptor.getValue().onUrlUpdated(mTab1);

        assertEquals(TAB1_TITLE, model1.get(TabProperties.TITLE));
        assertNotEquals(oldThumbnailFetcher, model1.get(TabProperties.THUMBNAIL_FETCHER));
        assertNotNull(model1.get(TabProperties.FAVICON_FETCHER));
    }

    @Test
    public void urlUpdated_forSingleTab_EmptyTitleInitialNavigation_GroupedLayout() {
        when(mTab1.getTitle()).thenReturn("");
        when(mTab1.getWebContents()).thenReturn(mWebContents);
        when(mWebContents.getNavigationController()).thenReturn(mNavigationController);
        when(mNavigationController.isInitialNavigation()).thenReturn(true);
        mMediator.resetWithListOfTabs(List.of(mTab1, mTab2), null, false);

        PropertyModel model1 = mModelList.get(POSITION1).model;
        assertEquals("", model1.get(TabProperties.TITLE));
        var oldActionButtonResolver =
                model1.get(TabProperties.ACTION_BUTTON_DESCRIPTION_TEXT_RESOLVER);
        assertEquals(
                mContext.getString(R.string.accessibility_tabstrip_btn_close_tab, ""),
                oldActionButtonResolver.resolve(mContext));

        when(mNavigationController.isInitialNavigation()).thenReturn(false);
        when(mTab1.getUrl()).thenReturn(new GURL(NEW_URL));
        mTabObserverCaptor.getValue().onUrlUpdated(mTab1);

        assertEquals(NEW_URL, model1.get(TabProperties.TITLE));
        assertNotEquals(
                oldActionButtonResolver,
                model1.get(TabProperties.ACTION_BUTTON_DESCRIPTION_TEXT_RESOLVER));
        assertEquals(
                mContext.getString(R.string.accessibility_tabstrip_btn_close_tab, NEW_URL),
                model1.get(TabProperties.ACTION_BUTTON_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext));
    }

    @Test
    public void urlUpdated_forGroup_GroupedLayout() {
        List<Tab> tabs = List.of(mTab1, mTab2);
        createTabGroup(tabs, TAB_GROUP_ID);

        mTabGroupObserverCaptor.getValue().didMergeTabToGroup(mTab2, /* isDestinationTab= */ false);

        when(mTab1.getUrl()).thenReturn(new GURL(NEW_URL));
        var oldFetcher = mModelList.get(POSITION1).model.get(TabProperties.THUMBNAIL_FETCHER);
        mTabObserverCaptor.getValue().onUrlUpdated(mTab1);

        var newFetcher = mModelList.get(POSITION1).model.get(TabProperties.THUMBNAIL_FETCHER);
        assertNotEquals(oldFetcher, newFetcher);

        when(mTab2.getUrl()).thenReturn(new GURL(NEW_URL));
        mTabObserverCaptor.getValue().onUrlUpdated(mTab2);

        var newestFetcher = mModelList.get(POSITION1).model.get(TabProperties.THUMBNAIL_FETCHER);
        assertNotEquals(newFetcher, newestFetcher);
    }

    @Test
    public void urlUpdated_forGroup_FlatLayout() {
        List<Tab> tabs = List.of(mTab1, mTab2);
        createTabGroup(tabs, TAB_GROUP_ID);

        setUpTabListMediator(TabListMediatorType.TAB_GRID_DIALOG, TabListMode.GRID);
        verify(mTab2, times(1)).addObserver(mTabObserverCaptor.getValue());

        mTabGroupObserverCaptor.getValue().didMergeTabToGroup(mTab2, /* isDestinationTab= */ false);
        verify(mTab2, times(2)).addObserver(mTabObserverCaptor.getValue());

        var oldFetcher = mModelList.get(POSITION1).model.get(TabProperties.THUMBNAIL_FETCHER);

        when(mTab1.getUrl()).thenReturn(new GURL(NEW_URL));
        mTabObserverCaptor.getValue().onUrlUpdated(mTab1);

        var newFetcher = mModelList.get(POSITION1).model.get(TabProperties.THUMBNAIL_FETCHER);
        assertNotEquals(oldFetcher, newFetcher);

        oldFetcher = mModelList.get(POSITION2).model.get(TabProperties.THUMBNAIL_FETCHER);

        when(mTab2.getUrl()).thenReturn(new GURL(NEW_URL));
        mTabObserverCaptor.getValue().onUrlUpdated(mTab2);

        newFetcher = mModelList.get(POSITION2).model.get(TabProperties.THUMBNAIL_FETCHER);
        assertNotEquals(oldFetcher, newFetcher);
    }

    @Test
    public void testOnInitializeAccessibilityNodeInfo() {
        // Setup related mocks and initialize needed components.
        when(mItemView1.getParent()).thenReturn(mRecyclerView);
        when(mRecyclerView.getChildAdapterPosition(mItemView1)).thenReturn(0);
        AccessibilityAction action1 = new AccessibilityAction(R.id.move_tab_left, "left");
        AccessibilityAction action2 = new AccessibilityAction(R.id.move_tab_right, "right");
        AccessibilityAction action3 = new AccessibilityAction(R.id.move_tab_up, "up");
        when(mTabGridAccessibilityHelper.getPotentialActionsForView(mItemView1))
                .thenReturn(List.of(action1, action2, action3));
        when(mTabGridAccessibilityHelper.getPositionsOfReorderAction(eq(mItemView1), anyInt()))
                .thenReturn(new Pair<>(0, 1));
        InOrder accessibilityNodeInfoInOrder = Mockito.inOrder(mAccessibilityNodeInfo);
        assertNull(mMediator.getAccessibilityDelegateForTesting());
        mMediator.setupAccessibilityDelegate(mTabGridAccessibilityHelper);
        View.AccessibilityDelegate delegate = mMediator.getAccessibilityDelegateForTesting();
        assertNotNull(delegate);

        delegate.onInitializeAccessibilityNodeInfo(mItemView1, mAccessibilityNodeInfo);

        accessibilityNodeInfoInOrder.verify(mAccessibilityNodeInfo).addAction(eq(action1));
        accessibilityNodeInfoInOrder.verify(mAccessibilityNodeInfo).addAction(eq(action2));
        accessibilityNodeInfoInOrder.verify(mAccessibilityNodeInfo).addAction(eq(action3));
    }

    @Test
    public void testAccessibilitySelectedState_tracksCurrentTab() {
        when(mItemView1.getParent()).thenReturn(mRecyclerView);
        when(mRecyclerView.getChildAdapterPosition(mItemView1)).thenReturn(0);
        PropertyModel model = mModelList.get(0).model;
        model.set(TabProperties.TAB_ACTION_STATE, TabActionState.CLOSABLE);
        model.set(TabProperties.IS_SELECTED, true);
        mMediator.setupAccessibilityDelegate(mTabGridAccessibilityHelper);
        View.AccessibilityDelegate delegate = mMediator.getAccessibilityDelegateForTesting();
        assertNotNull(delegate);

        delegate.onInitializeAccessibilityNodeInfo(mItemView1, mAccessibilityNodeInfo);
        verify(mAccessibilityNodeInfo).setSelected(true);

        model.set(TabProperties.IS_SELECTED, false);
        delegate.onInitializeAccessibilityNodeInfo(mItemView1, mAccessibilityNodeInfo);
        verify(mAccessibilityNodeInfo).setSelected(false);
        verify(mItemView1, never()).setSelected(anyBoolean());
    }

    @Test
    public void testAccessibilitySelectedState_doesNotReplaceEditorCheckedState() {
        when(mItemView1.getParent()).thenReturn(mRecyclerView);
        when(mRecyclerView.getChildAdapterPosition(mItemView1)).thenReturn(0);
        PropertyModel model = mModelList.get(0).model;
        model.set(TabProperties.TAB_ACTION_STATE, TabActionState.SELECTABLE);
        model.set(TabProperties.IS_SELECTED, true);
        mMediator.setupAccessibilityDelegate(mTabGridAccessibilityHelper);
        View.AccessibilityDelegate delegate = mMediator.getAccessibilityDelegateForTesting();
        assertNotNull(delegate);

        delegate.onInitializeAccessibilityNodeInfo(mItemView1, mAccessibilityNodeInfo);

        verify(mAccessibilityNodeInfo, never()).setSelected(anyBoolean());
    }

    @Test
    public void testAccessibilitySelectedState_preservesVerticalMultiSelection() {
        mMediator.destroy();
        mMediator = new MediatorBuilder().setComponentId(TabComponentId.VERTICAL_TABS).build();
        when(mItemView1.getParent()).thenReturn(mRecyclerView);
        when(mRecyclerView.getChildAdapterPosition(mItemView1)).thenReturn(0);
        PropertyModel model = mModelList.get(0).model;
        model.set(TabProperties.TAB_ACTION_STATE, TabActionState.CLOSABLE);
        model.set(TabProperties.IS_SELECTED, false);
        model.set(TabProperties.IS_MULTI_SELECTED, true);
        mMediator.setupAccessibilityDelegate(mTabGridAccessibilityHelper);
        View.AccessibilityDelegate delegate = mMediator.getAccessibilityDelegateForTesting();
        assertNotNull(delegate);

        delegate.onInitializeAccessibilityNodeInfo(mItemView1, mAccessibilityNodeInfo);

        verify(mAccessibilityNodeInfo, never()).setSelected(anyBoolean());
    }

    @Test
    public void testAccessibilitySelectedState_tracksCurrentGroup() {
        when(mItemView1.getParent()).thenReturn(mRecyclerView);
        when(mRecyclerView.getChildAdapterPosition(mItemView1)).thenReturn(0);
        PropertyModel model = mModelList.get(0).model;
        model.set(CARD_TYPE, TAB_GROUP);
        model.set(TabProperties.TAB_ACTION_STATE, TabActionState.CLOSABLE);
        model.set(TabProperties.IS_SELECTED, true);
        mMediator.setupAccessibilityDelegate(mTabGridAccessibilityHelper);
        View.AccessibilityDelegate delegate = mMediator.getAccessibilityDelegateForTesting();
        assertNotNull(delegate);

        delegate.onInitializeAccessibilityNodeInfo(mItemView1, mAccessibilityNodeInfo);
        verify(mAccessibilityNodeInfo).setSelected(true);

        model.set(TabProperties.IS_SELECTED, false);
        delegate.onInitializeAccessibilityNodeInfo(mItemView1, mAccessibilityNodeInfo);
        verify(mAccessibilityNodeInfo).setSelected(false);
    }

    @Test
    public void testAccessibilitySelectedState_tracksCurrentTabInTabGridDialogs() {
        for (@TabComponentId
        int componentId :
                new int[] {
                    TabComponentId.TAB_GRID_DIALOG_IN_SWITCHER,
                    TabComponentId.TAB_GRID_DIALOG_FROM_STRIP,
                }) {
            mMediator.destroy();
            mMediator = new MediatorBuilder().setComponentId(componentId).build();
            clearInvocations(mAccessibilityNodeInfo);
            when(mItemView1.getParent()).thenReturn(mRecyclerView);
            when(mRecyclerView.getChildAdapterPosition(mItemView1)).thenReturn(0);
            PropertyModel model = mModelList.get(0).model;
            model.set(TabProperties.TAB_ACTION_STATE, TabActionState.CLOSABLE);
            model.set(TabProperties.IS_SELECTED, true);
            mMediator.setupAccessibilityDelegate(mTabGridAccessibilityHelper);
            View.AccessibilityDelegate delegate = mMediator.getAccessibilityDelegateForTesting();
            assertNotNull(delegate);

            delegate.onInitializeAccessibilityNodeInfo(mItemView1, mAccessibilityNodeInfo);
            verify(mAccessibilityNodeInfo).setSelected(true);

            model.set(TabProperties.IS_SELECTED, false);
            delegate.onInitializeAccessibilityNodeInfo(mItemView1, mAccessibilityNodeInfo);
            verify(mAccessibilityNodeInfo).setSelected(false);
        }
    }

    @Test
    public void testPerformAccessibilityAction() {
        assertThat(mModelList.get(0).model.get(TabProperties.TAB_ID), equalTo(TAB1_ID));
        assertThat(mModelList.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB2_ID));

        // Setup related mocks and initialize needed components.
        int action = R.id.move_tab_left;
        // Mock that the action indicates that tab2 will move left and thus tab2 and tab1 should
        // switch positions.
        when(mTabGridAccessibilityHelper.getPositionsOfReorderAction(mItemView1, action))
                .thenReturn(new Pair<>(1, 0));
        when(mTabGridAccessibilityHelper.isReorderAction(action)).thenReturn(true);
        assertNull(mMediator.getAccessibilityDelegateForTesting());
        mMediator.setupAccessibilityDelegate(mTabGridAccessibilityHelper);
        View.AccessibilityDelegate delegate = mMediator.getAccessibilityDelegateForTesting();
        assertNotNull(delegate);

        delegate.performAccessibilityAction(mItemView1, action, mBundle);

        assertThat(mModelList.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB1_ID));
        assertThat(mModelList.get(0).model.get(TabProperties.TAB_ID), equalTo(TAB2_ID));
    }

    @Test
    public void testPerformAccessibilityAction_defaultAccessibilityAction() {
        assertThat(mModelList.get(0).model.get(TabProperties.TAB_ID), equalTo(TAB1_ID));
        assertThat(mModelList.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB2_ID));

        // Setup related mocks and initialize needed components.
        int action = ACTION_CLICK;
        // Mock that the action indicates that tab2 will move to position 2 which is invalid.
        when(mTabGridAccessibilityHelper.isReorderAction(action)).thenReturn(false);
        assertNull(mMediator.getAccessibilityDelegateForTesting());
        mMediator.setupAccessibilityDelegate(mTabGridAccessibilityHelper);
        View.AccessibilityDelegate delegate = mMediator.getAccessibilityDelegateForTesting();
        assertNotNull(delegate);

        delegate.performAccessibilityAction(mItemView1, action, mBundle);
        verify(mTabGridAccessibilityHelper, never())
                .getPositionsOfReorderAction(mItemView1, action);
    }

    @Test
    public void testPerformAccessibilityAction_InvalidIndex() {
        assertThat(mModelList.get(0).model.get(TabProperties.TAB_ID), equalTo(TAB1_ID));
        assertThat(mModelList.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB2_ID));

        // Setup related mocks and initialize needed components.
        int action = R.id.move_tab_left;
        // Mock that the action indicates that tab2 will move to position 2 which is invalid.
        when(mTabGridAccessibilityHelper.getPositionsOfReorderAction(mItemView1, action))
                .thenReturn(new Pair<>(1, 2));
        assertNull(mMediator.getAccessibilityDelegateForTesting());
        mMediator.setupAccessibilityDelegate(mTabGridAccessibilityHelper);
        View.AccessibilityDelegate delegate = mMediator.getAccessibilityDelegateForTesting();
        assertNotNull(delegate);

        delegate.performAccessibilityAction(mItemView1, action, mBundle);

        assertThat(mModelList.get(0).model.get(TabProperties.TAB_ID), equalTo(TAB1_ID));
        assertThat(mModelList.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB2_ID));
    }

    @Test
    public void testInitializeAccessibilityNodeInfo_ContextMenuActions() {
        when(mItemView1.getContext()).thenReturn(mContext);
        mMediator.setupAccessibilityDelegate(mTabGridAccessibilityHelper);
        View.AccessibilityDelegate delegate = mMediator.getAccessibilityDelegateForTesting();
        assertNotNull(delegate);

        delegate.onInitializeAccessibilityNodeInfo(mItemView1, mAccessibilityNodeInfo);

        verify(mAccessibilityNodeInfo).addAction(eq(AccessibilityAction.ACTION_LONG_CLICK));
    }

    @Test
    public void
            testInitializeAccessibilityNodeInfo_TabGroupHeader_ExpandCollapseAndContextMenuActions() {
        mTabListConfig = new TabListConfig.Builder(TabListLayoutType.NESTED).build();
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);

        when(mItemView1.getContext()).thenReturn(mContext);
        when(mItemView1.getParent()).thenReturn(mRecyclerView);
        when(mRecyclerView.getChildAdapterPosition(mItemView1)).thenReturn(0);

        // Make item 0 a collapsed tab group header.
        PropertyModel model0 = mModelList.get(0).model;
        model0.set(TabProperties.TAB_GROUP_HEADER_ID, TAB_GROUP_ID);
        model0.set(TabProperties.TITLE, "Shopping");
        model0.set(TabProperties.IS_COLLAPSED, true);

        mMediator.setupAccessibilityDelegate(mTabGridAccessibilityHelper);
        View.AccessibilityDelegate delegate = mMediator.getAccessibilityDelegateForTesting();
        assertNotNull(delegate);

        delegate.onInitializeAccessibilityNodeInfo(mItemView1, mAccessibilityNodeInfo);
        verify(mAccessibilityNodeInfo).addAction(eq(AccessibilityAction.ACTION_EXPAND));
        verify(mAccessibilityNodeInfo).addAction(eq(AccessibilityAction.ACTION_LONG_CLICK));
        if (Build.VERSION.SDK_INT >= 36) {
            verify(mAccessibilityNodeInfo)
                    .setExpandedState(eq(AccessibilityNodeInfo.EXPANDED_STATE_COLLAPSED));
        } else {
            assertEquals(
                    AccessibilityNodeInfoCompat.EXPANDED_STATE_COLLAPSED,
                    AccessibilityNodeInfoCompat.wrap(mAccessibilityNodeInfo).getExpandedState());
        }

        ArgumentCaptor<AccessibilityAction> actionCaptor =
                ArgumentCaptor.forClass(AccessibilityAction.class);
        verify(mAccessibilityNodeInfo, atLeastOnce()).addAction(actionCaptor.capture());
        boolean hasCustomContextMenuAction =
                actionCaptor.getAllValues().stream()
                        .anyMatch(
                                a ->
                                        a.getId() == R.id.tab_context_menu
                                                && "Shopping tab group options"
                                                        .equals(a.getLabel()));
        assertTrue(hasCustomContextMenuAction);

        // Toggle to expanded.
        model0.set(TabProperties.IS_COLLAPSED, false);
        AccessibilityNodeInfo nodeInfo2 = Mockito.mock(AccessibilityNodeInfo.class);
        when(nodeInfo2.getExtras()).thenReturn(new Bundle());
        delegate.onInitializeAccessibilityNodeInfo(mItemView1, nodeInfo2);
        verify(nodeInfo2).addAction(eq(AccessibilityAction.ACTION_COLLAPSE));
        if (Build.VERSION.SDK_INT >= 36) {
            verify(nodeInfo2).setExpandedState(eq(AccessibilityNodeInfo.EXPANDED_STATE_FULL));
        } else {
            assertEquals(
                    AccessibilityNodeInfoCompat.EXPANDED_STATE_FULL,
                    AccessibilityNodeInfoCompat.wrap(nodeInfo2).getExpandedState());
        }
    }

    @Test
    public void testInitializeAccessibilityNodeInfo_GtsGroupCard_DoesNotAddExpandCollapseActions() {
        when(mItemView1.getContext()).thenReturn(mContext);
        when(mItemView1.getParent()).thenReturn(mRecyclerView);
        when(mRecyclerView.getChildAdapterPosition(mItemView1)).thenReturn(0);

        // GTS default mediator is GROUPED.
        PropertyModel model0 = mModelList.get(0).model;
        model0.set(TabProperties.TAB_GROUP_HEADER_ID, TAB_GROUP_ID);
        model0.set(TabProperties.IS_COLLAPSED, true);

        mMediator.setupAccessibilityDelegate(mTabGridAccessibilityHelper);
        View.AccessibilityDelegate delegate = mMediator.getAccessibilityDelegateForTesting();
        assertNotNull(delegate);

        delegate.onInitializeAccessibilityNodeInfo(mItemView1, mAccessibilityNodeInfo);
        verify(mAccessibilityNodeInfo, never()).addAction(eq(AccessibilityAction.ACTION_EXPAND));
        verify(mAccessibilityNodeInfo, never()).addAction(eq(AccessibilityAction.ACTION_COLLAPSE));
        if (Build.VERSION.SDK_INT >= 36) {
            verify(mAccessibilityNodeInfo, never()).setExpandedState(anyInt());
        } else {
            assertEquals(
                    AccessibilityNodeInfoCompat.EXPANDED_STATE_UNDEFINED,
                    AccessibilityNodeInfoCompat.wrap(mAccessibilityNodeInfo).getExpandedState());
        }

        assertFalse(
                delegate.performAccessibilityAction(
                        mItemView1, AccessibilityAction.ACTION_EXPAND.getId(), mBundle));
        assertFalse(
                delegate.performAccessibilityAction(
                        mItemView1, AccessibilityAction.ACTION_COLLAPSE.getId(), mBundle));
    }

    @Test
    public void testPerformAccessibilityAction_ExpandCollapse() {
        mTabListConfig = new TabListConfig.Builder(TabListLayoutType.NESTED).build();
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);

        when(mItemView1.getParent()).thenReturn(mRecyclerView);
        when(mRecyclerView.getChildAdapterPosition(mItemView1)).thenReturn(0);
        PropertyModel model0 = mModelList.get(0).model;
        model0.set(TabProperties.TAB_GROUP_HEADER_ID, TAB_GROUP_ID);

        mMediator.setupAccessibilityDelegate(mTabGridAccessibilityHelper);
        View.AccessibilityDelegate delegate = mMediator.getAccessibilityDelegateForTesting();
        assertNotNull(delegate);

        assertTrue(
                delegate.performAccessibilityAction(
                        mItemView1, AccessibilityAction.ACTION_EXPAND.getId(), mBundle));
        verify(mItemView1).performClick();

        assertTrue(
                delegate.performAccessibilityAction(
                        mItemView1, AccessibilityAction.ACTION_COLLAPSE.getId(), mBundle));
        verify(mItemView1, times(2)).performClick();
    }

    @Test
    public void testPerformAccessibilityAction_ContextMenu() {
        when(mItemView1.getParent()).thenReturn(mRecyclerView);
        when(mRecyclerView.getChildAdapterPosition(mItemView1)).thenReturn(0);

        OnLongPressTabItemEventListener listener =
                Mockito.mock(OnLongPressTabItemEventListener.class);
        mMediator.setOnLongPressTabItemEventListener(listener);
        mMediator.setupAccessibilityDelegate(mTabGridAccessibilityHelper);
        View.AccessibilityDelegate delegate = mMediator.getAccessibilityDelegateForTesting();
        assertNotNull(delegate);

        assertTrue(delegate.performAccessibilityAction(mItemView1, R.id.tab_context_menu, mBundle));
        verify(listener).onLongPressEvent(eq(TAB1_ID), eq(mItemView1));

        assertTrue(
                delegate.performAccessibilityAction(
                        mItemView1, AccessibilityAction.ACTION_LONG_CLICK.getId(), mBundle));
        verify(listener, times(2)).onLongPressEvent(eq(TAB1_ID), eq(mItemView1));

        assertTrue(
                delegate.performAccessibilityAction(
                        mItemView1, AccessibilityAction.ACTION_CONTEXT_CLICK.getId(), mBundle));
        verify(listener, times(3)).onLongPressEvent(eq(TAB1_ID), eq(mItemView1));
    }

    @Test
    public void testTabObserverRemovedFromClosedTab() {
        initAndAssertAllProperties();

        assertThat(mModelList.size(), equalTo(2));
        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(mTab2);
        verify(mTab2).removeObserver(mTabObserverCaptor.getValue());
        assertThat(mModelList.size(), equalTo(1));
        assertThat(mModelList.get(0).model.get(TabProperties.TAB_ID), equalTo(TAB1_ID));
    }

    @Test
    public void testTabObserverReattachToUndoClosedTab() {
        initAndAssertAllProperties();
        // Called twice in test set up due to reset with list & adding tab to model.
        verify(mTab2, times(2)).addObserver(mTabObserverCaptor.getValue());

        assertThat(mModelList.size(), equalTo(2));
        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(mTab2);
        assertThat(mModelList.size(), equalTo(1));
        verify(mTab2).removeObserver(any());

        mTabModelObserverCaptor.getValue().tabClosureUndone(mTab2);
        assertThat(mModelList.size(), equalTo(2));
        // Verify the count increased when we added the tab to the model.
        verify(mTab2, times(3)).addObserver(mTabObserverCaptor.getValue());
    }

    @Test
    public void testUnchangeCheckIgnoreNonTabs() {
        initAndAssertAllProperties();
        List<Tab> tabs = new ArrayList<>();
        for (int i = 0; i < mTabModel.getCount(); i++) {
            tabs.add(mTabModel.getTabAt(i));
        }

        mMediator.resetWithListOfTabs(tabs, /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        assertThat(mModelList.size(), equalTo(tabs.size()));

        // Create a PropertyModel that is not a tab and add it to the existing TabListModel.
        PropertyModel propertyModel = mPropertyModel;
        when(propertyModel.get(CARD_TYPE)).thenReturn(MESSAGE);
        mMediator.addSpecialItemToModel(mModelList.size(), UiType.IPH_MESSAGE, propertyModel);
        assertThat(mModelList.size(), equalTo(tabs.size() + 1));

        // TabListModel unchange check should ignore the non-Tab item.
        mMediator.resetWithListOfTabs(tabs, /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        assertThat(mModelList.size(), equalTo(tabs.size() + 1));
    }

    // TODO(crbug.com/40168614): the assertThat in fetch callback is never reached.
    @Test
    public void testPriceTrackingProperty() {
        setPriceTrackingEnabledForTesting(true);
        for (boolean signedInAndSyncEnabled : new boolean[] {false, true}) {
            for (boolean priceTrackingEnabled : new boolean[] {false, true}) {
                for (boolean incognito : new boolean[] {false, true}) {
                    TabListMediator mediatorSpy = spy(mMediator);
                    doReturn(false).when(mediatorSpy).isTabInTabGroup(any());
                    PriceTrackingFeatures.setIsSignedInAndSyncEnabledForTesting(
                            signedInAndSyncEnabled);
                    mPricePrefs.setBoolean(
                            Pref.PRICE_TRACKING_TRACK_PRICES_ON_TABS, priceTrackingEnabled);
                    Map<GURL, Any> responses = new HashMap<>();
                    responses.put(TAB1_URL, ANY_BUYABLE_PRODUCT_INITIAL);
                    responses.put(TAB2_URL, ANY_EMPTY);
                    mockOptimizationGuideResponse(OptimizationGuideDecision.TRUE, responses);
                    PersistedTabDataConfiguration.setUseTestConfig(true);
                    initAndAssertAllProperties(mediatorSpy);
                    List<Tab> tabs = new ArrayList<>();
                    when(mTab1.isIncognito()).thenReturn(incognito);
                    when(mTab2.isIncognito()).thenReturn(incognito);

                    for (int i = 0; i < 2; i++) {
                        long timestamp = System.currentTimeMillis();
                        Tab tab = mTabModel.getTabAt(i);
                        when(tab.getTimestampMillis()).thenReturn(timestamp);
                    }

                    tabs.add(mTabModel.getTabAt(0));
                    tabs.add(mTabModel.getTabAt(1));

                    mediatorSpy.resetWithListOfTabs(tabs, null, /* quickMode= */ false);
                    if (signedInAndSyncEnabled && priceTrackingEnabled && !incognito) {
                        mModelList
                                .get(0)
                                .model
                                .get(TabProperties.SHOPPING_PERSISTED_TAB_DATA_FETCHER)
                                .fetch(
                                        (shoppingPersistedTabData) ->
                                                assertThat(
                                                        shoppingPersistedTabData.getPriceMicros(),
                                                        equalTo(123456789012345L)));
                        mModelList
                                .get(1)
                                .model
                                .get(TabProperties.SHOPPING_PERSISTED_TAB_DATA_FETCHER)
                                .fetch(
                                        (shoppingPersistedTabData) ->
                                                assertThat(
                                                        shoppingPersistedTabData.getPriceMicros(),
                                                        equalTo(
                                                                ShoppingPersistedTabData
                                                                        .NO_PRICE_KNOWN)));
                    } else {
                        assertNull(
                                mModelList
                                        .get(0)
                                        .model
                                        .get(TabProperties.SHOPPING_PERSISTED_TAB_DATA_FETCHER));
                        assertNull(
                                mModelList
                                        .get(1)
                                        .model
                                        .get(TabProperties.SHOPPING_PERSISTED_TAB_DATA_FETCHER));
                    }
                }
            }
        }
        // Set incognito status back to how it was
        when(mTab1.isIncognito()).thenReturn(true);
        when(mTab2.isIncognito()).thenReturn(true);
    }

    @Test
    public void testGetPriceWelcomeMessageInsertionIndex() {
        initWithThreeTabs();

        when(mGridLayoutManager.getSpanCount())
                .thenReturn(TabListCoordinator.GRID_LAYOUT_SPAN_COUNT_COMPACT);
        assertThat(mMediator.getPriceWelcomeMessageInsertionIndex(), equalTo(2));

        when(mGridLayoutManager.getSpanCount())
                .thenReturn(TabListCoordinator.GRID_LAYOUT_SPAN_COUNT_MEDIUM);
        assertThat(mMediator.getPriceWelcomeMessageInsertionIndex(), equalTo(3));
    }

    @Test
    public void testGetPriceWelcomeMessageInsertionIndex_GroupedTab() {
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        Tab tab4 = prepareTab(TAB4_ID, TAB4_TITLE, TAB4_URL);
        createTabGroup(List.of(mTab2, tab3), TAB_GROUP_ID);
        when(mTabModel.index()).thenReturn(2);
        when(mTabModel.getTabAt(2)).thenReturn(tab3);
        when(mTabModel.getTabById(TAB3_ID)).thenReturn(tab3);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2, tab4), /* tabGroupSyncIds= */ null, /* quickMode= */ false);

        when(mGridLayoutManager.getSpanCount())
                .thenReturn(TabListCoordinator.GRID_LAYOUT_SPAN_COUNT_COMPACT);
        assertThat(mMediator.getPriceWelcomeMessageInsertionIndex(), equalTo(2));

        when(mGridLayoutManager.getSpanCount())
                .thenReturn(TabListCoordinator.GRID_LAYOUT_SPAN_COUNT_MEDIUM);
        assertThat(mMediator.getPriceWelcomeMessageInsertionIndex(), equalTo(3));
    }

    @Test
    public void testGetPriceWelcomeMessageInsertionIndex_DataProvider() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        Tab tab4 = prepareTab(TAB4_ID, TAB4_TITLE, TAB4_URL);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2, tab3, tab4),
                /* tabGroupSyncIds= */ null,
                /* quickMode= */ false);
        mDataObserver.onDataReset(
                List.of(
                        createTabItem(TAB1_ID),
                        createTabItem(TAB2_ID),
                        createTabItem(TAB3_ID),
                        createTabItem(TAB4_ID)));
        when(mGridLayoutManager.getSpanCount())
                .thenReturn(TabListCoordinator.GRID_LAYOUT_SPAN_COUNT_COMPACT);
        when(mTabModel.index()).thenReturn(2);
        when(mTabModel.getTabAt(2)).thenReturn(tab3);
        when(mTabListDataProvider.getSelectedTab()).thenReturn(mTab1);

        // The message goes below the provider's highlighted tab, not the current TabModel's.
        assertThat(mMediator.getPriceWelcomeMessageInsertionIndex(), equalTo(2));

        when(mTabModel.index()).thenReturn(POSITION1);
        when(mTabListDataProvider.getSelectedTab()).thenReturn(null);

        // With no highlighted tab, the message goes after the last tab.
        assertThat(mMediator.getPriceWelcomeMessageInsertionIndex(), equalTo(4));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_TAB_UI_REFACTOR)
    public void testGetPriceWelcomeMessageInsertionIndex_GroupedTab_featureDisabled() {
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        Tab tab4 = prepareTab(TAB4_ID, TAB4_TITLE, TAB4_URL);
        createTabGroup(List.of(mTab2, tab3), TAB_GROUP_ID);
        when(mTabModel.index()).thenReturn(2);
        when(mTabModel.getTabAt(2)).thenReturn(tab3);
        when(mTabModel.getTabById(TAB3_ID)).thenReturn(tab3);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2, tab4), /* tabGroupSyncIds= */ null, /* quickMode= */ false);

        when(mGridLayoutManager.getSpanCount())
                .thenReturn(TabListCoordinator.GRID_LAYOUT_SPAN_COUNT_COMPACT);
        assertThat(mMediator.getPriceWelcomeMessageInsertionIndex(), equalTo(2));

        when(mGridLayoutManager.getSpanCount())
                .thenReturn(TabListCoordinator.GRID_LAYOUT_SPAN_COUNT_MEDIUM);
        assertThat(mMediator.getPriceWelcomeMessageInsertionIndex(), equalTo(3));
    }

    @Test
    public void testUpdateLayout_PriceMessage() {
        initAndAssertAllProperties();
        addSpecialItem(1, UiType.PRICE_MESSAGE, PRICE_MESSAGE);
        assertThat(mModelList.lastIndexForMessageItemFromType(PRICE_MESSAGE), equalTo(1));

        doAnswer(
                        invocation -> {
                            int position = invocation.getArgument(0);
                            int itemType = mModelList.get(position).type;
                            if (itemType == UiType.PRICE_MESSAGE) {
                                return mGridLayoutManager.getSpanCount();
                            }
                            return 1;
                        })
                .when(mSpanSizeLookup)
                .getSpanSize(anyInt());
        mMediator.updateLayout();
        assertThat(mModelList.lastIndexForMessageItemFromType(PRICE_MESSAGE), equalTo(1));
        setPriceTrackingEnabledForTesting(true);
        PriceTrackingFeatures.setIsSignedInAndSyncEnabledForTesting(true);
        mPricePrefs.setBoolean(Pref.PRICE_TRACKING_PRICE_WELCOME_MESSAGE_CARD_ENABLED, true);
        mMediator.updateLayout();
        assertThat(mModelList.lastIndexForMessageItemFromType(PRICE_MESSAGE), equalTo(2));
    }

    @Test
    public void testIndexOfNthTabCard() {
        initAndAssertAllProperties();
        addSpecialItem(1, UiType.PRICE_MESSAGE, PRICE_MESSAGE);

        assertThat(mModelList.lastIndexForMessageItemFromType(PRICE_MESSAGE), equalTo(1));
        assertThat(mModelList.indexOfNthTabCard(-1), equalTo(TabModel.INVALID_TAB_INDEX));
        assertThat(mModelList.indexOfNthTabCard(0), equalTo(0));
        assertThat(mModelList.indexOfNthTabCard(1), equalTo(2));
        assertThat(mModelList.indexOfNthTabCard(2), equalTo(3));
    }

    @Test
    public void testGetTabCardCountsBefore() {
        initAndAssertAllProperties();
        addSpecialItem(1, UiType.PRICE_MESSAGE, PRICE_MESSAGE);

        assertThat(mModelList.lastIndexForMessageItemFromType(PRICE_MESSAGE), equalTo(1));
        assertThat(mModelList.getTabCardCountsBefore(-1), equalTo(TabModel.INVALID_TAB_INDEX));
        assertThat(mModelList.getTabCardCountsBefore(0), equalTo(0));
        assertThat(mModelList.getTabCardCountsBefore(1), equalTo(1));
        assertThat(mModelList.getTabCardCountsBefore(2), equalTo(1));
        assertThat(mModelList.getTabCardCountsBefore(3), equalTo(2));
    }

    @Test
    public void testGetTabIndexBefore() {
        initAndAssertAllProperties();
        addSpecialItem(1, UiType.PRICE_MESSAGE, PRICE_MESSAGE);
        assertThat(mModelList.lastIndexForMessageItemFromType(PRICE_MESSAGE), equalTo(1));
        assertThat(mModelList.getTabIndexBefore(2), equalTo(0));
        assertThat(mModelList.getTabIndexBefore(0), equalTo(TabModel.INVALID_TAB_INDEX));
    }

    @Test
    public void testListObserver_OnItemRangeInserted() {
        PriceTrackingFeatures.setIsSignedInAndSyncEnabledForTesting(true);
        setPriceTrackingEnabledForTesting(true);
        mMediator =
                new MediatorBuilder()
                        .setTabListItemOnClickListenerProvider(null)
                        .setUndoBarExplicitTrigger(null)
                        .build();
        mMediator.registerOrientationListener(mGridLayoutManager);
        mMediator.initWithNative(mProfile);
        initAndAssertAllProperties();

        when(mPropertyModel.get(CARD_TYPE)).thenReturn(MESSAGE);
        when(mPropertyModel.get(MESSAGE_TYPE)).thenReturn(PRICE_MESSAGE);
        mMediator.addSpecialItemToModel(1, UiType.PRICE_MESSAGE, mPropertyModel);
        assertThat(mModelList.lastIndexForMessageItemFromType(PRICE_MESSAGE), equalTo(2));
    }

    @Test
    public void testListObserver_OnItemRangeRemoved() {
        PriceTrackingFeatures.setIsSignedInAndSyncEnabledForTesting(true);
        setPriceTrackingEnabledForTesting(true);
        mMediator =
                new MediatorBuilder()
                        .setTabListItemOnClickListenerProvider(null)
                        .setUndoBarExplicitTrigger(null)
                        .build();
        mMediator.registerOrientationListener(mGridLayoutManager);
        mMediator.initWithNative(mProfile);
        initWithThreeTabs();

        when(mPropertyModel.get(CARD_TYPE)).thenReturn(MESSAGE);
        when(mPropertyModel.get(MESSAGE_TYPE)).thenReturn(PRICE_MESSAGE);
        mMediator.addSpecialItemToModel(2, UiType.PRICE_MESSAGE, mPropertyModel);
        assertThat(mModelList.lastIndexForMessageItemFromType(PRICE_MESSAGE), equalTo(2));
        mModelList.removeAt(0);
        assertThat(mModelList.lastIndexForMessageItemFromType(PRICE_MESSAGE), equalTo(2));
    }

    @Test
    public void testResetWithListOfTabs_CoalesceUpdateLayout() {
        PriceTrackingFeatures.setIsSignedInAndSyncEnabledForTesting(true);
        setPriceTrackingEnabledForTesting(true);
        mPricePrefs.setBoolean(Pref.PRICE_TRACKING_PRICE_WELCOME_MESSAGE_CARD_ENABLED, true);
        if (mMediator != null) mMediator.destroy();
        mMediator =
                new MediatorBuilder()
                        .setTabListItemOnClickListenerProvider(null)
                        .setUndoBarExplicitTrigger(null)
                        .build();
        mMediator.registerOrientationListener(mGridLayoutManager);
        mMediator.initWithNative(mProfile);
        mModelList.clear();

        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, mTab2, tab3);

        clearInvocations(mGridLayoutManager);
        mMediator.resetWithListOfTabs(tabs, null, false);

        verify(mGridLayoutManager, times(1)).getSpanSizeLookup();
    }

    @Test
    public void testResetWithListOfTabs_CoalesceUpdateLayout_NullTabsResetsSuppression() {
        mMediator.resetWithListOfTabs(null, null, false);
        // Verify subsequent reset does not trip `assert !mSuppressUpdateLayout`.
        Tab tab = prepareTab(TAB1_ID, TAB1_TITLE, TAB1_URL);
        mMediator.resetWithListOfTabs(List.of(tab), null, false);
    }

    @Test
    public void testResetWithListOfTabs_HoistTrackPricesOnTabsCheck() {
        mTabListConfig =
                new TabListConfig.Builder(TabListLayoutType.FLAT)
                        .setSupportsMessageCards(true)
                        .build();
        setUpTabListMediator(TabListMediatorType.TAB_GRID_DIALOG, TabListMode.GRID);

        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, mTab2, tab3);
        mMediator.resetWithListOfTabs(tabs, null, false);

        setPriceTrackingEnabledForTesting(true);
        when(mIdentityManager.hasPrimaryAccount()).thenReturn(true);
        UnifiedConsentServiceBridge.setUrlKeyedAnonymizedDataCollectionEnabled(true);
        PersistedTabDataConfiguration.setUseTestConfig(true);
        when(mTab1.isIncognito()).thenReturn(false);
        when(mTab2.isIncognito()).thenReturn(false);
        when(tab3.isIncognito()).thenReturn(false);

        // 1. In-place batch reset (areTabsUnchanged == true):
        // isTrackPricesOnTabsEnabled() is evaluated once for the batch instead of 3 times.
        clearInvocations(mIdentityServicesProvider);
        mMediator.resetWithListOfTabs(tabs, null, false);

        assertThat(mModelList.size(), equalTo(3));
        for (int i = 0; i < 3; i++) {
            assertThat(
                    mModelList.get(i).model.get(TabProperties.SHOPPING_PERSISTED_TAB_DATA_FETCHER),
                    instanceOf(TabListMediator.ShoppingPersistedTabDataFetcher.class));
        }
        verify(mIdentityServicesProvider, times(1)).getIdentityManager(mProfile);

        // 2. Full rebuild batch reset (areTabsUnchanged == false):
        // isTrackPricesOnTabsEnabled() is evaluated once for all 3 tabs (+ 1 call from
        // isPriceWelcomeMessageCardEnabled in the coalesced updateLayout pass).
        mModelList.clear();
        clearInvocations(mIdentityServicesProvider);
        mMediator.resetWithListOfTabs(tabs, null, false);

        assertThat(mModelList.size(), equalTo(3));
        for (int i = 0; i < 3; i++) {
            assertThat(
                    mModelList.get(i).model.get(TabProperties.SHOPPING_PERSISTED_TAB_DATA_FETCHER),
                    instanceOf(TabListMediator.ShoppingPersistedTabDataFetcher.class));
        }
        verify(mIdentityServicesProvider, times(2)).getIdentityManager(mProfile);
    }

    @Test
    public void testAddTabInfoToModelForTab_SkipsDefaultFaviconFetcherWhenInitialized() {
        TabListFaviconProvider.TabFaviconFetcher tabFetcher =
                Mockito.mock(TabListFaviconProvider.TabFaviconFetcher.class);
        when(mTabListFaviconProvider.getDefaultFaviconFetcher(anyBoolean()))
                .thenReturn(mTabFaviconFetcher);
        when(mTabListFaviconProvider.getFaviconForTabFetcher(any(Tab.class)))
                .thenReturn(tabFetcher);

        when(mTabListFaviconProvider.isInitialized()).thenReturn(true);
        mModelList.clear();
        clearInvocations(mTabListFaviconProvider);
        mMediator.resetWithListOfTabs(List.of(mTab1, mTab2), null, false);

        assertEquals(tabFetcher, mModelList.get(0).model.get(TabProperties.FAVICON_FETCHER));
        assertEquals(tabFetcher, mModelList.get(1).model.get(TabProperties.FAVICON_FETCHER));
        verify(mTabListFaviconProvider, never()).getDefaultFaviconFetcher(anyBoolean());

        when(mTabListFaviconProvider.isInitialized()).thenReturn(false);
        mModelList.clear();
        clearInvocations(mTabListFaviconProvider);
        mMediator.resetWithListOfTabs(List.of(mTab1, mTab2), null, false);

        assertEquals(
                mTabFaviconFetcher, mModelList.get(0).model.get(TabProperties.FAVICON_FETCHER));
        assertEquals(
                mTabFaviconFetcher, mModelList.get(1).model.get(TabProperties.FAVICON_FETCHER));
        verify(mTabListFaviconProvider, times(2)).getDefaultFaviconFetcher(anyBoolean());
    }

    @Test
    public void testResetWithListOfTabs_WarmOpenUpdatesInSinglePassWithMessageCard() {
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, mTab2, tab3);
        mMediator.resetWithListOfTabs(tabs, null, false);

        when(mPropertyModel.get(CARD_TYPE)).thenReturn(MESSAGE);
        mMediator.addSpecialItemToModel(1, UiType.PRICE_MESSAGE, mPropertyModel);
        assertEquals(4, mModelList.size());

        when(mTab1.getTitle()).thenReturn("Updated 1");
        when(mTab2.getTitle()).thenReturn("Updated 2");
        when(tab3.getTitle()).thenReturn("Updated 3");

        mMediator.resetWithListOfTabs(tabs, null, false);

        assertEquals(4, mModelList.size());
        assertEquals("Updated 1", mModelList.get(0).model.get(TabProperties.TITLE));
        assertEquals(UiType.PRICE_MESSAGE, mModelList.get(1).type);
        assertEquals(mPropertyModel, mModelList.get(1).model);
        assertEquals("Updated 2", mModelList.get(2).model.get(TabProperties.TITLE));
        assertEquals("Updated 3", mModelList.get(3).model.get(TabProperties.TITLE));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC)
    public void testResetWithListOfTabs_SkipsRedundantActorUiUpdateInAddObservers() {
        GlicEnabling.setEnabledForTesting(true);
        ActorUiTabController controller1 = Mockito.mock(ActorUiTabController.class);
        ActorUiTabController controller2 = Mockito.mock(ActorUiTabController.class);
        when(mTab1.isIncognito()).thenReturn(false);
        when(mTab2.isIncognito()).thenReturn(false);
        mTab1.getUserDataHost().setUserData(ActorUiTabController.class, controller1);
        mTab2.getUserDataHost().setUserData(ActorUiTabController.class, controller2);

        List<Tab> tabs = List.of(mTab1, mTab2);
        mMediator.resetWithListOfTabs(tabs, null, false);

        UiTabState state1 =
                new UiTabState(
                        TAB1_ID,
                        mActorOverlayState,
                        mHandoffButtonState,
                        TabIndicatorStatus.DYNAMIC,
                        false,
                        false);
        UiTabState state2 =
                new UiTabState(
                        TAB2_ID,
                        mActorOverlayState,
                        mHandoffButtonState,
                        TabIndicatorStatus.STATIC,
                        false,
                        false);
        when(controller1.getUiTabState()).thenReturn(state1);
        when(controller2.getUiTabState()).thenReturn(state2);
        clearInvocations(controller1, controller2);

        mMediator.resetWithListOfTabs(tabs, null, false);

        verify(controller1, times(1)).getUiTabState();
        verify(controller2, times(1)).getUiTabState();
        assertEquals(state1, mModelList.get(0).model.get(TabProperties.ACTOR_UI_STATE));
        assertEquals(state2, mModelList.get(1).model.get(TabProperties.ACTOR_UI_STATE));
    }

    @Test
    public void testMaybeShowPriceWelcomeMessage() {
        prepareTestMaybeShowPriceWelcomeMessage();
        ShoppingPersistedTabDataFetcher fetcher =
                new ShoppingPersistedTabDataFetcher(mTab1, () -> mPriceWelcomeMessageController);
        fetcher.maybeShowPriceWelcomeMessage(mShoppingPersistedTabData);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mPriceWelcomeMessageController, times(1))
                .showPriceWelcomeMessage(refEq(mPriceTabData));
    }

    @Test
    public void testMaybeShowPriceWelcomeMessage_MessageDisabled() {
        prepareTestMaybeShowPriceWelcomeMessage();
        ShoppingPersistedTabDataFetcher fetcher =
                new ShoppingPersistedTabDataFetcher(mTab1, () -> mPriceWelcomeMessageController);

        mPricePrefs.setBoolean(Pref.PRICE_TRACKING_PRICE_WELCOME_MESSAGE_CARD_ENABLED, false);
        assertThat(
                PriceTrackingUtilities.isPriceWelcomeMessageCardEnabled(mProfile), equalTo(false));
        fetcher.maybeShowPriceWelcomeMessage(mShoppingPersistedTabData);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mPriceWelcomeMessageController, times(0))
                .showPriceWelcomeMessage(refEq(mPriceTabData));
    }

    @Test
    public void testMaybeShowPriceWelcomeMessage_SupplierIsNull() {
        prepareTestMaybeShowPriceWelcomeMessage();

        new ShoppingPersistedTabDataFetcher(mTab1, null)
                .maybeShowPriceWelcomeMessage(mShoppingPersistedTabData);
        verify(mPriceWelcomeMessageController, times(0))
                .showPriceWelcomeMessage(refEq(mPriceTabData));
    }

    @Test
    public void testMaybeShowPriceWelcomeMessage_SupplierContainsNull() {
        prepareTestMaybeShowPriceWelcomeMessage();

        Supplier<PriceWelcomeMessageController> supplier = SupplierUtils.ofNull();
        new ShoppingPersistedTabDataFetcher(mTab1, supplier)
                .maybeShowPriceWelcomeMessage(mShoppingPersistedTabData);
        verify(mPriceWelcomeMessageController, times(0))
                .showPriceWelcomeMessage(refEq(mPriceTabData));
    }

    @Test
    public void testMaybeShowPriceWelcomeMessage_NoPriceDrop() {
        prepareTestMaybeShowPriceWelcomeMessage();
        ShoppingPersistedTabDataFetcher fetcher =
                new ShoppingPersistedTabDataFetcher(mTab1, () -> mPriceWelcomeMessageController);

        fetcher.maybeShowPriceWelcomeMessage(null);
        verify(mPriceWelcomeMessageController, times(0))
                .showPriceWelcomeMessage(refEq(mPriceTabData));

        when(mShoppingPersistedTabData.getPriceDrop()).thenReturn(null);
        fetcher.maybeShowPriceWelcomeMessage(mShoppingPersistedTabData);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mPriceWelcomeMessageController, times(0))
                .showPriceWelcomeMessage(refEq(mPriceTabData));
    }

    @Test
    public void testUpdateFaviconFetcherForGroup_Grid() {
        setUpTabListMediator(TabListMediatorType.TAB_SWITCHER, TabListMode.GRID);
        mModelList.get(0).model.set(TabProperties.FAVICON_FETCHER, null);

        createTabGroup(Collections.singletonList(mTab1), TAB_GROUP_ID);
        when(mTabModel.isIncognito()).thenReturn(false);
        // Mock that we have a stored color stored with reference to root ID of tab1.
        when(mTabModel.getTabGroupColor(TAB_GROUP_ID)).thenReturn(COLOR_2);
        when(mTabModel.getTabGroupColorWithFallback(TAB_GROUP_ID)).thenReturn(COLOR_2);

        // Test a group of three.
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, mTab2, tab3);
        createTabGroup(tabs, TAB_GROUP_ID);
        mTabObserverCaptor.getValue().onFaviconUpdated(mTab1, mFaviconBitmap, mFaviconUrl);

        assertNull(mModelList.get(0).model.get(TabProperties.FAVICON_FETCHER));
    }

    @Test
    public void testTabDescriptionStringSetup() {
        // Setup the string template.
        setUpTabGroupCardDescriptionString();
        String targetString = "Expand tab group with 2 tabs, color Grey.";

        // Setup a tab group with {tab2, tab3}.
        List<Tab> tabs = new ArrayList<>();
        for (int i = 0; i < mTabModel.getCount(); i++) {
            tabs.add(mTabModel.getTabAt(i));
        }
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> group1 = List.of(mTab2, tab3);
        createTabGroup(group1, TAB_GROUP_ID);

        // Reset with show quickly.
        mMediator.resetWithListOfTabs(tabs, /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        assertThat(
                mModelList
                        .get(POSITION2)
                        .model
                        .get(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext),
                equalTo(targetString));

        // Reset without show quickly.
        mModelList.clear();
        mMediator.resetWithListOfTabs(tabs, /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        assertThat(
                mModelList
                        .get(POSITION2)
                        .model
                        .get(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext),
                equalTo(targetString));

        // Set group name.
        targetString =
                String.format(
                        "Expand %s tab group with 2 tabs, color Grey.", CUSTOMIZED_DIALOG_TITLE1);
        mTabModel.setTabGroupTitle(TAB_GROUP_ID, CUSTOMIZED_DIALOG_TITLE1);
        mMediator.updateTabGroupTitle(mTab1.getTabGroupId());
        assertThat(
                mModelList
                        .get(POSITION2)
                        .model
                        .get(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext),
                equalTo(targetString));
    }

    @Test
    public void testTabDescriptionString_Archived() {
        mMediator =
                new MediatorBuilder()
                        .setTabListItemOnClickListenerProvider(null)
                        .setComponentId(TabComponentId.ARCHIVED_TABS_DIALOG)
                        .build();
        initAndAssertAllProperties();

        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, newTab);
        mMediator.resetWithListOfTabs(tabs, null, false);

        String targetString = mResources.getString(R.string.accessibility_restore_tab, TAB3_TITLE);

        assertThat(
                mModelList
                        .get(POSITION2)
                        .model
                        .get(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext),
                equalTo(targetString));
    }

    @Test
    public void testTabDescriptionString_Archived_TabOfAnotherModel() {
        mMediator.resetWithListOfTabs(
                /* tabs= */ null, /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mMediator.destroy();
        mModelList = new TabListModel();
        mTabListConfig =
                new TabListConfig.Builder(TabListLayoutType.GROUPED)
                        .setTabUiType(UiType.TAB)
                        .setSupportsTabGroups(/* supportsTabGroups= */ true)
                        .setDataProvider(mTabListDataProvider)
                        .build();
        mMediator =
                new MediatorBuilder()
                        .setTabListItemOnClickListenerProvider(/* provider= */ null)
                        .setComponentId(TabComponentId.ARCHIVED_TABS_DIALOG)
                        .setTabListConfig(mTabListConfig)
                        .build();
        mMediator.initWithNative(mProfile);
        verify(mTabListDataProvider).addObserver(mTabListDataObserverCaptor.capture());
        mDataObserver = mTabListDataObserverCaptor.getValue();

        Tab otherModelTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        when(mTabModel.getTabById(TAB3_ID)).thenReturn(null);
        when(mTabListDataProvider.getTabById(TAB3_ID)).thenReturn(otherModelTab);
        mMediator.resetWithListOfTabs(
                List.of(otherModelTab), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB3_ID)));

        String targetString = mResources.getString(R.string.accessibility_restore_tab, TAB3_TITLE);

        assertThat(
                mModelList
                        .get(POSITION1)
                        .model
                        .get(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext),
                equalTo(targetString));
    }

    @Test
    public void testTabDescriptionString_Archived_EmptyTitle() {
        mMediator =
                new MediatorBuilder()
                        .setTabListItemOnClickListenerProvider(null)
                        .setComponentId(TabComponentId.ARCHIVED_TABS_DIALOG)
                        .build();
        initAndAssertAllProperties();

        Tab newTab = prepareTab(TAB3_ID, "", TAB3_URL);
        List<Tab> tabs = List.of(mTab1, newTab);
        mMediator.resetWithListOfTabs(tabs, null, false);

        String targetString =
                mResources.getString(R.string.accessibility_restore_tab, TAB3_URL.getSpec());

        assertThat(
                mModelList
                        .get(POSITION2)
                        .model
                        .get(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext),
                equalTo(targetString));
    }

    @Test
    public void testTabDescriptionString_withTabGroupType_Archived() {
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, newTab);
        List<String> syncIds = List.of(SYNC_GROUP_ID1);
        mMediator.setDefaultGridCardSize(new Size(100, 200));

        // Ensure the groups are archived.
        mSavedTabGroup1.archivalTimeMs = System.currentTimeMillis();
        mSavedTabGroup2.archivalTimeMs = System.currentTimeMillis();

        @StringRes
        int colorDesc1 =
                TabGroupColorPickerUtils.getTabGroupColorPickerItemColorAccessibilityString(
                        SYNC_GROUP_COLOR1);
        String nonEmptyTitleTargetString =
                mResources.getQuantityString(
                        R.plurals.accessibility_restore_tab_group_with_group_name_with_color,
                        mSavedTabGroup1.savedTabs.size(),
                        GROUP_TITLE,
                        mSavedTabGroup1.savedTabs.size(),
                        mResources.getString(colorDesc1));

        mMediator.resetWithListOfTabs(tabs, syncIds, false);

        assertEquals(ARCHIVED_TAB_GROUP, mModelList.get(0).model.get(CARD_TYPE));
        assertThat(
                mModelList
                        .get(0)
                        .model
                        .get(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext),
                equalTo(nonEmptyTitleTargetString));

        @StringRes
        int colorDesc2 =
                TabGroupColorPickerUtils.getTabGroupColorPickerItemColorAccessibilityString(
                        SYNC_GROUP_COLOR2);
        String emptyTitleTargetString =
                mResources.getQuantityString(
                        R.plurals.accessibility_restore_tab_group_with_color,
                        mSavedTabGroup2.savedTabs.size(),
                        mSavedTabGroup2.savedTabs.size(),
                        mResources.getString(colorDesc2));

        syncIds = List.of(SYNC_GROUP_ID2);
        mMediator.resetWithListOfTabs(tabs, syncIds, false);

        assertEquals(ARCHIVED_TAB_GROUP, mModelList.get(0).model.get(CARD_TYPE));
        assertThat(
                mModelList
                        .get(0)
                        .model
                        .get(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext),
                equalTo(emptyTitleTargetString));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.DATA_SHARING})
    public void testTabGroupShareExpandDescriptionString() {
        when(mProfile.isOffTheRecord()).thenReturn(false);
        when(mTabGroupSyncFeaturesJniMock.isTabGroupSyncEnabled(mProfile)).thenReturn(true);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);

        // Setup a tab group with {tab2, tab3}.
        List<Tab> tabs = new ArrayList<>();
        for (int i = 0; i < mTabModel.getCount(); i++) {
            tabs.add(mTabModel.getTabAt(i));
        }
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> group1 = List.of(mTab2, tab3);
        createTabGroup(group1, TAB_GROUP_ID);
        setupSyncedGroup(/* isShared= */ true);

        final @TabGroupColorId int defaultColor = TabGroupColorId.GREY;
        final @StringRes int colorDesc =
                TabGroupColorPickerUtils.getTabGroupColorPickerItemColorAccessibilityString(
                        defaultColor);
        String emptyTitleTargetString =
                mResources.getQuantityString(
                        R.plurals.accessibility_expand_shared_tab_group_with_color,
                        group1.size(),
                        group1.size(),
                        mResources.getString(colorDesc));

        // Check that a base group with no title has the correct content description.
        mMediator.resetWithListOfTabs(tabs, null, false);
        assertThat(
                mModelList
                        .get(POSITION2)
                        .model
                        .get(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext),
                equalTo(emptyTitleTargetString));

        String nonEmptyTitleTargetString =
                mResources.getQuantityString(
                        R.plurals.accessibility_expand_shared_tab_group_with_group_name_with_color,
                        group1.size(),
                        CUSTOMIZED_DIALOG_TITLE1,
                        group1.size(),
                        mResources.getString(colorDesc));
        // Check that a customized title provides a different content description.
        mTabModel.setTabGroupTitle(TAB_GROUP_ID, CUSTOMIZED_DIALOG_TITLE1);
        mMediator.updateTabGroupTitle(mTab2.getTabGroupId());
        assertThat(
                mModelList
                        .get(POSITION2)
                        .model
                        .get(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext),
                equalTo(nonEmptyTitleTargetString));
    }

    @Test
    public void testTabGroupExpandedDescriptionString() {
        setUpNestedLayoutWithTwoTabGroup(/* isCollapsed= */ false);

        // Unnamed group targets collapse dialog plurals.
        String emptyTitleTargetString =
                mResources.getQuantityString(R.plurals.accessibility_dialog_back_button, 2, 2);

        assertThat(
                mModelList
                        .get(0)
                        .model
                        .get(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext),
                equalTo(emptyTitleTargetString));

        // Named group targets collapse dialog plurals with group name.
        String nonEmptyTitleTargetString =
                mResources.getQuantityString(
                        R.plurals.accessibility_dialog_back_button_with_group_name,
                        2,
                        CUSTOMIZED_DIALOG_TITLE1,
                        2);

        mTabModel.setTabGroupTitle(TAB_GROUP_ID, CUSTOMIZED_DIALOG_TITLE1);
        mMediator.updateTabGroupTitle(mTab1.getTabGroupId());
        assertThat(
                mModelList
                        .get(0)
                        .model
                        .get(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext),
                equalTo(nonEmptyTitleTargetString));
    }

    @Test
    public void testActionButtonDescriptionStringGroupOverflowMenu_TabSwitcher() {
        // Create tab group.
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> group1 = List.of(mTab1, tab3);
        createTabGroup(group1, TAB_GROUP_ID);
        final @TabGroupColorId int defaultColor = TabGroupColorId.GREY;
        final @StringRes int colorDesc =
                TabGroupColorPickerUtils.getTabGroupColorPickerItemColorAccessibilityString(
                        defaultColor);
        String targetString =
                String.format(
                        "Open the tab group action menu for tab group 2 tabs, color %s.",
                        mResources.getString(colorDesc));

        mMediator.resetWithListOfTabs(group1, null, false);
        assertThat(
                mModelList
                        .get(POSITION1)
                        .model
                        .get(TabProperties.ACTION_BUTTON_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext),
                equalTo(targetString));

        // Set group name.
        targetString =
                String.format(
                        "Open the tab group action menu for tab group %s, color %s.",
                        CUSTOMIZED_DIALOG_TITLE1, mResources.getString(colorDesc));
        mTabModel.setTabGroupTitle(TAB_GROUP_ID, CUSTOMIZED_DIALOG_TITLE1);
        mMediator.updateTabGroupTitle(mTab1.getTabGroupId());
        assertThat(
                mModelList
                        .get(POSITION1)
                        .model
                        .get(TabProperties.ACTION_BUTTON_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext),
                equalTo(targetString));
    }

    @Test
    public void testTabGroup_SelectionAndDescriptions() {
        setUpTabListMediator(TabListMediatorType.TAB_SWITCHER, TabListMode.GRID);
        when(mTabListItemOnClickListenerProvider.isTabGroupSelected(any(), any())).thenReturn(null);
        mMediator.initWithNative(mProfile);
        initAndAssertAllProperties();

        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        when(mTabModel.getTabAt(2)).thenReturn(tab3);
        when(mTabModel.index()).thenReturn(2);
        List<Tab> groupTabs = List.of(mTab2, tab3);
        createTabGroup(groupTabs, TAB_GROUP_ID);

        mMediator.resetWithListOfTabs(List.of(mTab1, mTab2), null, false);
        assertEquals(2, mModelList.size());

        PropertyModel groupCardModel = mModelList.get(1).model;
        assertEquals(TAB_GROUP, groupCardModel.get(CARD_TYPE));
        assertEquals(TAB_GROUP_ID, groupCardModel.get(TabProperties.TAB_GROUP_HEADER_ID));

        // Child tab3 is active: group card should show as selected via isTabSelected.
        assertTrue(groupCardModel.get(TabProperties.IS_SELECTED));
        assertFalse(mModelList.get(0).model.get(TabProperties.IS_SELECTED));

        final @TabGroupColorId int defaultColor = TabGroupColorId.GREY;
        final @StringRes int colorDesc =
                TabGroupColorPickerUtils.getTabGroupColorPickerItemColorAccessibilityString(
                        defaultColor);

        // Content description string verification (updateDescriptionString TabGroupId lookup).
        assertEquals(
                String.format(
                        "Expand tab group with 2 tabs, color %s.", mResources.getString(colorDesc)),
                groupCardModel
                        .get(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext));

        // Action button description string verification (updateActionButtonDescriptionString
        // TabGroupId lookup).
        String expectedActionString =
                String.format(
                        "Open the tab group action menu for tab group 2 tabs, color %s.",
                        mResources.getString(colorDesc));
        assertEquals(
                expectedActionString,
                groupCardModel
                        .get(TabProperties.ACTION_BUTTON_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext));

        mTabModel.setTabGroupTitle(TAB_GROUP_ID, CUSTOMIZED_DIALOG_TITLE1);
        mMediator.updateTabGroupTitle(TAB_GROUP_ID);

        assertEquals(
                String.format(
                        "Expand %s tab group with 2 tabs, color %s.",
                        CUSTOMIZED_DIALOG_TITLE1, mResources.getString(colorDesc)),
                groupCardModel
                        .get(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext));

        String expectedCustomActionString =
                String.format(
                        "Open the tab group action menu for tab group %s, color %s.",
                        CUSTOMIZED_DIALOG_TITLE1, mResources.getString(colorDesc));
        assertEquals(
                expectedCustomActionString,
                groupCardModel
                        .get(TabProperties.ACTION_BUTTON_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext));

        // Switch active tab to standalone tab1: group card should show as unselected via
        // isTabSelected on reset and via didSelectTab.
        when(mTabModel.index()).thenReturn(0);
        mMediator.resetWithListOfTabs(List.of(mTab1, mTab2), null, false);
        assertFalse(groupCardModel.get(TabProperties.IS_SELECTED));
        assertTrue(mModelList.get(0).model.get(TabProperties.IS_SELECTED));

        mTabModelObserverCaptor.getValue().didSelectTab(tab3, TabSelectionType.FROM_USER, TAB1_ID);
        assertTrue(groupCardModel.get(TabProperties.IS_SELECTED));
        assertFalse(mModelList.get(0).model.get(TabProperties.IS_SELECTED));
    }

    @Test
    public void testActionButtonDescriptionString_SingleTab_EmptyTitle() {
        Tab newTab = prepareTab(TAB3_ID, "", TAB3_URL);
        List<Tab> tabs = List.of(newTab);
        mMediator.resetWithListOfTabs(tabs, null, false);

        String targetString =
                mResources.getString(
                        R.string.accessibility_tabstrip_btn_close_tab, TAB3_URL.getSpec());

        assertThat(
                mModelList
                        .get(POSITION1)
                        .model
                        .get(TabProperties.ACTION_BUTTON_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext),
                equalTo(targetString));
    }

    @Test
    public void testTabGroupActionButtonDescriptionString_WithTabGroupType_Archived() {
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, newTab);
        List<String> syncIds = List.of(SYNC_GROUP_ID1);
        mMediator.setDefaultGridCardSize(new Size(100, 200));

        // Ensure the groups are archived.
        mSavedTabGroup1.archivalTimeMs = System.currentTimeMillis();
        mSavedTabGroup2.archivalTimeMs = System.currentTimeMillis();

        @StringRes
        int colorDesc1 =
                TabGroupColorPickerUtils.getTabGroupColorPickerItemColorAccessibilityString(
                        SYNC_GROUP_COLOR1);
        String nonEmptyTitleTargetString =
                mResources.getQuantityString(
                        R.plurals.accessibility_close_tab_group_button_with_group_name_with_color,
                        mSavedTabGroup1.savedTabs.size(),
                        GROUP_TITLE,
                        mSavedTabGroup1.savedTabs.size(),
                        mResources.getString(colorDesc1));

        mMediator.resetWithListOfTabs(tabs, syncIds, false);

        assertEquals(ARCHIVED_TAB_GROUP, mModelList.get(0).model.get(CARD_TYPE));
        assertThat(
                mModelList
                        .get(0)
                        .model
                        .get(TabProperties.ACTION_BUTTON_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext),
                equalTo(nonEmptyTitleTargetString));

        @StringRes
        int colorDesc2 =
                TabGroupColorPickerUtils.getTabGroupColorPickerItemColorAccessibilityString(
                        SYNC_GROUP_COLOR2);
        String emptyTitleTargetString =
                mResources.getQuantityString(
                        R.plurals.accessibility_close_tab_group_button_with_color,
                        mSavedTabGroup2.savedTabs.size(),
                        mSavedTabGroup2.savedTabs.size(),
                        mResources.getString(colorDesc2));

        syncIds = List.of(SYNC_GROUP_ID2);
        mMediator.resetWithListOfTabs(tabs, syncIds, false);

        assertEquals(ARCHIVED_TAB_GROUP, mModelList.get(0).model.get(CARD_TYPE));
        assertThat(
                mModelList
                        .get(0)
                        .model
                        .get(TabProperties.ACTION_BUTTON_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext),
                equalTo(emptyTitleTargetString));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.DATA_SHARING})
    public void testActionButtonDescriptionStringGroupOverflowMenu_TabSwitcherSharedGroup() {
        when(mProfile.isOffTheRecord()).thenReturn(false);
        when(mTabGroupSyncFeaturesJniMock.isTabGroupSyncEnabled(mProfile)).thenReturn(true);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);

        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> group1 = List.of(mTab2, tab3);
        createTabGroup(group1, TAB_GROUP_ID);
        setupSyncedGroup(/* isShared= */ true);

        String defaultTitle = TabGroupTitleUtils.getDefaultTitle(mActivity, group1.size());
        final @TabGroupColorId int defaultColor = TabGroupColorId.GREY;
        final @StringRes int colorDesc =
                TabGroupColorPickerUtils.getTabGroupColorPickerItemColorAccessibilityString(
                        defaultColor);
        String emptyTitleTargetString =
                mResources.getString(
                        R.string
                                .accessibility_open_shared_tab_group_overflow_menu_with_group_name_with_color,
                        defaultTitle,
                        mResources.getString(colorDesc));

        // Check that a base group with no title has the correct content description.
        mMediator.resetWithListOfTabs(group1, null, false);
        assertThat(
                mModelList
                        .get(POSITION2)
                        .model
                        .get(TabProperties.ACTION_BUTTON_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext),
                equalTo(emptyTitleTargetString));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.DATA_SHARING})
    public void
            testActionButtonDescriptionStringGroupOverflowMenu_TabSwitcherSharedGroup_OffTheRecord() {
        when(mProfile.isOffTheRecord()).thenReturn(false);
        when(mTabGroupSyncFeaturesJniMock.isTabGroupSyncEnabled(mProfile)).thenReturn(true);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mTabModel.isOffTheRecord()).thenReturn(true);

        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> group1 = List.of(mTab2, tab3);
        createTabGroup(group1, TAB_GROUP_ID);
        setupSyncedGroup(/* isShared= */ true);

        String expected =
                mResources.getString(
                        R.string
                                .accessibility_open_tab_group_overflow_menu_with_group_name_with_color,
                        TabGroupTitleUtils.getDefaultTitle(mActivity, group1.size()),
                        mResources.getString(
                                TabGroupColorPickerUtils
                                        .getTabGroupColorPickerItemColorAccessibilityString(
                                                TabGroupColorId.GREY)));

        mMediator.resetWithListOfTabs(group1, null, false);
        assertThat(
                mModelList
                        .get(POSITION2)
                        .model
                        .get(TabProperties.ACTION_BUTTON_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext),
                equalTo(expected));
    }

    @Test
    public void testRecordPriceAnnotationsEnabledMetrics() {
        setPriceTrackingEnabledForTesting(true);
        PriceTrackingFeatures.setIsSignedInAndSyncEnabledForTesting(true);
        String histogramName = "Commerce.PriceDrop.AnnotationsEnabled";

        long presetTime = System.currentTimeMillis() - TimeUnit.DAYS.toMillis(1);
        mPricePrefs.setLong(Pref.PRICE_TRACKING_ANNOTATIONS_ENABLED_METRICS_TIMESTAMP, presetTime);
        mMediator.recordPriceAnnotationsEnabledMetrics();
        assertThat(RecordHistogram.getHistogramTotalCountForTesting(histogramName), equalTo(1));
        long updatedTime =
                mPricePrefs.getLong(Pref.PRICE_TRACKING_ANNOTATIONS_ENABLED_METRICS_TIMESTAMP);
        assertNotEquals(presetTime, updatedTime);

        // This metrics should only be recorded once within one day.
        mMediator.recordPriceAnnotationsEnabledMetrics();
        assertThat(RecordHistogram.getHistogramTotalCountForTesting(histogramName), equalTo(1));
        assertEquals(
                updatedTime,
                mPricePrefs.getLong(Pref.PRICE_TRACKING_ANNOTATIONS_ENABLED_METRICS_TIMESTAMP));
    }

    @Test
    public void testRecordPriceAnnotationsEnabledMetrics_DisabledWhenUnsupported() {
        setPriceTrackingEnabledForTesting(true);
        PriceTrackingFeatures.setIsSignedInAndSyncEnabledForTesting(true);
        String histogramName = "Commerce.PriceDrop.AnnotationsEnabled";

        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);
        assertFalse(mTabListConfig.supportsMessageCards);

        mMediator.recordPriceAnnotationsEnabledMetrics();
        assertThat(RecordHistogram.getHistogramTotalCountForTesting(histogramName), equalTo(0));
    }

    @Test
    public void testSelectableUpdates_withoutRelated() {
        when(mSelectionDelegate.isItemSelected(ITEM1_ID)).thenReturn(true);
        when(mSelectionDelegate.isItemSelected(ITEM2_ID)).thenReturn(false);
        when(mSelectionDelegate.isItemSelected(ITEM3_ID)).thenReturn(false);
        mMediator =
                new MediatorBuilder()
                        .setTabListItemOnClickListenerProvider(null)
                        .setTabActionState(TabActionState.SELECTABLE)
                        .setUndoBarExplicitTrigger(null)
                        .build();
        mMediator.registerOrientationListener(mGridLayoutManager);
        mMediator.initWithNative(mProfile);
        initAndAssertAllProperties();
        when(mSelectionDelegate.isItemSelected(ITEM1_ID)).thenReturn(false);
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, mTab2, tab3);
        mMediator.resetWithListOfTabs(tabs, null, false);
        assertThat(mModelList.size(), equalTo(3));
        assertThat(mModelList.get(0).model.get(TabProperties.IS_SELECTED), equalTo(false));
        assertThat(mModelList.get(1).model.get(TabProperties.IS_SELECTED), equalTo(false));
        assertThat(mModelList.get(2).model.get(TabProperties.IS_SELECTED), equalTo(false));

        ThumbnailFetcher fetcher2 = mModelList.get(1).model.get(TabProperties.THUMBNAIL_FETCHER);
        mModelList
                .get(1)
                .model
                .get(TabProperties.TAB_CLICK_LISTENER)
                .run(mItemView2, TAB2_ID, /* triggeringMotion= */ null);
        assertThat(mModelList.get(1).model.get(TabProperties.IS_SELECTED), equalTo(true));
        assertEquals(fetcher2, mModelList.get(1).model.get(TabProperties.THUMBNAIL_FETCHER));
    }

    @Test
    public void testSelectableUpdates_withRelated() {
        when(mSelectionDelegate.isItemSelected(ITEM1_ID)).thenReturn(true);
        when(mSelectionDelegate.isItemSelected(ITEM2_ID)).thenReturn(false);
        when(mSelectionDelegate.isItemSelected(ITEM3_ID)).thenReturn(false);
        mMediator =
                new MediatorBuilder()
                        .setTabListItemOnClickListenerProvider(null)
                        .setTabActionState(TabActionState.SELECTABLE)
                        .setUndoBarExplicitTrigger(null)
                        .build();
        mMediator.registerOrientationListener(mGridLayoutManager);
        mMediator.initWithNative(mProfile);
        initAndAssertAllProperties();
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        when(mSelectionDelegate.isItemSelected(ITEM1_ID)).thenReturn(false);
        List<Tab> tabs = List.of(mTab1, mTab2, tab3);
        mMediator.resetWithListOfTabs(tabs, null, false);
        assertThat(mModelList.size(), equalTo(3));
        assertThat(mModelList.get(0).model.get(TabProperties.IS_SELECTED), equalTo(false));
        assertThat(mModelList.get(1).model.get(TabProperties.IS_SELECTED), equalTo(false));
        assertThat(mModelList.get(2).model.get(TabProperties.IS_SELECTED), equalTo(false));

        when(mTab2.getTabGroupId()).thenReturn(TAB_GROUP_ID);
        ThumbnailFetcher fetcher2 = mModelList.get(1).model.get(TabProperties.THUMBNAIL_FETCHER);
        mModelList
                .get(1)
                .model
                .get(TabProperties.TAB_CLICK_LISTENER)
                .run(mItemView2, TAB2_ID, /* triggeringMotion= */ null);
        assertThat(mModelList.get(1).model.get(TabProperties.IS_SELECTED), equalTo(true));
        assertNotEquals(fetcher2, mModelList.get(1).model.get(TabProperties.THUMBNAIL_FETCHER));
    }

    @Test
    public void testSelectableUpdates_onReset() {
        when(mSelectionDelegate.isItemSelected(ITEM1_ID)).thenReturn(true);
        when(mSelectionDelegate.isItemSelected(ITEM2_ID)).thenReturn(false);
        when(mSelectionDelegate.isItemSelected(ITEM3_ID)).thenReturn(false);
        mMediator =
                new MediatorBuilder()
                        .setTabListItemOnClickListenerProvider(null)
                        .setTabActionState(TabActionState.SELECTABLE)
                        .setUndoBarExplicitTrigger(null)
                        .build();
        mMediator.registerOrientationListener(mGridLayoutManager);
        mMediator.initWithNative(mProfile);
        initAndAssertAllProperties();
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        Tab tab4 = prepareTab(TAB4_ID, TAB4_TITLE, TAB4_URL);
        when(mTabModel.getRelatedTabList(TAB1_ID)).thenReturn(List.of(mTab1));
        when(mTabModel.getRelatedTabList(TAB3_ID)).thenReturn(List.of(tab3));
        when(mTabModel.isTabInTabGroup(mTab1)).thenReturn(false);
        when(mTabModel.isTabInTabGroup(tab3)).thenReturn(false);
        createTabGroup(List.of(mTab2, tab4), TAB_GROUP_ID);
        List<Tab> tabs = List.of(mTab1, mTab2, tab3);
        when(mSelectionDelegate.isItemSelected(ITEM1_ID)).thenReturn(false);
        mMediator.resetWithListOfTabs(tabs, null, false);
        assertThat(mModelList.size(), equalTo(3));
        assertThat(mModelList.get(0).model.get(TabProperties.IS_SELECTED), equalTo(false));
        assertThat(mModelList.get(1).model.get(TabProperties.IS_SELECTED), equalTo(false));
        assertThat(mModelList.get(2).model.get(TabProperties.IS_SELECTED), equalTo(false));

        when(mSelectionDelegate.isItemSelected(ITEM1_ID)).thenReturn(true);
        when(mSelectionDelegate.isItemSelected(ITEM_GROUP_ID)).thenReturn(true);
        when(mSelectionDelegate.isItemSelected(ITEM3_ID)).thenReturn(false);
        ThumbnailFetcher fetcher1 = mModelList.get(0).model.get(TabProperties.THUMBNAIL_FETCHER);
        ThumbnailFetcher fetcher2 = mModelList.get(1).model.get(TabProperties.THUMBNAIL_FETCHER);
        ThumbnailFetcher fetcher3 = mModelList.get(2).model.get(TabProperties.THUMBNAIL_FETCHER);
        mMediator.resetWithListOfTabs(tabs, null, true);

        assertThat(mModelList.get(0).model.get(TabProperties.IS_SELECTED), equalTo(true));
        assertThat(mModelList.get(1).model.get(TabProperties.IS_SELECTED), equalTo(true));
        assertThat(mModelList.get(2).model.get(TabProperties.IS_SELECTED), equalTo(false));
        assertEquals(fetcher1, mModelList.get(0).model.get(TabProperties.THUMBNAIL_FETCHER));
        assertNotEquals(fetcher2, mModelList.get(1).model.get(TabProperties.THUMBNAIL_FETCHER));
        assertEquals(fetcher3, mModelList.get(2).model.get(TabProperties.THUMBNAIL_FETCHER));
    }

    @Test
    public void testSelectableGroupCardClick_togglesTabGroupId() {
        mMediator =
                new MediatorBuilder()
                        .setTabListItemOnClickListenerProvider(null)
                        .setTabActionState(TabActionState.SELECTABLE)
                        .setUndoBarExplicitTrigger(null)
                        .build();
        mMediator.registerOrientationListener(mGridLayoutManager);
        mMediator.initWithNative(mProfile);
        initAndAssertAllProperties();
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        Tab tab4 = prepareTab(TAB4_ID, TAB4_TITLE, TAB4_URL);
        when(mTabModel.getRelatedTabList(TAB1_ID)).thenReturn(List.of(mTab1));
        when(mTabModel.getRelatedTabList(TAB3_ID)).thenReturn(List.of(tab3));
        when(mTabModel.isTabInTabGroup(mTab1)).thenReturn(false);
        when(mTabModel.isTabInTabGroup(tab3)).thenReturn(false);
        createTabGroup(List.of(mTab2, tab4), TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(List.of(mTab1, mTab2, tab3), null, false);

        mModelList
                .get(1)
                .model
                .get(TabProperties.TAB_CLICK_LISTENER)
                .run(mItemView2, TAB2_ID, /* triggeringMotion= */ null);

        verify(mSelectionDelegate).toggleSelectionForItem(ITEM_GROUP_ID);
        verify(mSelectionDelegate, never()).toggleSelectionForItem(ITEM2_ID);
        assertThat(mModelList.get(1).model.get(TabProperties.IS_SELECTED), equalTo(true));
    }

    @Test
    public void testSelectableTab_recordsMetrics() {
        var userActionTester = new UserActionTester();
        initAndAssertAllProperties();

        mMediator.setTabActionState(TabActionState.SELECTABLE);
        assertThat(mModelList.get(0).model.get(TabProperties.IS_SELECTED), equalTo(false));

        // Toggling to selected should record TabMultiSelectV2.TabSelected.
        mModelList
                .get(0)
                .model
                .get(TabProperties.TAB_CLICK_LISTENER)
                .run(mItemView1, TAB1_ID, /* triggeringMotion= */ null);
        assertThat(mModelList.get(0).model.get(TabProperties.IS_SELECTED), equalTo(true));
        assertTrue(userActionTester.getActions().contains("TabMultiSelectV2.TabSelected"));

        // Toggling back to unselected should record TabMultiSelectV2.TabUnselected.
        mModelList
                .get(0)
                .model
                .get(TabProperties.TAB_CLICK_LISTENER)
                .run(mItemView1, TAB1_ID, /* triggeringMotion= */ null);
        assertThat(mModelList.get(0).model.get(TabProperties.IS_SELECTED), equalTo(false));
        assertTrue(userActionTester.getActions().contains("TabMultiSelectV2.TabUnselected"));
    }

    @Test
    public void testShowLimitSnackbar_dynamicLimit() {
        if (mMediator != null) {
            mMediator.resetWithListOfTabs(null, null, false);
            mMediator.destroy();
            mMediator = null;
        }
        int allowedSelectionCount = 2;
        mMediator =
                new MediatorBuilder()
                        .setSnackbarManager(mSnackbarManager)
                        .setAllowedSelectionCount(allowedSelectionCount)
                        .build();
        mMediator.registerOrientationListener(mGridLayoutManager);
        mMediator.initWithNative(mProfile);
        initAndAssertAllProperties();

        mMediator.setTabActionState(TabActionState.SELECTABLE);
        when(mSelectionDelegate.getSelectedItems()).thenReturn(Set.of(ITEM1_ID, ITEM2_ID));

        // Click when selection limit is reached should trigger limit snackbar.
        mModelList
                .get(0)
                .model
                .get(TabProperties.TAB_CLICK_LISTENER)
                .run(mItemView1, TAB1_ID, /* triggeringMotion= */ null);

        verify(mSnackbarManager).showSnackbar(any(Snackbar.class));
    }

    @Test
    public void testChangingTabModels() {
        mCurrentTabModelSupplier.set(mIncognitoTabModel);

        verify(mTabModel).removeObserver(any());
        verify(mTabModel).removeTabGroupObserver(any());

        // Not added until the next resetWithListOfTabs call.
        verify(mIncognitoTabModel, never()).addObserver(any());
        verify(mIncognitoTabModel, never()).addTabGroupObserver(any());
    }

    @Test
    public void testSpecialItemExist() {
        mMediator.resetWithListOfTabs(null, null, false);

        when(mPropertyModel.get(CARD_TYPE)).thenReturn(MESSAGE);
        when(mPropertyModel.get(MESSAGE_TYPE)).thenReturn(FOR_TESTING);
        mMediator.addSpecialItemToModel(0, UiType.PRICE_MESSAGE, mPropertyModel);

        assertTrue(!mModelList.isEmpty());
        assertTrue(mMediator.specialItemExistsInModel(FOR_TESTING));
        assertFalse(mMediator.specialItemExistsInModel(PRICE_MESSAGE));
        assertTrue(mMediator.specialItemExistsInModel(TabSwitcherMessageManager.MessageType.ALL));
    }

    @Test
    public void tabClosure_updatesTabGroup_inGroupedLayout() {
        initAndAssertAllProperties();

        // Mock that tab1 and tab3 are in the same group and group root id is TAB1_ID.
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, tab3);
        createTabGroup(tabs, TAB_GROUP_ID);

        mMediator.resetWithListOfTabs(List.of(mTab1, mTab2), null, true);
        ThumbnailFetcher fetcherBefore =
                mModelList.get(0).model.get(TabProperties.THUMBNAIL_FETCHER);
        assertEquals(2, mModelList.size());

        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(true);
        when(mTab1.isClosing()).thenReturn(false);

        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(tab3);

        assertEquals(2, mModelList.size());

        ThumbnailFetcher fetcherAfter =
                mModelList.get(0).model.get(TabProperties.THUMBNAIL_FETCHER);
        assertThat(fetcherBefore, not(fetcherAfter));
    }

    @Test
    public void tabClosure_doesNotUpdateTabGroup_inGroupedLayout_WhenClosing() {
        initAndAssertAllProperties();

        // Mock that tab1 and tab3 are in the same group and group root id is TAB1_ID.
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, tab3);
        createTabGroup(tabs, TAB_GROUP_ID);

        mMediator.resetWithListOfTabs(List.of(mTab1, mTab2), null, true);
        ThumbnailFetcher fetcherBefore =
                mModelList.get(0).model.get(TabProperties.THUMBNAIL_FETCHER);
        assertEquals(2, mModelList.size());

        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(true);
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(List.of());
        when(mTab1.isClosing()).thenReturn(true);

        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(tab3);

        assertEquals(2, mModelList.size());

        ThumbnailFetcher fetcherAfter =
                mModelList.get(0).model.get(TabProperties.THUMBNAIL_FETCHER);
        assertThat(fetcherBefore, equalTo(fetcherAfter));
    }

    @Test
    public void tabClosure_ignoresUpdateForTabGroup_inFlatLayout() {
        setUpTabListMediator(TabListMediatorType.TAB_GRID_DIALOG, TabListMode.GRID);
        initAndAssertAllProperties();
        TabActionListener actionListenerBeforeUpdate =
                mModelList.get(0).model.get(TabProperties.TAB_CLICK_LISTENER);

        // Mock that tab1 and tab3 are in the same group and group root id is TAB1_ID.
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, tab3);
        createTabGroup(tabs, TAB_GROUP_ID);

        assertEquals(2, mModelList.size());

        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(true);

        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(mTab1);

        assertEquals(1, mModelList.size());

        TabActionListener actionListenerAfterUpdate =
                mModelList.get(0).model.get(TabProperties.TAB_CLICK_LISTENER);
        // The selection listener should remain unchanged, since the property model of the tab group
        // should not get updated when the closure is triggered from outside the tab switcher.
        assertThat(actionListenerBeforeUpdate, equalTo(actionListenerAfterUpdate));
    }

    @Test
    public void tabClosure_updatesTabGroup_inNestedLayout() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);
        initAndAssertAllProperties();

        // Mock that tab1 and tab3 are in the same group and group root id is TAB1_ID.
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, tab3);
        createTabGroup(tabs, TAB_GROUP_ID);

        mMediator.resetWithListOfTabs(null, null, false);
        mMediator.resetWithListOfTabs(List.of(mTab1, mTab2), null, true);

        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(true);
        when(mTab1.isClosing()).thenReturn(false);

        String titleBefore = mModelList.get(0).model.get(TabProperties.TITLE);

        // Change what the title editor will return after closure.
        when(mTabModel.getTabGroupTitle(TAB_GROUP_ID)).thenReturn("1 tab");
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(List.of(mTab1));

        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(tab3);

        String titleAfter = mModelList.get(0).model.get(TabProperties.TITLE);
        assertThat(titleBefore, not(titleAfter));
    }

    @Test
    public void tabClosure_resetTabsListForTabGroupUpdate_inGroupedLayout() {
        initAndAssertAllProperties();

        // Mock that tab1 and tab3 are in the same group and group root id is TAB1_ID.
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, tab3);
        createTabGroup(tabs, TAB_GROUP_ID);

        mMediator.resetWithListOfTabs(List.of(mTab1, mTab2), null, true);
        ThumbnailFetcher fetcherBefore =
                mModelList.get(0).model.get(TabProperties.THUMBNAIL_FETCHER);
        assertEquals(2, mModelList.size());
        assertEquals(mModelList.get(0).model.get(TabProperties.TAB_ID), mTab1.getId());

        mMediator.resetWithListOfTabs(List.of(tab3, mTab2), null, true);

        assertEquals(2, mModelList.size());

        ThumbnailFetcher fetcherAfter =
                mModelList.get(0).model.get(TabProperties.THUMBNAIL_FETCHER);
        assertThat(fetcherBefore, not(fetcherAfter));

        assertEquals(mModelList.get(0).model.get(TabProperties.TAB_ID), tab3.getId());
    }

    @Test
    public void tabClosure_FirstTabInGroup_inNestedLayout() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);
        initAndAssertAllProperties();

        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, tab3);
        createTabGroup(tabs, TAB_GROUP_ID);
        when(mTabModel.getTabGroupCollapsed(TAB_GROUP_ID)).thenReturn(false);

        mMediator.resetWithListOfTabs(null, null, false);
        mMediator.resetWithListOfTabs(List.of(mTab1, mTab2), null, true);

        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(true);
        when(mTab1.isClosing()).thenReturn(false);
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(List.of(tab3));

        assertEquals(TAB1_ID, mModelList.get(0).model.get(TabProperties.TAB_ID));
        assertEquals(1, mModelList.indexFromTabId(TAB1_ID));

        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(mTab1);

        // Header should survive and keep its original tab ID, while the child row is removed.
        assertTrue(TabProperties.isTabGroupHeader(mModelList.get(0).model));
        assertEquals(TAB1_ID, mModelList.get(0).model.get(TabProperties.TAB_ID));
        assertEquals(TabModel.INVALID_TAB_INDEX, mModelList.indexFromTabId(TAB1_ID));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.DATA_SHARING})
    public void testIsTabGroup_TabSwitcher() {
        mMediator.setComponentIdForTesting(TabComponentId.GRID_TAB_SWITCHER);

        when(mTabGroupSyncFeaturesJniMock.isTabGroupSyncEnabled(mProfile)).thenReturn(true);

        List<Tab> tabs = new ArrayList<>();
        for (int i = 0; i < mTabModel.getCount(); i++) {
            tabs.add(mTabModel.getTabAt(i));
        }

        // Create tab group.
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> group1 = List.of(mTab1, tab3);
        createTabGroup(group1, TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(tabs, null, false);

        assertEquals(
                TabActionButtonType.OVERFLOW,
                mModelList.get(POSITION1).model.get(TabProperties.TAB_ACTION_BUTTON_DATA).type);
    }

    @Test
    public void isTabPinned_GroupedLayout() {
        mMediator.setComponentIdForTesting(TabComponentId.GRID_TAB_SWITCHER);

        List<Tab> tabsInModel = new ArrayList<>();
        for (int i = 0; i < mTabModel.getCount(); i++) {
            tabsInModel.add(mTabModel.getTabAt(i));
        }
        Tab tabToTest = tabsInModel.get(POSITION1);

        // Scenario 1: Tab is UNPINNED
        // Mock the tab at POSITION1 as unpinned.
        when(tabToTest.getIsPinned()).thenReturn(false);

        mMediator.resetWithListOfTabs(tabsInModel, null, false);

        assertEquals(
                TabActionButtonType.CLOSE,
                mModelList.get(POSITION1).model.get(TabProperties.TAB_ACTION_BUTTON_DATA).type);
        assertFalse(mModelList.get(POSITION1).model.get(TabProperties.IS_PINNED));

        // Scenario 2: Tab is PINNED
        // Mock the tab at POSITION1 as pinned.
        when(tabToTest.getIsPinned()).thenReturn(true);

        // Re-process the tabs. The mediator should pick up the changed pinned state.
        mMediator.resetWithListOfTabs(tabsInModel, null, false);

        assertEquals(
                TabActionButtonType.PIN,
                mModelList.get(POSITION1).model.get(TabProperties.TAB_ACTION_BUTTON_DATA).type);
        assertTrue(mModelList.get(POSITION1).model.get(TabProperties.IS_PINNED));
    }

    @Test
    public void onTabPinnedStateChanged_GroupedLayout() {
        mMediator.setComponentIdForTesting(TabComponentId.GRID_TAB_SWITCHER);

        List<Tab> tabsInModel = new ArrayList<>();
        for (int i = 0; i < mTabModel.getCount(); i++) {
            tabsInModel.add(mTabModel.getTabAt(i));
        }
        Tab tabToTest = tabsInModel.get(POSITION1);

        // Set initial state to unpinned.
        when(tabToTest.getIsPinned()).thenReturn(false);
        mMediator.resetWithListOfTabs(tabsInModel, null, false);
        assertFalse(mModelList.get(POSITION1).model.get(TabProperties.IS_PINNED));

        // Pin the tab and notify the observer.
        when(tabToTest.getIsPinned()).thenReturn(true);
        mTabObserverCaptor.getValue().onTabPinnedStateChanged(tabToTest, true);
        assertTrue(mModelList.get(POSITION1).model.get(TabProperties.IS_PINNED));
        assertEquals(
                TabActionButtonType.PIN,
                mModelList.get(POSITION1).model.get(TabProperties.TAB_ACTION_BUTTON_DATA).type);

        // Unpin the tab and notify the observer.
        when(tabToTest.getIsPinned()).thenReturn(false);
        mTabObserverCaptor.getValue().onTabPinnedStateChanged(tabToTest, false);
        assertFalse(mModelList.get(POSITION1).model.get(TabProperties.IS_PINNED));
        assertEquals(
                TabActionButtonType.CLOSE,
                mModelList.get(POSITION1).model.get(TabProperties.TAB_ACTION_BUTTON_DATA).type);
    }

    @Test
    public void onTabPinnedStateChanged_GroupedLayout_MovesTab() {
        mMediator.setComponentIdForTesting(TabComponentId.GRID_TAB_SWITCHER);

        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        when(mTab1.getIsPinned()).thenReturn(false);
        when(mTab2.getIsPinned()).thenReturn(false);
        when(tab3.getIsPinned()).thenReturn(false);

        when(mTabModel.getCount()).thenReturn(3);
        when(mTabModel.getTabAt(0)).thenReturn(mTab1);
        when(mTabModel.getTabAt(1)).thenReturn(mTab2);
        when(mTabModel.getTabAt(2)).thenReturn(tab3);
        when(mTabModel.iterator()).thenAnswer(_ -> List.of(mTab1, mTab2, tab3).iterator());

        when(mTabModel.indexOf(mTab1)).thenReturn(0);
        when(mTabModel.indexOf(mTab2)).thenReturn(1);
        when(mTabModel.indexOf(tab3)).thenReturn(2);

        List<Tab> tabsInModel = List.of(mTab1, mTab2, tab3);
        mMediator.resetWithListOfTabs(tabsInModel, null, false);
        assertEquals(TAB1_ID, mModelList.get(0).model.get(TabProperties.TAB_ID));
        assertEquals(TAB2_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));
        assertEquals(TAB3_ID, mModelList.get(2).model.get(TabProperties.TAB_ID));
        assertFalse(mModelList.get(1).model.get(TabProperties.IS_PINNED));

        // Pin mTab2. It should move to the front.
        when(mTab2.getIsPinned()).thenReturn(true);
        when(mTabModel.indexOf(mTab2)).thenReturn(0);
        when(mTabModel.indexOf(mTab1)).thenReturn(1);
        when(mTabModel.indexOf(tab3)).thenReturn(2);

        mTabObserverCaptor.getValue().onTabPinnedStateChanged(mTab2, true);

        // Verify mTab2 is now at the front and pinned.
        assertEquals(TAB2_ID, mModelList.get(0).model.get(TabProperties.TAB_ID));
        assertTrue(mModelList.get(0).model.get(TabProperties.IS_PINNED));
        assertEquals(TAB1_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));
        assertEquals(TAB3_ID, mModelList.get(2).model.get(TabProperties.TAB_ID));
        assertEquals(
                TabActionButtonType.PIN,
                mModelList.get(0).model.get(TabProperties.TAB_ACTION_BUTTON_DATA).type);

        // Pin mTab1. It should not move.
        when(mTab1.getIsPinned()).thenReturn(true);
        mockTabIndexes(mTab2, mTab1, tab3);

        mTabObserverCaptor.getValue().onTabPinnedStateChanged(mTab1, true);

        assertEquals(TAB2_ID, mModelList.get(0).model.get(TabProperties.TAB_ID));
        assertEquals(TAB1_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));
        assertTrue(mModelList.get(1).model.get(TabProperties.IS_PINNED));
        assertEquals(TAB3_ID, mModelList.get(2).model.get(TabProperties.TAB_ID));
        assertEquals(
                TabActionButtonType.PIN,
                mModelList.get(1).model.get(TabProperties.TAB_ACTION_BUTTON_DATA).type);

        // Unpin mTab2. It should return to its original position.
        when(mTab2.getIsPinned()).thenReturn(false);
        mockTabIndexes(mTab1, mTab2, tab3);

        mTabObserverCaptor.getValue().onTabPinnedStateChanged(mTab2, false);

        assertEquals(TAB1_ID, mModelList.get(0).model.get(TabProperties.TAB_ID));
        assertEquals(TAB2_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));
        assertFalse(mModelList.get(1).model.get(TabProperties.IS_PINNED));
        assertEquals(TAB3_ID, mModelList.get(2).model.get(TabProperties.TAB_ID));
        assertNotEquals(
                TabActionButtonType.PIN,
                mModelList.get(1).model.get(TabProperties.TAB_ACTION_BUTTON_DATA).type);
    }

    @Test
    public void onTabPinnedStateChanged_GroupedLayout_MovesTab_OutOfBounds() {
        mMediator.setComponentIdForTesting(TabComponentId.GRID_TAB_SWITCHER);

        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        // Start with tab1 pinned, others not.
        when(mTab1.getIsPinned()).thenReturn(true);
        when(mTab2.getIsPinned()).thenReturn(false);
        when(tab3.getIsPinned()).thenReturn(false);

        // TabModel has all 3 tabs, with pinned tab first.
        mockTabIndexes(mTab1, mTab2, tab3);
        when(mTabModel.iterator()).thenAnswer(_ -> List.of(mTab1, mTab2, tab3).iterator());

        // TabListModel only has the first two.
        List<Tab> tabsInModel = List.of(mTab1, mTab2);
        mMediator.resetWithListOfTabs(tabsInModel, null, false);
        assertEquals(2, mModelList.size());
        assertEquals(TAB1_ID, mModelList.get(0).model.get(TabProperties.TAB_ID));
        assertEquals(TAB2_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));
        assertTrue(mModelList.get(0).model.get(TabProperties.IS_PINNED));

        // Now, unpin tab1. After this, its position in TabModel will be at the end of the
        // unpinned tabs. With tab2 and tab3 unpinned, and assuming stable sort, tab1 will go
        // after tab3. Let's say the new order is [tab2, tab3, tab1].
        when(mTab1.getIsPinned()).thenReturn(false);
        mockTabIndexes(mTab2, tab3, mTab1);

        // Trigger the observer.
        mTabObserverCaptor.getValue().onTabPinnedStateChanged(mTab1, false);

        // `index` of tab1 in model is 0.
        // `indexOf` tab1 in TabModel is 2.
        // `indexOfNthTabCard(2)` on a model with 2 tabs returns 2.
        // This would call move(0, 2) on a list of size 2, which would crash.
        // With the fix, it should call move(0, 1). The list should become [tab2, tab1].
        assertEquals(2, mModelList.size());
        assertEquals(TAB2_ID, mModelList.get(0).model.get(TabProperties.TAB_ID));
        assertEquals(TAB1_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));
        assertFalse(mModelList.get(1).model.get(TabProperties.IS_PINNED));
    }

    @Test
    public void onTabPinnedStateChanged_NestedLayout_PinTab() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);
        mMediator.initWithNative(mProfile);
        mMediator.resetWithListOfTabs(null, null, false);

        // Setup mTab2 as pinned, mTab1 as regular.
        when(mTab2.getIsPinned()).thenReturn(true);
        when(mTab1.getIsPinned()).thenReturn(false);

        mockTabIndexes(mTab2, mTab1);

        mMediator.resetWithListOfTabs(List.of(mTab2, mTab1), null, false);

        // List contains: [0] Pinned Tab 2, [1] Regular Tab 1.
        assertEquals(2, mModelList.size());
        assertEquals(TAB2_ID, mModelList.get(0).model.get(TabProperties.TAB_ID));

        // Pin mTab1.
        when(mTab1.getIsPinned()).thenReturn(true);

        // Mock observer callback.
        mTabObserverCaptor.getValue().onTabPinnedStateChanged(mTab1, true);

        // Verifies that both are now marked as pinned, mTab1 stays at index 1 (after mTab2).
        assertTrue(mModelList.get(0).model.get(TabProperties.IS_PINNED));
        assertTrue(mModelList.get(1).model.get(TabProperties.IS_PINNED));
        assertEquals(TAB1_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));
    }

    @Test
    public void onTabPinnedStateChanged_NestedLayout_UnpinTab() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);
        mMediator.initWithNative(mProfile);
        mMediator.resetWithListOfTabs(null, null, false);

        // Initially, both mTab1 and mTab2 are pinned.
        when(mTab1.getIsPinned()).thenReturn(true);
        when(mTab2.getIsPinned()).thenReturn(true);

        mockTabIndexes(mTab1, mTab2);

        // Reset list with both pinned.
        mMediator.resetWithListOfTabs(List.of(mTab1, mTab2), null, false);

        // List contains: [0] Pinned Tab 1, [1] Pinned Tab 2.
        assertEquals(2, mModelList.size());
        assertEquals(TAB1_ID, mModelList.get(0).model.get(TabProperties.TAB_ID));
        assertEquals(TAB2_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));

        // Unpin mTab1.
        when(mTab1.getIsPinned()).thenReturn(false);

        mockTabIndexes(mTab2, mTab1);

        mTabObserverCaptor.getValue().onTabPinnedStateChanged(mTab1, false);

        // Verifies that unpinned mTab1 moved to the regular section (index 1).
        assertEquals(TAB2_ID, mModelList.get(0).model.get(TabProperties.TAB_ID));
        assertEquals(TAB1_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));
        assertFalse(mModelList.get(1).model.get(TabProperties.IS_PINNED));
    }

    @Test
    public void onTabPinnedStateChanged_NestedLayout_UnpinTab_DetachedPropertyUpdate() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);
        mMediator.initWithNative(mProfile);
        mMediator.resetWithListOfTabs(null, null, false);

        // Initially, both mTab1 and mTab2 are pinned.
        when(mTab1.getIsPinned()).thenReturn(true);
        when(mTab2.getIsPinned()).thenReturn(true);

        mockTabIndexes(mTab1, mTab2);

        // Reset list with both pinned.
        mMediator.resetWithListOfTabs(List.of(mTab1, mTab2), null, false);

        // List contains: [0] Pinned Tab 1, [1] Pinned Tab 2.
        assertEquals(2, mModelList.size());
        PropertyModel model1 = mModelList.get(0).model;

        // Unpin mTab1.
        when(mTab1.getIsPinned()).thenReturn(false);

        mockTabIndexes(mTab2, mTab1);

        mModelList.addObserver(mListObserver);
        model1.addObserver(mPropertyObserver);

        mTabObserverCaptor.getValue().onTabPinnedStateChanged(mTab1, false);

        // Verifies the exact sequence to prevent temporary layout shifts:
        // 1. Pinned tab 1 is removed from mModelList.
        // 2. Its IS_PINNED property is updated while detached.
        // 3. It is added back to mModelList at the final position.
        InOrder inOrder = Mockito.inOrder(mListObserver, mPropertyObserver);
        inOrder.verify(mListObserver).onItemRangeRemoved(eq(mModelList), eq(0), eq(1));
        inOrder.verify(mPropertyObserver)
                .onPropertyChanged(eq(model1), eq(TabProperties.IS_PINNED));
        inOrder.verify(mListObserver).onItemRangeInserted(eq(mModelList), eq(1), eq(1));
    }

    @Test
    public void onTabPinnedStateChanged_NestedLayout_UnpinToGroup() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);
        mMediator.initWithNative(mProfile);

        // Setup mTab1 as pinned.
        when(mTab1.getIsPinned()).thenReturn(true);
        when(mTab1.getTabGroupId()).thenReturn(null);

        // Setup mTab2 and tab3 as an expanded group.
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        TabGroupId tabGroupId = TabGroupId.generateNew();
        createTabGroup(List.of(mTab2, tab3), tabGroupId);
        when(mTab2.getIsPinned()).thenReturn(false);
        when(tab3.getIsPinned()).thenReturn(false);
        when(mTabModel.getTabGroupCollapsed(tabGroupId)).thenReturn(false);
        when(mTabModel.getTabsInGroup(tabGroupId)).thenReturn(List.of(mTab2, tab3));

        mockTabIndexes(mTab1, mTab2, tab3);

        mMediator.resetWithListOfTabs(null, null, false);
        mMediator.resetWithListOfTabs(List.of(mTab1, mTab2), null, false);

        // Initial UI: [0] Tab 1, [1] Group Header, [2] Tab 2, [3] Tab 3.
        assertEquals(4, mModelList.size());
        assertEquals(TAB1_ID, mModelList.get(0).model.get(TabProperties.TAB_ID));
        assertEquals(CardProperties.ModelType.TAB_GROUP, mModelList.get(1).model.get(CARD_TYPE));

        // Backend unpins mTab1 (moves it to unpinned boundary, backend index 0).
        when(mTab1.getIsPinned()).thenReturn(false);
        mockTabIndexes(mTab1, mTab2, tab3);
        mTabObserverCaptor.getValue().onTabPinnedStateChanged(mTab1, false);

        // UI after unpinning but before grouping should move mTab1 to the unpinned boundary.
        assertEquals(4, mModelList.size());
        assertEquals(TAB1_ID, mModelList.get(0).model.get(TabProperties.TAB_ID));
        assertEquals(CardProperties.ModelType.TAB_GROUP, mModelList.get(1).model.get(CARD_TYPE));

        // Backend merges mTab1 into the group.
        when(mTab1.getTabGroupId()).thenReturn(tabGroupId);
        when(mTabModel.getRelatedTabList(TAB2_ID)).thenReturn(List.of(mTab2, tab3, mTab1));
        mockTabIndexes(mTab2, tab3, mTab1);

        // Observer: didMergeTabToGroup fires second (when moving into the group)
        mTabGroupObserverCaptor.getValue().didMergeTabToGroup(mTab1, /* isDestinationTab= */ false);

        // UI after merge should be: [0] Group Header, [1] Tab 2, [2] Tab 3, [3] Tab 1
        assertEquals(4, mModelList.size());
        assertEquals(CardProperties.ModelType.TAB_GROUP, mModelList.get(0).model.get(CARD_TYPE));
        assertEquals(TAB2_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));
        assertEquals(TAB3_ID, mModelList.get(2).model.get(TabProperties.TAB_ID));
        assertEquals(TAB1_ID, mModelList.get(3).model.get(TabProperties.TAB_ID));
    }

    @Test
    public void onTabPinnedStateChanged_NestedLayout_PinGroupedTab() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);
        mMediator.initWithNative(mProfile);

        // Setup mTab1 and mTab2 as an expanded group.
        TabGroupId tabGroupId = TabGroupId.generateNew();
        createTabGroup(List.of(mTab1, mTab2), tabGroupId);
        when(mTab1.getIsPinned()).thenReturn(false);
        when(mTab2.getIsPinned()).thenReturn(false);
        when(mTabModel.getTabGroupCollapsed(tabGroupId)).thenReturn(false);
        when(mTabModel.getTabsInGroup(tabGroupId)).thenReturn(List.of(mTab1, mTab2));

        mockTabIndexes(mTab1, mTab2);

        mMediator.resetWithListOfTabs(null, null, false);
        mMediator.resetWithListOfTabs(List.of(mTab1), null, false);

        // Initial UI: [0] Group Header, [1] Tab 1, [2] Tab 2.
        assertEquals(3, mModelList.size());
        assertEquals(CardProperties.ModelType.TAB_GROUP, mModelList.get(0).model.get(CARD_TYPE));
        assertEquals(TAB1_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));
        assertEquals(TAB2_ID, mModelList.get(2).model.get(TabProperties.TAB_ID));

        // Move out of group and pin.
        when(mTab2.getTabGroupId()).thenReturn(null);
        when(mTab2.getIsPinned()).thenReturn(true);
        when(mTabModel.getRelatedTabList(TAB1_ID)).thenReturn(List.of(mTab1));
        mockTabIndexes(mTab2, mTab1);

        mTabGroupObserverCaptor.getValue().didMoveTabOutOfGroup(mTab2, TAB_GROUP_ID);

        // UI after move out: [0] Tab 2 (pinned), [1] Group Header, [2] Tab 1.
        assertEquals(3, mModelList.size());
        assertEquals(TAB2_ID, mModelList.get(0).model.get(TabProperties.TAB_ID));
        assertEquals(CardProperties.ModelType.TAB_GROUP, mModelList.get(1).model.get(CARD_TYPE));
        assertEquals(TAB1_ID, mModelList.get(2).model.get(TabProperties.TAB_ID));

        mTabObserverCaptor.getValue().onTabPinnedStateChanged(mTab2, true);

        // UI should now have Tab 2 at the top in the pinned section.
        assertEquals(3, mModelList.size());
        assertEquals(TAB2_ID, mModelList.get(0).model.get(TabProperties.TAB_ID)); // Pinned
        assertEquals(CardProperties.ModelType.TAB_GROUP, mModelList.get(1).model.get(CARD_TYPE));
        assertEquals(TAB1_ID, mModelList.get(2).model.get(TabProperties.TAB_ID));
    }

    @Test
    public void testOnMenuItemClickedCallback_CloseGroupInTabSwitcher_NullListViewTouchTracker() {
        testOnMenuItemClickedCallback_CloseOrDeleteGroupInTabSwitcher(
                R.id.close_tab_group,
                /* listViewTouchTracker= */ null,
                /* shouldAllowUndo= */ true,
                /* shouldHideTabGroups= */ true);
    }

    @Test
    public void testOnMenuItemClickedCallback_CloseGroupInTabSwitcher_ClickWithTouch() {
        long downMotionTime = SystemClock.uptimeMillis();
        FakeListViewTouchTracker listViewTouchTracker = new FakeListViewTouchTracker();
        listViewTouchTracker.setLastSingleTapUpInfo(
                MotionEventTestUtils.createTouchMotionInfo(
                        downMotionTime,
                        /* eventTime= */ downMotionTime + 50,
                        MotionEvent.ACTION_UP));

        testOnMenuItemClickedCallback_CloseOrDeleteGroupInTabSwitcher(
                R.id.close_tab_group,
                listViewTouchTracker,
                /* shouldAllowUndo= */ true,
                /* shouldHideTabGroups= */ true);
    }

    @Test
    public void testOnMenuItemClickedCallback_CloseGroupInTabSwitcher_ClickWithMouse() {
        long downMotionTime = SystemClock.uptimeMillis();
        FakeListViewTouchTracker listViewTouchTracker = new FakeListViewTouchTracker();
        listViewTouchTracker.setLastSingleTapUpInfo(
                MotionEventTestUtils.createMouseMotionInfo(
                        downMotionTime,
                        /* eventTime= */ downMotionTime + 50,
                        MotionEvent.ACTION_UP));

        testOnMenuItemClickedCallback_CloseOrDeleteGroupInTabSwitcher(
                R.id.close_tab_group,
                listViewTouchTracker,
                /* shouldAllowUndo= */ false,
                /* shouldHideTabGroups= */ true);
    }

    @Test
    public void testOnMenuItemClickedCallback_DeleteGroupInTabSwitcher_NullListViewTouchTracker() {
        testOnMenuItemClickedCallback_CloseOrDeleteGroupInTabSwitcher(
                R.id.delete_tab_group,
                /* listViewTouchTracker= */ null,
                /* shouldAllowUndo= */ true,
                /* shouldHideTabGroups= */ false);
    }

    @Test
    public void testOnMenuItemClickedCallback_DeleteGroupInTabSwitcher_ClickWithTouch() {
        long downMotionTime = SystemClock.uptimeMillis();
        FakeListViewTouchTracker listViewTouchTracker = new FakeListViewTouchTracker();
        listViewTouchTracker.setLastSingleTapUpInfo(
                MotionEventTestUtils.createTouchMotionInfo(
                        downMotionTime,
                        /* eventTime= */ downMotionTime + 50,
                        MotionEvent.ACTION_UP));

        testOnMenuItemClickedCallback_CloseOrDeleteGroupInTabSwitcher(
                R.id.delete_tab_group,
                listViewTouchTracker,
                /* shouldAllowUndo= */ true,
                /* shouldHideTabGroups= */ false);
    }

    @Test
    public void testOnMenuItemClickedCallback_DeleteGroupInTabSwitcher_ClickWithMouse() {
        long downMotionTime = SystemClock.uptimeMillis();
        FakeListViewTouchTracker listViewTouchTracker = new FakeListViewTouchTracker();
        listViewTouchTracker.setLastSingleTapUpInfo(
                MotionEventTestUtils.createMouseMotionInfo(
                        downMotionTime,
                        /* eventTime= */ downMotionTime + 50,
                        MotionEvent.ACTION_UP));

        testOnMenuItemClickedCallback_CloseOrDeleteGroupInTabSwitcher(
                R.id.delete_tab_group,
                listViewTouchTracker,
                /* shouldAllowUndo= */ false,
                /* shouldHideTabGroups= */ false);
    }

    @Test
    public void testOnMenuItemClickedCallback_UngroupInTabSwitcher_IncognitoNoShow() {
        mCurrentTabModelSupplier.set(mIncognitoTabModel);
        when(mIncognitoTabModel.isIncognito()).thenReturn(true);

        List<Tab> tabs = new ArrayList<>();
        for (int i = 0; i < mIncognitoTabModel.getCount(); i++) {
            tabs.add(mIncognitoTabModel.getTabAt(i));
        }

        // Create tab group.
        List<Tab> group1 = List.of(mTab1, mTab2);
        createTabGroup(group1, TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(tabs, null, false);

        // Assert that the callback performs as expected.
        assertNotNull(mModelList.get(POSITION1).model.get(TabProperties.TAB_ACTION_BUTTON_DATA));
        when(mIncognitoTabModel.getTabAt(0)).thenReturn(mTab1);
        when(mIncognitoTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(tabs);
        when(mIncognitoTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(true);
        mMediator.onTabGroupMenuItemClicked(
                R.id.ungroup_tab,
                TAB_GROUP_ID,
                /* collaborationId= */ null,
                /* listViewTouchTracker= */ null);
        verify(mIncognitoTabUngrouper)
                .ungroupTabGroup(TAB_GROUP_ID, /* trailing= */ false, /* allowDialog= */ true);
    }

    @Test
    public void testOnMenuItemClickedCallback_DeleteGroupInTabSwitcher_Incognito() {
        mCurrentTabModelSupplier.set(mIncognitoTabModel);
        when(mIncognitoTabModel.isIncognito()).thenReturn(true);

        List<Tab> tabs = new ArrayList<>();
        for (int i = 0; i < mIncognitoTabModel.getCount(); i++) {
            tabs.add(mIncognitoTabModel.getTabAt(i));
        }

        // Create tab group.
        List<Tab> group1 = List.of(mTab1, mTab2);
        createTabGroup(group1, TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(tabs, null, false);

        // Assert that the callback performs as expected.
        assertNotNull(mModelList.get(POSITION1).model.get(TabProperties.TAB_ACTION_BUTTON_DATA));
        when(mIncognitoTabModel.getTabAt(0)).thenReturn(mTab1);
        when(mIncognitoTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(tabs);
        when(mIncognitoTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(true);
        mMediator.onTabGroupMenuItemClicked(
                R.id.delete_tab_group,
                TAB_GROUP_ID,
                /* collaborationId= */ null,
                /* listViewTouchTracker= */ null);
        verify(mIncognitoTabRemover)
                .closeTabs(
                        eq(
                                TabClosureParams.forCloseTabGroup(mIncognitoTabModel, TAB_GROUP_ID)
                                        .allowUndo(true)
                                        .hideTabGroups(false)
                                        .build()),
                        /* allowDialog= */ eq(true),
                        any());
    }

    @Test
    public void testOnMenuItemClickedCallback_ShareGroupInTabSwitcher() {
        verifyShareOrManageMenuItemClicked(
                R.id.share_group,
                /* collaborationId= */ null,
                "TabGroupItemMenu.ShareGroup",
                "TabGroupItemMenu.ManageSharing");
    }

    @Test
    public void testOnMenuItemClickedCallback_ManageSharingInTabSwitcher() {
        verifyShareOrManageMenuItemClicked(
                R.id.manage_sharing,
                "collaboration_id",
                "TabGroupItemMenu.ManageSharing",
                "TabGroupItemMenu.ShareGroup");
    }

    private void verifyShareOrManageMenuItemClicked(
            @IdRes int menuId,
            @Nullable String collaborationId,
            String expectedAction,
            String unexpectedAction) {
        List<Tab> tabs = new ArrayList<>();
        for (int i = 0; i < mTabModel.getCount(); i++) {
            tabs.add(mTabModel.getTabAt(i));
        }

        // Create tab group.
        List<Tab> group1 = List.of(mTab1);
        createTabGroup(group1, TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(tabs, /* tabGroupSyncIds= */ null, /* quickMode= */ false);

        // Assert that the callback performs as expected.
        assertNotNull(mModelList.get(POSITION1).model.get(TabProperties.TAB_ACTION_BUTTON_DATA));
        UserActionTester userActionTester = new UserActionTester();
        try {
            mMediator.onTabGroupMenuItemClicked(
                    menuId, TAB_GROUP_ID, collaborationId, /* listViewTouchTracker= */ null);
            verify(mDataSharingTabManager)
                    .createOrManageFlow(
                            any(),
                            eq(
                                    CollaborationServiceShareOrManageEntryPoint
                                            .TAB_GROUP_ITEM_MENU_SHARE),
                            eq(null));
            assertEquals(1, userActionTester.getActionCount(expectedAction));
            assertEquals(0, userActionTester.getActionCount(unexpectedAction));
        } finally {
            userActionTester.tearDown();
        }
    }

    @Test
    public void testOnMenuItemClickedCallback_CloseGroupInTabSwitcher_SingleTabGroup() {
        List<Tab> tabs = new ArrayList<>();
        for (int i = 0; i < mTabModel.getCount(); i++) {
            tabs.add(mTabModel.getTabAt(i));
        }

        // Create tab group.
        List<Tab> group1 = List.of(mTab1);
        createTabGroup(group1, TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(tabs, null, false);

        // Assert that the callback performs as expected.
        assertNotNull(mModelList.get(POSITION1).model.get(TabProperties.TAB_ACTION_BUTTON_DATA));
        when(mTabModel.getTabAt(0)).thenReturn(mTab1);
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(tabs);
        mMediator.onTabGroupMenuItemClicked(
                R.id.close_tab_group,
                TAB_GROUP_ID,
                /* collaborationId= */ null,
                /* listViewTouchTracker= */ null);
        verify(mTabRemover)
                .closeTabs(
                        eq(
                                TabClosureParams.forCloseTabGroup(mTabModel, TAB_GROUP_ID)
                                        .allowUndo(true)
                                        .hideTabGroups(true)
                                        .build()),
                        /* allowDialog= */ eq(true),
                        any());
    }

    @Test
    public void testOnTabGroupMenuItemClicked_GroupDoesNotExist() {
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(false);

        mMediator.onTabGroupMenuItemClicked(
                R.id.edit_group_name,
                TAB_GROUP_ID,
                /* collaborationId= */ null,
                /* listViewTouchTracker= */ null);

        verifyNoInteractions(mModalDialogManager);
    }

    @Test
    public void testDataProvider_GroupMenuUngroup_UsesGroupOwnerTabModel() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(false);
        when(mIncognitoTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(true);
        when(mTabListDataProvider.getTabModelForTabGroupId(TAB_GROUP_ID))
                .thenReturn(mIncognitoTabModel);

        mMediator.onTabGroupMenuItemClicked(
                R.id.ungroup_tab,
                TAB_GROUP_ID,
                /* collaborationId= */ null,
                /* listViewTouchTracker= */ null);

        verify(mIncognitoTabUngrouper)
                .ungroupTabGroup(TAB_GROUP_ID, /* trailing= */ false, /* allowDialog= */ true);
        verifyNoInteractions(mTabUngrouper);
    }

    @Test
    public void testDataProvider_GroupMenuClose_UsesGroupOwnerTabModel() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(false);
        when(mTabListDataProvider.getTabModelForTabGroupId(TAB_GROUP_ID))
                .thenReturn(mIncognitoTabModel);
        when(mIncognitoTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(List.of(mTab1, mTab2));

        mMediator.onTabGroupMenuItemClicked(
                R.id.close_tab_group,
                TAB_GROUP_ID,
                /* collaborationId= */ null,
                /* listViewTouchTracker= */ null);

        verify(mIncognitoTabRemover)
                .closeTabs(
                        eq(
                                TabClosureParams.forCloseTabGroup(mIncognitoTabModel, TAB_GROUP_ID)
                                        .allowUndo(true)
                                        .hideTabGroups(true)
                                        .build()),
                        /* allowDialog= */ eq(true),
                        any());
        verifyNoInteractions(mTabRemover);
    }

    @Test
    public void testDataProvider_GroupMenuItemClicked_NoOwnerTabModel_DoesNothing() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        // The current TabModel holds the group, but the provider doesn't (e.g. after stop()).
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(true);

        mMediator.onTabGroupMenuItemClicked(
                R.id.ungroup_tab,
                TAB_GROUP_ID,
                /* collaborationId= */ null,
                /* listViewTouchTracker= */ null);

        verifyNoInteractions(mTabUngrouper);
    }

    @Test
    public void testQuickDeleteAnimationTabFiltering() {
        // Add five more tabs.
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        Tab tab4 = prepareTab(TAB4_ID, TAB4_TITLE, TAB4_URL);
        Tab tab5 = prepareTab(TAB5_ID, TAB5_TITLE, TAB5_URL);
        Tab tab6 = prepareTab(TAB6_ID, TAB6_TITLE, TAB6_URL);
        Tab tab7 = prepareTab(TAB7_ID, TAB7_TITLE, TAB7_URL);
        when(mTabModel.getTabAt(4)).thenReturn(tab7);

        // Mock that tab3 and tab4 are in the same group.
        List<Tab> groupTabs1 = List.of(tab3, tab4);
        createTabGroup(groupTabs1, TAB_GROUP_ID);

        TabGroupId otherGroupId = TabGroupId.generateNew();
        // Mock that tab5 and tab6 are in the same group.
        List<Tab> groupTabs2 = List.of(tab5, tab6);
        createTabGroup(groupTabs2, otherGroupId);

        Rect tab1Rect = new Rect();
        tab1Rect.bottom = 1;
        when(mTabListRecyclerView.getRectOfCurrentThumbnail(0)).thenReturn(tab1Rect);

        Rect tab2Rect = new Rect();
        tab2Rect.bottom = 1;
        when(mTabListRecyclerView.getRectOfCurrentThumbnail(1)).thenReturn(tab2Rect);

        Rect tab3Rect = new Rect();
        tab3Rect.bottom = 2;
        when(mTabListRecyclerView.getRectOfCurrentThumbnail(2)).thenReturn(tab3Rect);

        Rect tab5Rect = new Rect();
        tab5Rect.bottom = 2;
        when(mTabListRecyclerView.getRectOfCurrentThumbnail(3)).thenReturn(tab5Rect);

        // Mock tab7 is outside the screen view.
        when(mTabListRecyclerView.getRectOfCurrentThumbnail(4)).thenReturn(null);

        List<Tab> tabs = List.of(mTab1, mTab2, tab3, tab5, tab7);
        mMediator.resetWithListOfTabs(tabs, null, false);
        assertThat(mModelList.size(), equalTo(5));

        TreeMap<Integer, List<PropertyModel>> resultMap = new TreeMap<>();

        List<Tab> tabsToFade = List.of(mTab1, tab4, tab6, tab5, tab7);

        mMediator.getOrderOfTabsForQuickDeleteAnimation(
                mTabListRecyclerView, tabsToFade, resultMap);

        assertThat(resultMap.keySet(), contains(1, 2));

        // Tab 1 and group tab 5 & 6 should be filtered for animation.
        assertThat(resultMap.get(1), contains(mModelList.get(0).model));
        assertThat(resultMap.get(2), contains(mModelList.get(3).model));
        verify(mTabListRecyclerView).getRectOfCurrentThumbnail(3);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_TAB_UI_REFACTOR)
    public void testQuickDeleteAnimationTabFiltering_RefactorDisabled() {
        // Add five more tabs.
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        Tab tab4 = prepareTab(TAB4_ID, TAB4_TITLE, TAB4_URL);
        Tab tab5 = prepareTab(TAB5_ID, TAB5_TITLE, TAB5_URL);
        Tab tab6 = prepareTab(TAB6_ID, TAB6_TITLE, TAB6_URL);
        Tab tab7 = prepareTab(TAB7_ID, TAB7_TITLE, TAB7_URL);
        when(mTabModel.getTabAt(4)).thenReturn(tab7);

        // Mock that tab3 and tab4 are in the same group and group root id is TAB3_ID.
        List<Tab> groupTabs1 = List.of(tab3, tab4);
        createTabGroup(groupTabs1, TAB_GROUP_ID, 2);

        TabGroupId otherGroupId = TabGroupId.generateNew();
        // Mock that tab5 and tab6 are in the same group and group root id is TAB5_ID.
        List<Tab> groupTabs2 = List.of(tab5, tab6);
        createTabGroup(groupTabs2, otherGroupId, 3);

        mockRepresentativeTabs(mTab1, mTab2, tab3, tab5, tab7);

        Rect tab1Rect = new Rect();
        tab1Rect.bottom = 1;
        when(mTabListRecyclerView.getRectOfCurrentThumbnail(0)).thenReturn(tab1Rect);

        Rect tab2Rect = new Rect();
        tab2Rect.bottom = 1;
        when(mTabListRecyclerView.getRectOfCurrentThumbnail(1)).thenReturn(tab2Rect);

        Rect tab3Rect = new Rect();
        tab3Rect.bottom = 2;
        when(mTabListRecyclerView.getRectOfCurrentThumbnail(2)).thenReturn(tab3Rect);

        Rect tab5Rect = new Rect();
        tab5Rect.bottom = 2;
        when(mTabListRecyclerView.getRectOfCurrentThumbnail(3)).thenReturn(tab5Rect);

        // Mock tab7 is outside the screen view.
        when(mTabListRecyclerView.getRectOfCurrentThumbnail(4)).thenReturn(null);

        List<Tab> tabs = List.of(mTab1, mTab2, tab3, tab5, tab7);
        mMediator.resetWithListOfTabs(tabs, null, false);
        assertThat(mModelList.size(), equalTo(5));

        TreeMap<Integer, List<PropertyModel>> resultMap = new TreeMap<>();

        List<Tab> tabsToFade = List.of(mTab1, tab4, tab5, tab6, tab7);

        mMediator.getOrderOfTabsForQuickDeleteAnimation(
                mTabListRecyclerView, tabsToFade, resultMap);

        assertThat(resultMap.keySet(), contains(1, 2));

        // Tab 1 and group tab 5 & 6 should be filtered for animation.
        assertThat(resultMap.get(1), contains(mModelList.get(0).model));
        assertThat(resultMap.get(2), contains(mModelList.get(3).model));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_TAB_UI_REFACTOR)
    public void testQuickDeleteAnimationTabFiltering_nullGroupRepresentativeTab() {
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> groupTabs1 = List.of(tab3);
        createTabGroup(groupTabs1, TAB_GROUP_ID, 2);

        when(mTabModel.representativeIndexOf(tab3)).thenReturn(2);
        when(mTabModel.getRepresentativeTabAt(2)).thenReturn(null);

        mockRepresentativeTabs(mTab1, mTab2);
        List<Tab> tabs = List.of(mTab1, mTab2);
        mMediator.resetWithListOfTabs(tabs, null, false);

        TreeMap<Integer, List<PropertyModel>> resultMap = new TreeMap<>();
        List<Tab> tabsToFade = List.of(tab3);

        // Should not crash when getRepresentativeTabAt returns null.
        mMediator.getOrderOfTabsForQuickDeleteAnimation(
                mTabListRecyclerView, tabsToFade, resultMap);
        assertTrue(resultMap.isEmpty());
    }

    @Test
    public void setTabActionState_UnbindsPropertiesCorrectly() {
        when(mSelectionDelegate.isItemSelected(ITEM1_ID)).thenReturn(true);
        when(mSelectionDelegate.isItemSelected(ITEM2_ID)).thenReturn(false);
        when(mSelectionDelegate.isItemSelected(ITEM3_ID)).thenReturn(false);
        mMediator =
                new MediatorBuilder()
                        .setTabListItemOnClickListenerProvider(null)
                        .setUndoBarExplicitTrigger(null)
                        .build();
        mMediator.registerOrientationListener(mGridLayoutManager);
        mMediator.initWithNative(mProfile);
        initAndAssertAllProperties();

        // Unique sets of keys for each of SELECTABLE/CLOSABLE.
        ArrayList<PropertyKey> uniqueClosableKeys =
                new ArrayList<>(List.of(TAB_GRID_CLOSABLE_KEYS));
        uniqueClosableKeys.removeAll(List.of(TAB_GRID_SELECTABLE_KEYS));

        // The test starts in the CLOSABLE state.
        PropertyModel model = mModelList.get(0).model;
        // Intitially, the CLOSABLE properties should be set and the SELECTABLE properties should
        // be unset.
        Collection<PropertyKey> setProps = model.getAllSetProperties();
        assertEquals(TabActionState.CLOSABLE, model.get(TabProperties.TAB_ACTION_STATE));
        assertThat(setProps, hasItems(TAB_GRID_CLOSABLE_KEYS));

        // After the TabActionState is changed to SELECTABLE, the CLOSABLE state properties should
        // still be present but unbound.
        mMediator.setTabActionState(TabActionState.SELECTABLE);
        setProps = model.getAllSetProperties();
        assertEquals(TabActionState.SELECTABLE, model.get(TabProperties.TAB_ACTION_STATE));
        assertThat(setProps, hasItems(TAB_GRID_CLOSABLE_KEYS));
        assertThat(setProps, hasItems(TAB_GRID_SELECTABLE_KEYS));
        assertAllUnset(model, uniqueClosableKeys);

        // Switching back to CLOSABLE will unbind the SELECTABLE properties, but they will still be
        // present.
        mMediator.setTabActionState(TabActionState.CLOSABLE);
        setProps = model.getAllSetProperties();
        assertEquals(TabActionState.CLOSABLE, model.get(TabProperties.TAB_ACTION_STATE));
        assertThat(setProps, hasItems(TAB_GRID_CLOSABLE_KEYS));
        assertThat(setProps, hasItems(TAB_GRID_SELECTABLE_KEYS));
    }

    @Test
    public void testUnsetShrinkCloseAnimation_DidNotClose() {
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, newTab);
        createTabGroup(tabs, TAB_GROUP_ID);

        mMediator.resetWithListOfTabs(tabs, null, false);

        mModelList.get(0).model.set(TabProperties.USE_SHRINK_CLOSE_ANIMATION, true);
        mMediator.getOnMaybeTabClosedCallback(TAB1_ID).onResult(false);
        assertFalse(mModelList.get(0).model.get(TabProperties.USE_SHRINK_CLOSE_ANIMATION));
    }

    @Test
    public void testUnsetShrinkCloseAnimation_DidClose_NoModels() {
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, newTab);
        createTabGroup(tabs, TAB_GROUP_ID);

        mMediator.resetWithListOfTabs(tabs, null, false);

        mModelList.get(0).model.set(TabProperties.USE_SHRINK_CLOSE_ANIMATION, true);

        var callback = mMediator.getOnMaybeTabClosedCallback(TAB1_ID);

        mMediator.resetWithListOfTabs(null, null, false);

        callback.onResult(true);

        assertEquals(0, mModelList.size());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_TAB_UI_REFACTOR)
    public void testUnsetShrinkCloseAnimation_DidClose_Tab1Closed_featureDisabled() {
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, newTab);
        createTabGroup(tabs, TAB_GROUP_ID);
        mockRepresentativeTabs(mTab1, newTab);

        mMediator.resetWithListOfTabs(tabs, null, false);

        mModelList.get(0).model.set(TabProperties.USE_SHRINK_CLOSE_ANIMATION, true);
        var callback = mMediator.getOnMaybeTabClosedCallback(TAB1_ID);

        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(mTab1);

        callback.onResult(true);
        assertFalse(mModelList.get(0).model.get(TabProperties.USE_SHRINK_CLOSE_ANIMATION));
    }

    @Test
    public void testUnsetShrinkCloseAnimation_DidClose_Tab1Closed() {
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, newTab);
        createTabGroup(tabs, TAB_GROUP_ID);

        mMediator.resetWithListOfTabs(tabs, null, false);

        PropertyModel model = mModelList.get(0).model;
        model.set(CARD_TYPE, TAB_GROUP);
        model.set(TabProperties.TAB_GROUP_HEADER_ID, TAB_GROUP_ID);
        model.set(TabProperties.USE_SHRINK_CLOSE_ANIMATION, true);

        var callback = mMediator.getOnMaybeTabClosedCallback(TAB1_ID);

        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(mTab1);

        callback.onResult(true);
        assertFalse(mModelList.get(0).model.get(TabProperties.USE_SHRINK_CLOSE_ANIMATION));
    }

    @Test
    public void testUnsetShrinkCloseAnimation_DidClose_StandaloneTab() {
        mMediator.resetWithListOfTabs(
                List.of(mTab1), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mModelList.get(0).model.set(TabProperties.USE_SHRINK_CLOSE_ANIMATION, true);

        var callback = mMediator.getOnMaybeTabClosedCallback(TAB1_ID);

        callback.onResult(true);
        assertFalse(mModelList.get(0).model.get(TabProperties.USE_SHRINK_CLOSE_ANIMATION));
    }

    @Test
    public void testUnsetShrinkCloseAnimation_DidClose_FlatLayout_NoOp() {
        setUpTabListMediator(TabListMediatorType.TAB_GRID_DIALOG, TabListMode.GRID);
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, newTab);
        createTabGroup(tabs, TAB_GROUP_ID);

        mMediator.resetWithListOfTabs(tabs, null, false);

        mModelList.get(1).model.set(TabProperties.USE_SHRINK_CLOSE_ANIMATION, true);
        var callback = mMediator.getOnMaybeTabClosedCallback(TAB1_ID);

        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(mTab1);

        callback.onResult(true);
        // Sibling tab in FLAT layout should not be affected by group card defense.
        assertTrue(mModelList.get(0).model.get(TabProperties.USE_SHRINK_CLOSE_ANIMATION));
    }

    @Test
    public void testUnsetShrinkCloseAnimation_DidClose_TabsClosed() {
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, newTab);
        createTabGroup(tabs, TAB_GROUP_ID);

        mMediator.resetWithListOfTabs(tabs, null, false);

        mModelList.get(0).model.set(TabProperties.USE_SHRINK_CLOSE_ANIMATION, true);
        var callback = mMediator.getOnMaybeTabClosedCallback(TAB1_ID);

        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(false);
        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(mTab1);
        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(newTab);

        callback.onResult(true);

        assertEquals(0, mModelList.size());
    }

    @Test
    public void testUpdateTabStripNotificationBubble_hasUpdate() {
        // Setup the test such that the tab list is strip mode, with a tab group of 2 tabs.
        setUpTabListMediator(TabListMediatorType.TAB_STRIP, TabListMode.BOTTOM_STRIP);
        List<Tab> tabs = List.of(mTab1, mTab2);
        createTabGroup(tabs, TAB_GROUP_ID);

        mMediator.resetWithListOfTabs(tabs, null, false);

        assertFalse(mModelList.get(POSITION1).model.get(TabProperties.HAS_NOTIFICATION_BUBBLE));
        assertFalse(mModelList.get(POSITION2).model.get(TabProperties.HAS_NOTIFICATION_BUBBLE));

        // Only pass in updates for mTab1 and leaving mTab2 untouched.
        Set<Integer> tabIdsToBeUpdated = new HashSet<>();
        tabIdsToBeUpdated.add(mTab1.getId());
        mMediator.updateTabStripNotificationBubble(tabIdsToBeUpdated, true);

        assertTrue(mModelList.get(POSITION1).model.get(TabProperties.HAS_NOTIFICATION_BUBBLE));
        assertFalse(mModelList.get(POSITION2).model.get(TabProperties.HAS_NOTIFICATION_BUBBLE));
    }

    @Test
    public void testUpdateTabCardLabels() {
        Map<Integer, TabCardLabelData> dataMap = new HashMap<>();
        dataMap.put(TAB1_ID, mTabCardLabelData);

        mMediator.updateTabCardLabels(dataMap);

        assertEquals(
                mTabCardLabelData,
                mModelList.get(POSITION1).model.get(TabProperties.TAB_CARD_LABEL_DATA));
        assertNull(mModelList.get(POSITION2).model.get(TabProperties.TAB_CARD_LABEL_DATA));

        dataMap.replace(TAB1_ID, null);
        dataMap.put(TAB2_ID, mTabCardLabelData);

        mMediator.updateTabCardLabels(dataMap);

        assertNull(mModelList.get(POSITION1).model.get(TabProperties.TAB_CARD_LABEL_DATA));
        assertEquals(
                mTabCardLabelData,
                mModelList.get(POSITION2).model.get(TabProperties.TAB_CARD_LABEL_DATA));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.DATA_SHARING)
    public void testShareUpdateTabCardLabelsContentDescription() {
        when(mProfile.isOffTheRecord()).thenReturn(false);
        when(mTabGroupSyncFeaturesJniMock.isTabGroupSyncEnabled(mProfile)).thenReturn(true);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);

        // Setup a tab group with {tab2, tab3}.
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> group1 = List.of(mTab2, tab3);
        createTabGroup(group1, TAB_GROUP_ID);
        setupSyncedGroup(/* isShared= */ true);

        TabCardLabelData tabCardLabelData =
                new TabCardLabelData(
                        TabCardLabelType.ACTIVITY_UPDATE,
                        (_) -> "Test label",
                        /* asyncImageFactory= */ null,
                        (_) -> "Alice changed");

        Map<TabGroupId, TabCardLabelData> dataMap = new HashMap<>();
        dataMap.put(TAB_GROUP_ID, tabCardLabelData);

        mMediator.updateTabGroupCardLabels(dataMap);

        String targetString1 =
                "Expand shared tab group with 2 tabs, color Grey, with label Alice changed.";
        assertEquals(
                targetString1,
                mModelList
                        .get(POSITION2)
                        .model
                        .get(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext));

        mTabModel.setTabGroupTitle(TAB_GROUP_ID, CUSTOMIZED_DIALOG_TITLE1);
        String targetString2 =
                "Expand shared Cool Tabs tab group with 2 tabs, color Grey, with label Alice"
                        + " changed.";
        assertEquals(
                targetString2,
                mModelList
                        .get(POSITION2)
                        .model
                        .get(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext));

        dataMap.replace(TAB_GROUP_ID, null);
        mMediator.updateTabGroupCardLabels(dataMap);
        String targetString3 = "Expand shared Cool Tabs tab group with 2 tabs, color Grey.";
        assertEquals(
                targetString3,
                mModelList
                        .get(POSITION2)
                        .model
                        .get(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext));
    }

    @Test
    public void testObserversRemovedAfterHiding() {
        setUpTabListMediator(TabListMediatorType.TAB_SWITCHER, TabListMode.GRID);

        verify(mTabModel, times(1)).addObserver(mTabModelObserverCaptor.getValue());
        verify(mTabModel, times(1)).addTabGroupObserver(mTabGroupObserverCaptor.getValue());

        // Hide the GTS. The observers should be removed.
        mMediator.postHiding();
        verify(mTabModel).removeObserver(mTabModelObserverCaptor.getValue());
        verify(mTabModel).removeTabGroupObserver(mTabGroupObserverCaptor.getValue());
    }

    @Test
    public void testObserversRemovedOnPrepareHiding() {
        setUpTabListMediator(TabListMediatorType.TAB_SWITCHER, TabListMode.GRID);

        verify(mTabModel).addObserver(mTabModelObserverCaptor.getValue());
        verify(mTabModel).addTabGroupObserver(mTabGroupObserverCaptor.getValue());

        // Prepare hiding the GTS. The observers should be removed immediately.
        mMediator.prepareHiding();
        verify(mTabModel).removeObserver(mTabModelObserverCaptor.getValue());
        verify(mTabModel).removeTabGroupObserver(mTabGroupObserverCaptor.getValue());

        // Subsequent postHiding should safely no-op since observers are already detached.
        mMediator.postHiding();
        verify(mTabModel).removeObserver(mTabModelObserverCaptor.getValue());
        verify(mTabModel).removeTabGroupObserver(mTabGroupObserverCaptor.getValue());
    }

    @Test
    public void testQuickReturnAfterPrepareHiding_withNewTab_rebuildsModelList() {
        initAndAssertAllProperties();
        assertEquals(2, mModelList.size());

        // Prepare hiding (e.g. when opening a new tab from GTS).
        mMediator.prepareHiding();
        verify(mTabModel).removeObserver(mTabModelObserverCaptor.getValue());
        verify(mTabModel).removeTabGroupObserver(mTabGroupObserverCaptor.getValue());

        // Simulate quick-return (< 3s / before soft cleanup) with a new tab in TabModel.
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> updatedTabs = List.of(mTab1, mTab2, tab3);

        int tabModelObserverCount = mTabModelObserverCaptor.getAllValues().size();
        int tabGroupObserverCount = mTabGroupObserverCaptor.getAllValues().size();

        mMediator.resetWithListOfTabs(
                updatedTabs, /* tabGroupSyncIds= */ null, /* quickMode= */ false);

        // Observers should be re-attached.
        assertEquals(tabModelObserverCount + 1, mTabModelObserverCaptor.getAllValues().size());
        assertEquals(tabGroupObserverCount + 1, mTabGroupObserverCaptor.getAllValues().size());

        // Model list should be rebuilt with the new tab.
        assertEquals(3, mModelList.size());
        assertThat(mModelList.get(0).model.get(TabProperties.TAB_ID), equalTo(TAB1_ID));
        assertThat(mModelList.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB2_ID));
        assertThat(mModelList.get(2).model.get(TabProperties.TAB_ID), equalTo(TAB3_ID));
    }

    @Test
    public void testQuickReturnAfterPrepareHiding_withoutTabChange_updatesInPlace() {
        initAndAssertAllProperties();
        assertEquals(2, mModelList.size());

        // Prepare hiding.
        mMediator.prepareHiding();
        verify(mTabModel).removeObserver(mTabModelObserverCaptor.getValue());
        verify(mTabModel).removeTabGroupObserver(mTabGroupObserverCaptor.getValue());

        // Simulate quick-return (< 3s) where tab list is unchanged.
        List<Tab> tabs = List.of(mTab1, mTab2);
        int tabModelObserverCount = mTabModelObserverCaptor.getAllValues().size();
        int tabGroupObserverCount = mTabGroupObserverCaptor.getAllValues().size();

        mMediator.resetWithListOfTabs(tabs, /* tabGroupSyncIds= */ null, /* quickMode= */ false);

        // Observers should be re-attached.
        assertEquals(tabModelObserverCount + 1, mTabModelObserverCaptor.getAllValues().size());
        assertEquals(tabGroupObserverCount + 1, mTabGroupObserverCaptor.getAllValues().size());

        // Model list should remain updated in place without being rebuilt.
        assertEquals(2, mModelList.size());
        assertThat(mModelList.get(0).model.get(TabProperties.TAB_ID), equalTo(TAB1_ID));
        assertThat(mModelList.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB2_ID));
    }

    @Test
    public void testReopenAfterHiding_SingleTabGroupUngrouped_RemovesOnClose() {
        createTabGroup(List.of(mTab1), TAB_GROUP_ID);
        List<Tab> tabs = List.of(mTab1, mTab2);
        mMediator.resetWithListOfTabs(tabs, /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        PropertyModel originalModel = mModelList.get(0).model;
        assertEquals(TAB_GROUP, originalModel.get(CARD_TYPE));
        assertEquals(TAB_GROUP_ID, originalModel.get(TabProperties.TAB_GROUP_HEADER_ID));

        mMediator.prepareHiding();
        mMediator.softCleanup();

        // Ungroup the 1-tab group while GTS is hidden.
        when(mTab1.getTabGroupId()).thenReturn(null);
        when(mTabModel.isTabInTabGroup(mTab1)).thenReturn(false);
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(false);
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(Collections.emptyList());
        when(mTabModel.getRelatedTabList(TAB1_ID)).thenReturn(List.of(mTab1));

        mMediator.resetWithListOfTabs(tabs, /* tabGroupSyncIds= */ null, /* quickMode= */ false);

        assertEquals(2, mModelList.size());
        PropertyModel reopenedModel = mModelList.get(0).model;
        assertNotSame(originalModel, reopenedModel);
        assertEquals(TAB, reopenedModel.get(CARD_TYPE));
        assertNull(reopenedModel.get(TabProperties.TAB_GROUP_HEADER_ID));

        // Closing the ungrouped tab after detach removes its card instead of leaving a stale card.
        when(mTabModel.getTabById(TAB1_ID)).thenReturn(null);
        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(mTab1);
        assertEquals(1, mModelList.size());
        assertEquals(TAB2_ID, mModelList.get(0).model.get(TabProperties.TAB_ID));
    }

    @Test
    public void testReopenAfterPrepareHiding_TabMovedToDifferentGroup_UpdatesHeaderId() {
        createTabGroup(List.of(mTab1), TAB_GROUP_ID);
        List<Tab> tabs = List.of(mTab1, mTab2);
        mMediator.resetWithListOfTabs(tabs, /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        PropertyModel originalModel = mModelList.get(0).model;
        assertEquals(TAB_GROUP_ID, originalModel.get(TabProperties.TAB_GROUP_HEADER_ID));

        mMediator.prepareHiding();
        TabGroupId newTabGroupId = TabGroupId.generateNew();
        createTabGroup(List.of(mTab1), newTabGroupId);
        mMediator.resetWithListOfTabs(tabs, /* tabGroupSyncIds= */ null, /* quickMode= */ false);

        PropertyModel reopenedModel = mModelList.get(0).model;
        assertNotSame(originalModel, reopenedModel);
        assertEquals(TAB_GROUP, reopenedModel.get(CARD_TYPE));
        assertEquals(newTabGroupId, reopenedModel.get(TabProperties.TAB_GROUP_HEADER_ID));
    }

    @Test
    public void testGetSpanCount_OnXrDevice() {
        DeviceInfo.setIsXrForTesting(true);
        // Perform action and validate for compact width.
        assertEquals(
                TabListCoordinator.GRID_LAYOUT_SPAN_COUNT_MEDIUM,
                mMediator.getSpanCount(TabListCoordinator.MAX_SCREEN_WIDTH_COMPACT_DP - 1));
        // Perform action and validate for medium width.
        assertEquals(
                TabListCoordinator.GRID_LAYOUT_SPAN_COUNT_MEDIUM,
                mMediator.getSpanCount(TabListCoordinator.MAX_SCREEN_WIDTH_MEDIUM_DP - 1));
        // Perform action and validate for large width.
        assertEquals(
                TabListCoordinator.GRID_LAYOUT_SPAN_COUNT_MEDIUM,
                mMediator.getSpanCount(TabListCoordinator.MAX_SCREEN_WIDTH_MEDIUM_DP + 1));
    }

    @Test
    public void testAddSpecialItemToModelList_tabGroup() {
        mMediator.resetWithListOfTabs(null, null, false);

        when(mPropertyModel.get(CARD_TYPE)).thenReturn(TAB_GROUP);
        mMediator.addSpecialItemToModel(0, UiType.TAB_GROUP, mPropertyModel);

        assertFalse(mModelList.isEmpty());
        assertEquals(UiType.TAB_GROUP, mModelList.get(0).type);
    }

    @Test
    public void testResetWithListOfTabs_withArchivedTabGroupType() {
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, newTab);
        List<String> syncIds = List.of(SYNC_GROUP_ID1);
        mMediator.setDefaultGridCardSize(new Size(100, 200));
        mSavedTabGroup1.archivalTimeMs = System.currentTimeMillis();

        mMediator.resetWithListOfTabs(tabs, syncIds, false);

        // Assert that group types come before tabs and all properties are correct.
        assertEquals(ARCHIVED_TAB_GROUP, mModelList.get(0).model.get(CARD_TYPE));
        assertEquals(SYNC_GROUP_ID1, mModelList.get(0).model.get(TabProperties.TAB_GROUP_SYNC_ID));
        assertEquals(GROUP_TITLE, mModelList.get(0).model.get(TabProperties.TITLE));
        var provider = mModelList.get(0).model.get(TabProperties.TAB_GROUP_COLOR_VIEW_PROVIDER);
        assertNotNull(provider);
        assertEquals(TabGroupColorId.BLUE, provider.getTabGroupColorIdForTesting());
    }

    @Test
    public void testBindTabGroupActionButtonData_withArchivedTabGroupType() {
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, newTab);
        List<String> syncIds = List.of(SYNC_GROUP_ID1);
        mMediator.setDefaultGridCardSize(new Size(100, 200));

        // Ensure the group is archived.
        mSavedTabGroup1.archivalTimeMs = System.currentTimeMillis();

        mMediator.resetWithListOfTabs(tabs, syncIds, false);

        assertEquals(ARCHIVED_TAB_GROUP, mModelList.get(0).model.get(CARD_TYPE));
        assertNotNull(mModelList.get(0).model.get(TabProperties.TAB_ACTION_BUTTON_DATA));
        mModelList
                .get(0)
                .model
                .get(TabProperties.TAB_ACTION_BUTTON_DATA)
                .tabActionListener
                .run(
                        mItemView1,
                        mModelList.get(0).model.get(TabProperties.TAB_GROUP_SYNC_ID),
                        /* triggeringMotion= */ null);

        // Assert that the tab group has been removed from the model list and archive status reset.
        assertEquals(TAB, mModelList.get(0).model.get(CARD_TYPE));
        verify(mTabGroupSyncService).updateArchivalStatus(eq(SYNC_GROUP_ID1), eq(false));
        verify(mUndoBarExplicitTrigger).triggerSnackbarForSavedTabGroup(eq(SYNC_GROUP_ID1));
    }

    @Test
    public void testSingleTabClosure_ArchivedTab_ExplicitTriggerSnackbar() {
        mTabListConfig = new TabListConfig.Builder(TabListLayoutType.FLAT).build();

        mMediator =
                new MediatorBuilder()
                        .setTabListItemOnClickListenerProvider(null)
                        .setComponentId(TabComponentId.ARCHIVED_TABS_DIALOG)
                        .build();
        initAndAssertAllProperties();

        mModelList
                .get(1)
                .model
                .get(TabProperties.TAB_ACTION_BUTTON_DATA)
                .tabActionListener
                .run(
                        mItemView2,
                        mModelList.get(1).model.get(TabProperties.TAB_ID),
                        /* triggeringMotion= */ null);

        verify(mTabRemover)
                .closeTabs(
                        argThat(params -> params.tabs.get(0) == mTab2),
                        /* allowDialog= */ eq(true),
                        any());

        verify(mUndoBarExplicitTrigger).triggerSnackbarForTab(eq(mTab2));
    }

    @Test
    public void sendsOpenGroupSignalCorrectly_SavedTabGroupType() {
        List<Tab> tabs = List.of(mTab1);
        List<String> syncIds = List.of(SYNC_GROUP_ID1);
        mMediator.setDefaultGridCardSize(new Size(100, 200));

        mMediator.resetWithListOfTabs(tabs, syncIds, false);
        mModelList
                .get(0)
                .model
                .get(TabProperties.TAB_CLICK_LISTENER)
                .run(
                        mItemView1,
                        mModelList.get(0).model.get(TabProperties.TAB_GROUP_SYNC_ID),
                        /* triggeringMotion= */ null);

        verify(mOpenGroupActionListener)
                .run(mItemView1, SYNC_GROUP_ID1, /* triggeringMotion= */ null);
    }

    @Test
    public void setTabActionState_bindsTabGroupTypePropertiesCorrectly() {
        // Start off with a closable type but an actionable selection delegate.
        mMediator = new MediatorBuilder().setUndoBarExplicitTrigger(null).build();
        mMediator.registerOrientationListener(mGridLayoutManager);
        mMediator.initWithNative(mProfile);
        initAndAssertAllProperties();

        List<Tab> tabs = List.of(mTab1);
        List<String> syncIds = List.of(SYNC_GROUP_ID1);
        mMediator.setDefaultGridCardSize(new Size(100, 200));
        mSavedTabGroup1.archivalTimeMs = System.currentTimeMillis();

        // Assert that a tab group type is the first item in the list.
        mMediator.resetWithListOfTabs(tabs, syncIds, false);
        assertEquals(SYNC_GROUP_ID1, mModelList.get(0).model.get(TabProperties.TAB_GROUP_SYNC_ID));

        // Toggle the action state to selectable.
        mMediator.setTabActionState(TabActionState.SELECTABLE);
        assertNotNull(mModelList.get(0).model.get(TabProperties.TAB_ACTION_BUTTON_DATA));
        assertNotNull(mModelList.get(0).model.get(TabProperties.TAB_CLICK_LISTENER));
        assertNotNull(mModelList.get(0).model.get(TabProperties.TAB_LONG_CLICK_LISTENER));

        // Verify the selection properties and click listener logic.
        assertThat(mModelList.get(0).model.get(TabProperties.IS_SELECTED), equalTo(false));
        var userActionTester = new UserActionTester();
        try {
            mModelList
                    .get(0)
                    .model
                    .get(TabProperties.TAB_CLICK_LISTENER)
                    .run(
                            mItemView1,
                            mModelList.get(0).model.get(TabProperties.TAB_GROUP_SYNC_ID),
                            /* triggeringMotion= */ null);
            assertThat(mModelList.get(0).model.get(TabProperties.IS_SELECTED), equalTo(true));
            assertEquals(1, userActionTester.getActionCount("TabMultiSelectV2.TabSelected"));
            assertEquals(0, userActionTester.getActionCount("TabMultiSelectV2.TabUnselected"));

            mModelList
                    .get(0)
                    .model
                    .get(TabProperties.TAB_CLICK_LISTENER)
                    .run(
                            mItemView1,
                            mModelList.get(0).model.get(TabProperties.TAB_GROUP_SYNC_ID),
                            /* triggeringMotion= */ null);
            assertThat(mModelList.get(0).model.get(TabProperties.IS_SELECTED), equalTo(false));
            assertEquals(1, userActionTester.getActionCount("TabMultiSelectV2.TabSelected"));
            assertEquals(1, userActionTester.getActionCount("TabMultiSelectV2.TabUnselected"));
        } finally {
            userActionTester.tearDown();
        }
    }

    @Test
    public void removeListItem_TabGroup() {
        List<String> syncIds = List.of(SYNC_GROUP_ID1);
        mMediator.setDefaultGridCardSize(new Size(100, 200));
        mSavedTabGroup1.archivalTimeMs = System.currentTimeMillis();
        mMediator.resetWithListOfTabs(null, syncIds, false);

        assertEquals(1, mModelList.size());

        // Assert removing a tab type does nothing.
        mMediator.removeListItemFromModelList(UiType.TAB_GROUP, ITEM1_ID);
        assertEquals(1, mModelList.size());

        mMediator.removeListItemFromModelList(UiType.TAB_GROUP, ITEM4_ID);
        assertEquals(0, mModelList.size());
    }

    @Test
    public void testAlertState_TabAudible() {
        assertEquals(TabAlert.NONE, mModelList.get(0).model.get(TabProperties.ALERT_STATE));

        updateTabAlertState(mTab1, TabAlert.AUDIO_PLAYING);
        assertEquals(
                TabAlert.AUDIO_PLAYING, mModelList.get(0).model.get(TabProperties.ALERT_STATE));
    }

    @Test
    public void testAlertState_TabMuted() {
        assertEquals(TabAlert.NONE, mModelList.get(0).model.get(TabProperties.ALERT_STATE));

        updateTabAlertState(mTab1, TabAlert.AUDIO_PLAYING);
        assertEquals(
                TabAlert.AUDIO_PLAYING, mModelList.get(0).model.get(TabProperties.ALERT_STATE));

        updateTabAlertState(mTab1, TabAlert.AUDIO_MUTING);
        assertEquals(TabAlert.AUDIO_MUTING, mModelList.get(0).model.get(TabProperties.ALERT_STATE));
    }

    @Test
    public void testAlertState_TabNone() {
        updateTabAlertState(mTab1, TabAlert.AUDIO_PLAYING);
        assertEquals(
                TabAlert.AUDIO_PLAYING, mModelList.get(0).model.get(TabProperties.ALERT_STATE));

        updateTabAlertState(mTab1, TabAlert.NONE);
        assertEquals(TabAlert.NONE, mModelList.get(0).model.get(TabProperties.ALERT_STATE));
    }

    @Test
    public void testAlertState_TabRecording() {
        assertEquals(TabAlert.NONE, mModelList.get(0).model.get(TabProperties.ALERT_STATE));

        updateTabAlertState(mTab1, TabAlert.MEDIA_RECORDING);
        assertEquals(
                TabAlert.MEDIA_RECORDING, mModelList.get(0).model.get(TabProperties.ALERT_STATE));
    }

    @Test
    public void testAlertState_TabPiP() {
        assertEquals(TabAlert.NONE, mModelList.get(0).model.get(TabProperties.ALERT_STATE));

        updateTabAlertState(mTab1, TabAlert.PIP_PLAYING);
        assertEquals(TabAlert.PIP_PLAYING, mModelList.get(0).model.get(TabProperties.ALERT_STATE));
    }

    @Test
    public void testAlertState_TabGroup() {
        when(mTab1.getAlertState()).thenReturn(TabAlert.AUDIO_MUTING);
        when(mTab2.getAlertState()).thenReturn(TabAlert.AUDIO_PLAYING);

        List<Tab> tabs = List.of(mTab1, mTab2);
        createTabGroup(tabs, TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(tabs, null, false);

        // MUTING (priority 1) has priority over PLAYING (priority 0).
        assertEquals(TabAlert.AUDIO_MUTING, mModelList.get(0).model.get(TabProperties.ALERT_STATE));

        updateTabAlertState(mTab2, TabAlert.AUDIO_MUTING);
        assertEquals(TabAlert.AUDIO_MUTING, mModelList.get(0).model.get(TabProperties.ALERT_STATE));

        updateTabAlertState(mTab1, TabAlert.AUDIO_PLAYING);
        assertEquals(TabAlert.AUDIO_MUTING, mModelList.get(0).model.get(TabProperties.ALERT_STATE));

        // MUTING has priority over NONE (no alert).
        updateTabAlertState(mTab1, TabAlert.NONE);
        assertEquals(TabAlert.AUDIO_MUTING, mModelList.get(0).model.get(TabProperties.ALERT_STATE));

        // PiP (priority 2) has priority over MUTING (priority 1).
        updateTabAlertState(mTab1, TabAlert.PIP_PLAYING);
        updateTabAlertState(mTab2, TabAlert.AUDIO_PLAYING);
        assertEquals(TabAlert.PIP_PLAYING, mModelList.get(0).model.get(TabProperties.ALERT_STATE));

        // RECORDING (priority 15) has priority over PiP (priority 2).
        updateTabAlertState(mTab2, TabAlert.MEDIA_RECORDING);
        assertEquals(
                TabAlert.MEDIA_RECORDING, mModelList.get(0).model.get(TabProperties.ALERT_STATE));
    }

    @Test
    public void testAlertState_TabGroup_ContentDescription() {
        List<Tab> tabs = List.of(mTab1, mTab2);
        createTabGroup(tabs, TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(tabs, null, false);
        PropertyModel model = mModelList.get(0).model;

        Resources res = mContext.getResources();
        String playingAudio =
                res.getString(org.chromium.chrome.tab_ui.R.string.accessibility_tab_group_audible);
        String mutedAudio =
                res.getString(org.chromium.chrome.tab_ui.R.string.accessibility_tab_group_muted);
        String recording =
                res.getString(
                        org.chromium.chrome.tab_ui.R.string.accessibility_tab_group_recording);
        String sharing =
                res.getString(org.chromium.chrome.tab_ui.R.string.accessibility_tab_group_sharing);

        // Description without alert state.
        final @TabGroupColorId int defaultColor = TabGroupColorId.GREY;
        final @StringRes int colorDescRes =
                TabGroupColorPickerUtils.getTabGroupColorPickerItemColorAccessibilityString(
                        defaultColor);
        String baseDescription =
                res.getQuantityString(
                        org.chromium.chrome.tab_ui.R.plurals
                                .accessibility_expand_tab_group_with_color,
                        2,
                        2,
                        res.getString(colorDescRes));

        // AlertState AUDIO_PLAYING.
        updateTabAlertState(mTab1, TabAlert.AUDIO_PLAYING);
        assertEquals(
                baseDescription + " " + playingAudio,
                model.get(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext)
                        .toString());

        // AlertState AUDIO_MUTING.
        updateTabAlertState(mTab1, TabAlert.AUDIO_MUTING);
        assertEquals(
                baseDescription + " " + mutedAudio,
                model.get(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext)
                        .toString());

        // AlertState MEDIA_RECORDING.
        updateTabAlertState(mTab2, TabAlert.MEDIA_RECORDING);
        assertEquals(
                baseDescription + " " + recording,
                model.get(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext)
                        .toString());

        // AlertState TAB_CAPTURING.
        updateTabAlertState(mTab2, TabAlert.TAB_CAPTURING);
        assertEquals(
                baseDescription + " " + sharing,
                model.get(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext)
                        .toString());

        // AlertState none.
        updateTabAlertState(mTab1, TabAlert.NONE);
        updateTabAlertState(mTab2, TabAlert.NONE);
        assertEquals(
                baseDescription,
                model.get(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext)
                        .toString());
    }

    @Test
    public void testAlertState_NestedLayout() {
        Tab tab3 = setUpNestedLayoutWithTwoTabGroup(/* isCollapsed= */ false);

        assertEquals(3, mModelList.size());

        PropertyModel groupHeader = mModelList.get(0).model;
        PropertyModel child1 = mModelList.get(1).model;
        PropertyModel child2 = mModelList.get(2).model;

        // Group Header should initially have no alert indicator.
        assertEquals(TabAlert.NONE, groupHeader.get(TabProperties.ALERT_STATE));

        // Update states.
        updateTabAlertState(mTab1, TabAlert.AUDIO_MUTING);
        updateTabAlertState(tab3, TabAlert.AUDIO_PLAYING);

        // Child tabs should reflect their individual alert states.
        assertEquals(TabAlert.AUDIO_MUTING, child1.get(TabProperties.ALERT_STATE));
        assertEquals(TabAlert.AUDIO_PLAYING, child2.get(TabProperties.ALERT_STATE));

        // Update tab 3 alert state.
        updateTabAlertState(tab3, TabAlert.MEDIA_RECORDING);

        // Group header remains NONE.
        assertEquals(TabAlert.NONE, groupHeader.get(TabProperties.ALERT_STATE));
        // Child tab 3 updates directly.
        assertEquals(TabAlert.MEDIA_RECORDING, child2.get(TabProperties.ALERT_STATE));
    }

    @Test
    public void testAlertState_FlatLayout() {
        setUpTabListMediator(TabListMediatorType.TAB_GRID_DIALOG, TabListMode.GRID);
        when(mTab1.getAlertState()).thenReturn(TabAlert.AUDIO_MUTING);
        when(mTab2.getAlertState()).thenReturn(TabAlert.AUDIO_PLAYING);

        List<Tab> tabs = List.of(mTab1, mTab2);
        createTabGroup(tabs, TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(tabs, null, false);

        // Alert states should NOT aggregate to a group header.
        assertEquals(2, mModelList.size());

        // Child tabs should reflect their individual alert states.
        assertEquals(TabAlert.AUDIO_MUTING, mModelList.get(0).model.get(TabProperties.ALERT_STATE));
        assertEquals(
                TabAlert.AUDIO_PLAYING, mModelList.get(1).model.get(TabProperties.ALERT_STATE));

        // Update tab 2 alert state.
        updateTabAlertState(mTab2, TabAlert.MEDIA_RECORDING);

        // Child tab 2 updates directly.
        assertEquals(
                TabAlert.MEDIA_RECORDING, mModelList.get(1).model.get(TabProperties.ALERT_STATE));
    }

    @Test
    public void testContextClickListener() {
        mMediator =
                new MediatorBuilder()
                        .setTabListItemOnClickListenerProvider(null)
                        .setUndoBarExplicitTrigger(null)
                        .build();
        mMediator.initWithNative(mProfile);

        initAndAssertAllProperties();
        assertNotNull(mModelList.get(0).model.get(TabProperties.TAB_CONTEXT_CLICK_LISTENER));

        mMediator.setTabActionState(TabActionState.SELECTABLE);
        assertNull(mModelList.get(0).model.get(TabProperties.TAB_CONTEXT_CLICK_LISTENER));
    }

    @Test
    public void testContextClickListener_VerticalTabs_ReturnsNull() {
        TabListConfig config = new TabListConfig.Builder(TabListLayoutType.NESTED).build();
        mMediator =
                new MediatorBuilder()
                        .setTabListConfig(config)
                        .setTabListItemOnClickListenerProvider(null)
                        .setUndoBarExplicitTrigger(null)
                        .build();
        mMediator.initWithNative(mProfile);

        initAndAssertAllProperties();
        assertNull(mModelList.get(0).model.get(TabProperties.TAB_CONTEXT_CLICK_LISTENER));
    }

    @EnableFeatures(ChromeFeatureList.GLIC)
    @Test
    public void testActorUiState_InitialSet() {
        setUpActorState(mTab1, TabIndicatorStatus.DYNAMIC);

        mMediator.resetWithListOfTabs(List.of(mTab1), null, false);

        PropertyModel model = mModelList.get(0).model;
        UiTabState state = model.get(TabProperties.ACTOR_UI_STATE);
        assertNotNull(state);
        assertEquals(TabIndicatorStatus.DYNAMIC, state.tabIndicator);
    }

    @EnableFeatures(ChromeFeatureList.GLIC)
    @Test
    public void testActorUiState_ObserverUpdatesModel() {
        setUpActorState(mTab1, TabIndicatorStatus.NONE);
        mMediator.resetWithListOfTabs(List.of(mTab1), null, false);

        PropertyModel model = mModelList.get(0).model;

        ArgumentCaptor<ActorUiTabController.Observer> observerCaptor =
                ArgumentCaptor.forClass(ActorUiTabController.Observer.class);
        verify(mActorUiTabController).addObserver(observerCaptor.capture());

        setUpActorState(mTab1, TabIndicatorStatus.DYNAMIC);
        UiTabState newState =
                new UiTabState(TAB1_ID, null, null, TabIndicatorStatus.DYNAMIC, false, false);
        observerCaptor.getValue().onUiTabStateChanged(newState);
        assertEquals(
                TabIndicatorStatus.DYNAMIC, model.get(TabProperties.ACTOR_UI_STATE).tabIndicator);
    }

    @EnableFeatures(ChromeFeatureList.GLIC)
    @Test
    public void testActorUiState_ObserverRemovedOnReset() {
        setUpActorState(mTab1, TabIndicatorStatus.NONE);
        mMediator.resetWithListOfTabs(List.of(mTab1), null, false);

        verify(mActorUiTabController, atLeastOnce()).addObserver(any());

        when(mTabModel.iterator()).thenAnswer(_ -> List.of(mTab1).iterator());

        mMediator.resetWithListOfTabs(null, null, false);
        verify(mActorUiTabController, atLeastOnce()).removeObserver(any());
    }

    @EnableFeatures(ChromeFeatureList.GLIC)
    @Test
    public void testActorUiState_NewTabAdded() {
        mMediator.resetWithListOfTabs(List.of(mTab1), null, false);

        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        setUpActorState(newTab, TabIndicatorStatus.STATIC);

        mockTabIndexes(mTab1, mTab2, newTab);

        mTabModelObserverCaptor
                .getValue()
                .didAddTab(
                        newTab,
                        TabLaunchType.FROM_CHROME_UI,
                        TabCreationState.LIVE_IN_FOREGROUND,
                        false);

        int index = mMediator.getIndexFromTabId(TAB3_ID);
        assertNotEquals(TabModel.INVALID_TAB_INDEX, index);

        PropertyModel newModel = mModelList.get(index).model;
        assertEquals(
                TabIndicatorStatus.STATIC, newModel.get(TabProperties.ACTOR_UI_STATE).tabIndicator);

        verify(mActorUiTabController).addObserver(any());
    }

    @EnableFeatures(ChromeFeatureList.GLIC)
    @Test
    public void testActorUiState_ObserverUpdatesToNone() {
        setUpActorState(mTab1, TabIndicatorStatus.DYNAMIC);
        mMediator.resetWithListOfTabs(List.of(mTab1), null, false);
        PropertyModel model = mModelList.get(0).model;

        assertNotNull(model.get(TabProperties.ACTOR_UI_STATE));
        assertEquals(
                TabIndicatorStatus.DYNAMIC, model.get(TabProperties.ACTOR_UI_STATE).tabIndicator);
        ArgumentCaptor<ActorUiTabController.Observer> observerCaptor =
                ArgumentCaptor.forClass(ActorUiTabController.Observer.class);
        verify(mActorUiTabController).addObserver(observerCaptor.capture());

        setUpActorState(mTab1, TabIndicatorStatus.NONE);
        UiTabState finishedState =
                new UiTabState(
                        TAB1_ID,
                        mActorOverlayState,
                        mHandoffButtonState,
                        TabIndicatorStatus.NONE,
                        false,
                        false);
        observerCaptor.getValue().onUiTabStateChanged(finishedState);
        assertNull(model.get(TabProperties.ACTOR_UI_STATE));
    }

    @EnableFeatures(ChromeFeatureList.GLIC)
    @Test
    public void testActorUiState_GroupedLayout() {
        // Create a tab group with Tab 1 and Tab 2.
        List<Tab> groupTabs = List.of(mTab1, mTab2);
        TabGroupId tabGroupId = TabGroupId.generateNew();
        createTabGroup(groupTabs, tabGroupId);

        setUpActorState(mTab1, TabIndicatorStatus.DYNAMIC);
        setUpActorState(mTab2, TabIndicatorStatus.NONE);

        mMediator.resetWithListOfTabs(List.of(mTab1), null, false);

        assertEquals(1, mModelList.size());
        PropertyModel groupModel = mModelList.get(0).model;
        assertNull(groupModel.get(TabProperties.ACTOR_UI_STATE));

        ArgumentCaptor<ActorUiTabController.Observer> observerCaptor =
                ArgumentCaptor.forClass(ActorUiTabController.Observer.class);
        verify(mActorUiTabController, atLeastOnce()).addObserver(observerCaptor.capture());
        ActorUiTabController.Observer actorObserver = observerCaptor.getValue();

        // Set actor state on Tab 2 (hidden tab).
        setUpActorState(mTab2, TabIndicatorStatus.DYNAMIC);
        UiTabState newState2 =
                new UiTabState(TAB2_ID, null, null, TabIndicatorStatus.DYNAMIC, false, false);
        actorObserver.onUiTabStateChanged(newState2);

        assertNull(groupModel.get(TabProperties.ACTOR_UI_STATE));

        ThumbnailFetcher fetcher = groupModel.get(TabProperties.THUMBNAIL_FETCHER);
        assertNotNull(fetcher);

        // Set actor state on Tab 1 (representative tab).
        setUpActorState(mTab1, TabIndicatorStatus.DYNAMIC);
        UiTabState newState1 =
                new UiTabState(TAB1_ID, null, null, TabIndicatorStatus.DYNAMIC, false, false);
        actorObserver.onUiTabStateChanged(newState1);

        assertNull(groupModel.get(TabProperties.ACTOR_UI_STATE));
    }

    @EnableFeatures(ChromeFeatureList.GLIC)
    @Test
    public void testActorUiState_PausedTask_ShowsIndicatorWithoutGlow() {
        GlicEnabling.setEnabledForTesting(true);
        when(mTab1.isIncognito()).thenReturn(false);
        UiTabState pausedState =
                new UiTabState(
                        TAB1_ID,
                        mActorOverlayState,
                        mHandoffButtonState,
                        TabIndicatorStatus.NONE,
                        /* borderGlowVisible= */ false,
                        /* isPaused= */ true);
        when(mActorUiTabController.getUiTabState()).thenReturn(pausedState);
        mTab1.getUserDataHost().setUserData(ActorUiTabController.class, mActorUiTabController);

        mMediator.resetWithListOfTabs(List.of(mTab1), null, false);

        UiTabState state = mModelList.get(0).model.get(TabProperties.ACTOR_UI_STATE);
        assertNotNull(state);
        assertTrue(state.isPaused);
        assertTrue(TabListViewBinderUtils.isActorActive(state));
        assertFalse(TabListViewBinderUtils.isActorGlowVisible(state));
    }

    @EnableFeatures(ChromeFeatureList.GLIC)
    @Test
    public void testActorUiState_ObserverPausedToStopped_ClearsState() {
        GlicEnabling.setEnabledForTesting(true);
        when(mTab1.isIncognito()).thenReturn(false);
        UiTabState pausedState =
                new UiTabState(
                        TAB1_ID,
                        mActorOverlayState,
                        mHandoffButtonState,
                        TabIndicatorStatus.NONE,
                        /* borderGlowVisible= */ false,
                        /* isPaused= */ true);
        when(mActorUiTabController.getUiTabState()).thenReturn(pausedState);
        mTab1.getUserDataHost().setUserData(ActorUiTabController.class, mActorUiTabController);

        mMediator.resetWithListOfTabs(List.of(mTab1), null, false);

        PropertyModel model = mModelList.get(0).model;
        assertNotNull(model.get(TabProperties.ACTOR_UI_STATE));
        assertTrue(model.get(TabProperties.ACTOR_UI_STATE).isPaused);

        ArgumentCaptor<ActorUiTabController.Observer> observerCaptor =
                ArgumentCaptor.forClass(ActorUiTabController.Observer.class);
        verify(mActorUiTabController).addObserver(observerCaptor.capture());

        UiTabState stoppedState =
                new UiTabState(
                        TAB1_ID,
                        mActorOverlayState,
                        mHandoffButtonState,
                        TabIndicatorStatus.NONE,
                        /* borderGlowVisible= */ false,
                        /* isPaused= */ false);
        when(mActorUiTabController.getUiTabState()).thenReturn(stoppedState);
        observerCaptor.getValue().onUiTabStateChanged(stoppedState);

        assertNull(model.get(TabProperties.ACTOR_UI_STATE));
    }

    @EnableFeatures(ChromeFeatureList.GLIC)
    @Test
    public void testActorUiState_NestedLayout() {
        Tab tab3 = setUpNestedLayoutWithTwoTabGroup(/* isCollapsed= */ false);

        setUpActorState(mTab1, TabIndicatorStatus.NONE);
        setUpActorState(tab3, TabIndicatorStatus.NONE);

        // Reset again so that the newly attached UserDataHost ActorUiTabControllers are picked up
        // during property model creation.
        mMediator.resetWithListOfTabs(List.of(mTab1), null, false);

        assertEquals(3, mModelList.size()); // GROUP_HEADER, mTab1, tab3
        PropertyModel child1Model = mModelList.get(1).model;
        assertNull(child1Model.get(TabProperties.ACTOR_UI_STATE));

        ArgumentCaptor<ActorUiTabController.Observer> observerCaptor =
                ArgumentCaptor.forClass(ActorUiTabController.Observer.class);
        // addObserver is called for mTab1 and tab3 during resetWithListOfTabs.
        verify(mActorUiTabController, atLeastOnce()).addObserver(observerCaptor.capture());
        ActorUiTabController.Observer actorObserver = observerCaptor.getValue();

        // Set actor state on Tab 1 (child tab).
        setUpActorState(mTab1, TabIndicatorStatus.DYNAMIC);
        UiTabState newState1 =
                new UiTabState(TAB1_ID, null, null, TabIndicatorStatus.DYNAMIC, false, false);
        actorObserver.onUiTabStateChanged(newState1);

        assertNotNull(child1Model.get(TabProperties.ACTOR_UI_STATE));
        assertEquals(
                TabIndicatorStatus.DYNAMIC,
                child1Model.get(TabProperties.ACTOR_UI_STATE).tabIndicator);
    }

    @EnableFeatures(ChromeFeatureList.GLIC)
    @Test
    public void testActorUiState_RefreshOnReset() {
        // Initial state: Active task.
        setUpActorState(mTab1, TabIndicatorStatus.DYNAMIC);
        mMediator.resetWithListOfTabs(List.of(mTab1), null, false);
        PropertyModel model = mModelList.get(0).model;
        assertEquals(
                TabIndicatorStatus.DYNAMIC, model.get(TabProperties.ACTOR_UI_STATE).tabIndicator);

        // Exit Tab Switcher.
        mMediator.resetWithListOfTabs(null, null, false);

        // Task ends while hidden.
        setUpActorState(mTab1, TabIndicatorStatus.NONE);

        // Re-enter Tab Switcher.
        mMediator.resetWithListOfTabs(List.of(mTab1), null, false);
        model = mModelList.get(0).model;

        assertNull(model.get(TabProperties.ACTOR_UI_STATE));
    }

    @EnableFeatures(ChromeFeatureList.GLIC)
    @Test
    public void testActorUiState_RefreshOnUpdateTab() {
        // Initial state: No task.
        setUpActorState(mTab1, TabIndicatorStatus.NONE);
        mMediator.resetWithListOfTabs(List.of(mTab1), null, false);
        PropertyModel model = mModelList.get(0).model;
        assertNull(model.get(TabProperties.ACTOR_UI_STATE));

        // Task starts while Tab Switcher is reset with same list.
        setUpActorState(mTab1, TabIndicatorStatus.DYNAMIC);
        mMediator.resetWithListOfTabs(List.of(mTab1), null, false);

        model = mModelList.get(0).model;

        assertNotNull(model.get(TabProperties.ACTOR_UI_STATE));
        assertEquals(
                TabIndicatorStatus.DYNAMIC, model.get(TabProperties.ACTOR_UI_STATE).tabIndicator);
    }

    @EnableFeatures(ChromeFeatureList.GLIC)
    @Test
    public void testActorUiState_SuppressedOnNativePage() {
        when(mTab1.isNativePage()).thenReturn(true);
        setUpActorState(mTab1, TabIndicatorStatus.DYNAMIC);
        mMediator.resetWithListOfTabs(List.of(mTab1), null, false);

        PropertyModel model = mModelList.get(0).model;
        assertNull(model.get(TabProperties.ACTOR_UI_STATE));

        ArgumentCaptor<ActorUiTabController.Observer> observerCaptor =
                ArgumentCaptor.forClass(ActorUiTabController.Observer.class);
        verify(mActorUiTabController).addObserver(observerCaptor.capture());

        // Observer updates while still on a native page should remain suppressed.
        UiTabState dynamicState =
                new UiTabState(TAB1_ID, null, null, TabIndicatorStatus.DYNAMIC, false, false);
        observerCaptor.getValue().onUiTabStateChanged(dynamicState);
        assertNull(model.get(TabProperties.ACTOR_UI_STATE));

        // Navigating away from the native page should immediately restore the actor indicator.
        when(mTab1.isNativePage()).thenReturn(false);
        mTabObserverCaptor.getValue().onContentChanged(mTab1);
        assertNotNull(model.get(TabProperties.ACTOR_UI_STATE));
        assertEquals(
                TabIndicatorStatus.DYNAMIC, model.get(TabProperties.ACTOR_UI_STATE).tabIndicator);

        // Navigating back to a native page should clear the actor indicator.
        when(mTab1.isNativePage()).thenReturn(true);
        mTabObserverCaptor.getValue().onContentChanged(mTab1);
        assertNull(model.get(TabProperties.ACTOR_UI_STATE));
    }

    @EnableFeatures(ChromeFeatureList.GLIC)
    @Test
    public void testActorUiState_GroupedLayout_SuppressedOnNativePage() {
        List<Tab> groupTabs = List.of(mTab1, mTab2);
        TabGroupId tabGroupId = TabGroupId.generateNew();
        createTabGroup(groupTabs, tabGroupId);

        when(mTab1.isNativePage()).thenReturn(true);
        when(mTab2.isNativePage()).thenReturn(false);
        setUpActorState(mTab1, TabIndicatorStatus.DYNAMIC);
        setUpActorState(mTab2, TabIndicatorStatus.DYNAMIC);

        mMediator.resetWithListOfTabs(List.of(mTab1), null, false);

        assertEquals(1, mModelList.size());
        PropertyModel groupModel = mModelList.get(0).model;
        ThumbnailFetcher fetcher = groupModel.get(TabProperties.THUMBNAIL_FETCHER);
        assertNotNull(fetcher);

        ArgumentCaptor<MultiThumbnailMetadata> metadataCaptor =
                ArgumentCaptor.forClass(MultiThumbnailMetadata.class);
        fetcher.fetch(new Size(100, 100), false, d -> {});
        verify(mThumbnailProvider, atLeastOnce())
                .getTabThumbnailWithCallback(metadataCaptor.capture(), any(), anyBoolean(), any());
        assertEquals(List.of(TAB2_ID), metadataCaptor.getValue().actingTabIds);

        // Navigating Tab 1 off the native page refreshes the group card thumbnail to include Tab 1.
        when(mTab1.isNativePage()).thenReturn(false);
        mTabObserverCaptor.getValue().onContentChanged(mTab1);

        ThumbnailFetcher updatedFetcher = groupModel.get(TabProperties.THUMBNAIL_FETCHER);
        assertNotNull(updatedFetcher);
        Mockito.clearInvocations(mThumbnailProvider);
        updatedFetcher.fetch(new Size(100, 100), false, d -> {});
        verify(mThumbnailProvider, atLeastOnce())
                .getTabThumbnailWithCallback(metadataCaptor.capture(), any(), anyBoolean(), any());
        assertEquals(List.of(TAB1_ID, TAB2_ID), metadataCaptor.getValue().actingTabIds);
    }

    @EnableFeatures(ChromeFeatureList.GLIC)
    @Test
    public void testActorUiState_NotObservedInIncognito() {
        setUpActorState(mTab1, TabIndicatorStatus.DYNAMIC);
        when(mTab1.isIncognito()).thenReturn(true);

        mMediator.resetWithListOfTabs(List.of(mTab1), null, false);

        verify(mActorUiTabController, never()).addObserver(any());
        assertNull(mModelList.get(0).model.get(TabProperties.ACTOR_UI_STATE));
    }

    @EnableFeatures(ChromeFeatureList.GLIC)
    @Test
    public void testActorUiState_NoOpWhenVisualStateUnchanged() {
        GlicEnabling.setEnabledForTesting(true);
        when(mTab1.isIncognito()).thenReturn(false);
        UiTabState initialState =
                new UiTabState(TAB1_ID, null, null, TabIndicatorStatus.DYNAMIC, true, false);
        when(mActorUiTabController.getUiTabState()).thenReturn(initialState);
        mTab1.getUserDataHost().setUserData(ActorUiTabController.class, mActorUiTabController);
        mMediator.resetWithListOfTabs(List.of(mTab1), null, false);

        PropertyModel model = mModelList.get(0).model;
        assertSame(initialState, model.get(TabProperties.ACTOR_UI_STATE));

        ArgumentCaptor<ActorUiTabController.Observer> observerCaptor =
                ArgumentCaptor.forClass(ActorUiTabController.Observer.class);
        verify(mActorUiTabController).addObserver(observerCaptor.capture());

        UiTabState sameVisualState =
                new UiTabState(
                        TAB1_ID,
                        mActorOverlayState,
                        mHandoffButtonState,
                        TabIndicatorStatus.DYNAMIC,
                        true,
                        false);
        when(mActorUiTabController.getUiTabState()).thenReturn(sameVisualState);
        observerCaptor.getValue().onUiTabStateChanged(sameVisualState);

        assertSame(initialState, model.get(TabProperties.ACTOR_UI_STATE));
    }

    @EnableFeatures(ChromeFeatureList.GLIC)
    @Test
    public void testActorUiState_GroupedLayout_NoOpWhenVisualStateUnchanged() {
        GlicEnabling.setEnabledForTesting(true);
        when(mTab1.isIncognito()).thenReturn(false);
        when(mTab2.isIncognito()).thenReturn(false);
        List<Tab> groupTabs = List.of(mTab1, mTab2);
        TabGroupId tabGroupId = TabGroupId.generateNew();
        createTabGroup(groupTabs, tabGroupId);

        UiTabState initialState =
                new UiTabState(TAB1_ID, null, null, TabIndicatorStatus.DYNAMIC, true, false);
        when(mActorUiTabController.getUiTabState()).thenReturn(initialState);
        mTab1.getUserDataHost().setUserData(ActorUiTabController.class, mActorUiTabController);
        mMediator.resetWithListOfTabs(List.of(mTab1), null, false);

        PropertyModel groupModel = mModelList.get(0).model;
        ThumbnailFetcher initialFetcher = groupModel.get(TabProperties.THUMBNAIL_FETCHER);
        assertNotNull(initialFetcher);
        initialFetcher.fetch(new Size(100, 100), false, d -> {});

        ArgumentCaptor<ActorUiTabController.Observer> observerCaptor =
                ArgumentCaptor.forClass(ActorUiTabController.Observer.class);
        verify(mActorUiTabController).addObserver(observerCaptor.capture());

        UiTabState sameVisualState =
                new UiTabState(
                        TAB1_ID,
                        mActorOverlayState,
                        mHandoffButtonState,
                        TabIndicatorStatus.DYNAMIC,
                        true,
                        false);
        when(mActorUiTabController.getUiTabState()).thenReturn(sameVisualState);
        observerCaptor.getValue().onUiTabStateChanged(sameVisualState);

        assertSame(initialFetcher, groupModel.get(TabProperties.THUMBNAIL_FETCHER));
    }

    @Test
    public void testTabUnderlineManager_NullInGridMode() {
        setUpTabListMediator(TabListMediatorType.TAB_SWITCHER, TabListMode.GRID);
        assertNull(mTabListConfig.tabUnderlineManager);
        verify(mTabUnderlineManager, never()).addObserver(any());
    }

    @Test
    public void testTabUnderlineManager_NotRegisteredInIncognito() {
        when(mTab1.isIncognito()).thenReturn(true);
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);
        verify(mTabUnderlineManager, never()).registerTab(mTab1);
    }

    @Test
    public void testTabUnderlineManager_RegisteredForNonIncognito() {
        when(mTab1.isIncognito()).thenReturn(false);
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);
        verify(mTabUnderlineManager).registerTab(mTab1);
    }

    @Test
    public void testTabUnderlineObserver_UpdatesModel() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);

        verify(mTabUnderlineManager).addObserver(mTabUnderlineObserverCaptor.capture());
        TabUnderlineManager.Observer observer = mTabUnderlineObserverCaptor.getValue();
        assertNotNull(observer);

        assertFalse(mModelList.get(0).model.get(TabProperties.IS_GLIC_ACTIVE));

        observer.onIndicatorStateChanged(TAB1_ID, /* isActive= */ true);
        assertTrue(mModelList.get(0).model.get(TabProperties.IS_GLIC_ACTIVE));

        observer.onIndicatorStateChanged(TAB1_ID, /* isActive= */ false);
        assertFalse(mModelList.get(0).model.get(TabProperties.IS_GLIC_ACTIVE));

        // Ensure no NPE occurs when an invalid or unknown tab ID is updated.
        observer.onIndicatorStateChanged(Tab.INVALID_TAB_ID, /* isActive= */ true);
    }

    @Test
    public void testDestroy_RemovesTabUnderlineObserver() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);

        verify(mTabUnderlineManager).addObserver(mTabUnderlineObserverCaptor.capture());

        mMediator.destroy();
        verify(mTabUnderlineManager).removeObserver(mTabUnderlineObserverCaptor.getValue());
    }

    private void setUpTabGroupCardDescriptionString() {
        doAnswer(
                        invocation -> {
                            String title = invocation.getArgument(1);
                            String num = invocation.getArgument(2);
                            return String.format("Expand %s tab group with %s tabs.", title, num);
                        })
                .when(mActivity)
                .getString(anyInt(), anyString(), anyString());

        doAnswer(
                        invocation -> {
                            String num = invocation.getArgument(1);
                            return String.format("Expand tab group with %s tabs.", num);
                        })
                .when(mActivity)
                .getString(anyInt(), anyString());
    }

    // initAndAssertAllProperties called with regular mMediator
    private void initAndAssertAllProperties() {
        initAndAssertAllProperties(mMediator);
    }

    // initAndAssertAllProperties called with regular mMediator
    private void initAndAssertAllProperties(int extraTabCount) {
        int index = mTabModel.getCount();
        int totalCount = mTabModel.getCount() + extraTabCount;
        while (index < totalCount) {
            Tab tab = prepareTab(index, TAB1_TITLE, TAB1_URL);
            when(mTabModel.getTabAt(index)).thenReturn(tab);
            when(mTabModel.indexOf(tab)).thenReturn(index);
            index++;
        }
        when(mTabModel.getCount()).thenReturn(totalCount);
        initAndAssertAllProperties(mMediator);
    }

    // initAndAssertAllProperties called with custom mMediator (e.g. if spy needs to be used)
    private void initAndAssertAllProperties(TabListMediator mediator) {
        List<Tab> tabs = new ArrayList<>();
        for (int i = 0; i < mTabModel.getCount(); i++) {
            tabs.add(mTabModel.getTabAt(i));
        }

        int tabGroupObserverCount = mTabGroupObserverCaptor.getAllValues().size();
        int tabModelObserverCount = mTabModelObserverCaptor.getAllValues().size();

        mediator.resetWithListOfTabs(tabs, null, false);

        assertEquals(mTabModelObserverCaptor.getAllValues().size(), tabModelObserverCount + 1);
        assertEquals(mTabGroupObserverCaptor.getAllValues().size(), tabGroupObserverCount + 1);

        for (Callback<TabFavicon> callback : mCallbackCaptor.getAllValues()) {
            callback.onResult(mFavicon);
        }

        assertThat(mModelList.size(), equalTo(mTabModel.getCount()));

        assertThat(mModelList.get(0).model.get(TabProperties.TAB_ID), equalTo(TAB1_ID));
        assertThat(mModelList.get(1).model.get(TabProperties.TAB_ID), equalTo(TAB2_ID));

        if (!mTabModel.isTabInTabGroup(mTab1)) {
            assertThat(mModelList.get(0).model.get(TabProperties.TITLE), equalTo(TAB1_TITLE));
        }
        if (!mTabModel.isTabInTabGroup(mTab2)) {
            assertThat(mModelList.get(1).model.get(TabProperties.TITLE), equalTo(TAB2_TITLE));
        }

        assertNotNull(mModelList.get(0).model.get(TabProperties.FAVICON_FETCHER));
        assertNotNull(mModelList.get(1).model.get(TabProperties.FAVICON_FETCHER));
        assertThat(mModelList.get(0).model.get(TabProperties.IS_SELECTED), equalTo(true));
        assertThat(mModelList.get(1).model.get(TabProperties.IS_SELECTED), equalTo(false));
        assertThat(
                mModelList.get(0).model.get(TabProperties.SHOW_THUMBNAIL_SPINNER), equalTo(false));
        assertThat(
                mModelList.get(1).model.get(TabProperties.SHOW_THUMBNAIL_SPINNER), equalTo(false));

        // Only tab surfaces configured with a ThumbnailProvider (e.g. Grid) bind
        // THUMBNAIL_FETCHER.
        if (mThumbnailProvider != null) {
            assertThat(
                    mModelList.get(0).model.get(TabProperties.THUMBNAIL_FETCHER),
                    instanceOf(ThumbnailFetcher.class));
            assertThat(
                    mModelList.get(1).model.get(TabProperties.THUMBNAIL_FETCHER),
                    instanceOf(ThumbnailFetcher.class));
        } else {
            assertNull(mModelList.get(0).model.get(TabProperties.THUMBNAIL_FETCHER));
            assertNull(mModelList.get(1).model.get(TabProperties.THUMBNAIL_FETCHER));
        }

        if (mModelList.get(0).model.get(TabProperties.TAB_LONG_CLICK_LISTENER) != null) return;

        assertThat(
                mModelList.get(0).model.get(TabProperties.TAB_CLICK_LISTENER),
                instanceOf(TabActionListener.class));
        assertThat(
                mModelList.get(1).model.get(TabProperties.TAB_CLICK_LISTENER),
                instanceOf(TabActionListener.class));

        assertThat(
                mModelList.get(0).model.get(TabProperties.TAB_ACTION_BUTTON_DATA).tabActionListener,
                instanceOf(TabActionListener.class));
        assertThat(
                mModelList.get(1).model.get(TabProperties.TAB_ACTION_BUTTON_DATA).tabActionListener,
                instanceOf(TabActionListener.class));
    }

    @Test
    public void testSetThumbnailSpinnerVisibility() {
        setUpTabListMediator(TabListMediatorType.TAB_GRID_DIALOG, TabListMode.GRID);
        initAndAssertAllProperties();

        PropertyModel model = mModelList.get(0).model;
        model.addObserver(mPropertyObserver);

        mMediator.setThumbnailSpinnerVisibility(mTab1, true);
        verify(mPropertyObserver)
                .onPropertyChanged(eq(model), eq(TabProperties.SHOW_THUMBNAIL_SPINNER));
        assertTrue(model.get(TabProperties.SHOW_THUMBNAIL_SPINNER));

        mMediator.setThumbnailSpinnerVisibility(mTab1, false);
        verify(mPropertyObserver, times(2))
                .onPropertyChanged(eq(model), eq(TabProperties.SHOW_THUMBNAIL_SPINNER));
        assertFalse(model.get(TabProperties.SHOW_THUMBNAIL_SPINNER));
        verify(mPropertyObserver).onPropertyChanged(eq(model), eq(TabProperties.THUMBNAIL_FETCHER));
    }

    @Test
    public void testSetThumbnailSpinnerVisibility_TabInGroup() {
        setUpTabListMediator(TabListMediatorType.TAB_GRID_DIALOG, TabListMode.GRID);
        initAndAssertAllProperties();

        createTabGroup(List.of(mTab1), TAB_GROUP_ID);

        PropertyModel model = mModelList.get(0).model;
        model.addObserver(mPropertyObserver);

        mMediator.setThumbnailSpinnerVisibility(mTab1, true);
        verify(mPropertyObserver)
                .onPropertyChanged(eq(model), eq(TabProperties.SHOW_THUMBNAIL_SPINNER));
        assertTrue(model.get(TabProperties.SHOW_THUMBNAIL_SPINNER));

        mMediator.setThumbnailSpinnerVisibility(mTab1, false);
        verify(mPropertyObserver, times(2))
                .onPropertyChanged(eq(model), eq(TabProperties.SHOW_THUMBNAIL_SPINNER));
        assertFalse(model.get(TabProperties.SHOW_THUMBNAIL_SPINNER));
        verify(mPropertyObserver).onPropertyChanged(eq(model), eq(TabProperties.THUMBNAIL_FETCHER));
    }

    @Test(expected = AssertionError.class)
    public void testSetThumbnailSpinnerVisibility_NotFlatLayout_Asserts() {
        setUpTabListMediator(TabListMediatorType.TAB_SWITCHER, TabListMode.GRID);
        initAndAssertAllProperties();

        mMediator.setThumbnailSpinnerVisibility(mTab1, true);
    }

    @Test
    public void testUpdateThumbnailFetcher_EmptyGroupHeader_DoesNotFallbackToSingleTab() {
        createTabGroup(List.of(mTab1), TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(
                List.of(mTab1), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        PropertyModel groupModel = mModelList.get(0).model;
        ThumbnailFetcher originalFetcher = groupModel.get(TabProperties.THUMBNAIL_FETCHER);
        assertNotNull(originalFetcher);

        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(Collections.emptyList());
        mMediator.updateThumbnailFetcher(groupModel, TAB1_ID);

        assertSame(originalFetcher, groupModel.get(TabProperties.THUMBNAIL_FETCHER));
    }

    @Test
    public void indexFromTabId_NestedLayout_PrioritizesChildOverHeader() {
        setUpNestedLayoutWithTwoTabGroup(/* isCollapsed= */ false);

        // Model list contains:
        // [0] Group Header Card (shares TAB1_ID)
        // [1] First Child webpage row (shares TAB1_ID)
        // [2] Second Child webpage row (TAB3_ID)
        assertEquals(3, mModelList.size());

        // Verify that querying getIndexFromTabId for TAB1_ID correctly prioritizes and returns the
        // nested child webpage row index (index 1) over the parent Group Header Card (index 0)
        assertEquals(1, mMediator.getIndexFromTabId(TAB1_ID));
        assertEquals(2, mMediator.getIndexFromTabId(TAB3_ID));
    }

    @Test
    public void closeLastTabInGroup_NestedLayout_RemovesHeaderCard() {
        Tab tab3 = setUpNestedLayoutWithTwoTabGroup(/* isCollapsed= */ false);

        // Initially, list contains: [0] Group Header, [1] First Child, [2] Second Child.
        assertEquals(3, mModelList.size());

        // Simulate closing the first child tab (mTab1).
        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(mTab1);
        // The group still exists because tab3 remains. The first child is removed.
        assertEquals(2, mModelList.size());

        // Update mocks to reflect only tab3 remaining in the group.
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(List.of(tab3));
        when(mTabModel.getTabCountForGroup(TAB_GROUP_ID)).thenReturn(1);

        // Simulate closing the last child tab (tab3).
        mTabModelObserverCaptor.getValue().didRemoveTabForClosure(tab3);
        // The child card is removed.
        assertEquals(1, mModelList.size());

        // Update mocks to reflect the group no longer existing.
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(new ArrayList<>());
        when(mTabModel.getTabCountForGroup(TAB_GROUP_ID)).thenReturn(0);
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(false);

        // Simulate the TabGroupModelFilter triggering group removal didRemoveTabGroup observer.
        mTabGroupObserverCaptor
                .getValue()
                .didRemoveTabGroup(TAB_GROUP_ID, DidRemoveTabGroupReason.UNGROUP);

        // Verify that the Group Header card is also removed, leaving the list empty.
        assertEquals(0, mModelList.size());
    }

    @Test
    public void testPriceMessageDisabled_WhenMessageCardsNotSupported() {
        mTabListConfig =
                new TabListConfig.Builder(TabListLayoutType.GROUPED)
                        .setSupportsMessageCards(false)
                        .build();
        setUpTabListMediator(TabListMediatorType.TAB_SWITCHER, TabListMode.GRID);

        // Verify getPriceWelcomeMessageInsertionIndex returns INVALID_TAB_INDEX without throwing
        // assertion errors.
        assertEquals(TabList.INVALID_TAB_INDEX, mMediator.getPriceWelcomeMessageInsertionIndex());

        // Verify updateLayout returns early without throwing assertion errors.
        mMediator.updateLayout();

        // Verify addSpecialItemToModel with an invalid index is safely ignored
        int initialSize = mModelList.size();
        mMediator.addSpecialItemToModel(
                TabList.INVALID_TAB_INDEX,
                UiType.PRICE_MESSAGE,
                new PropertyModel.Builder(TabProperties.ALL_KEYS_TAB_GRID).build());
        assertEquals(initialSize, mModelList.size());
    }

    @Test
    public void testRailCollapseStateSupplier_updatesExistingTabsAndNewTabs() {
        SettableNonNullObservableSupplier<@RailCollapseState Integer> railCollapseStateSupplier =
                ObservableSuppliers.createNonNull(RailCollapseState.EXPANDED);
        mTabListConfig =
                new TabListConfig.Builder(TabListLayoutType.NESTED)
                        .setRailCollapseStateSupplier(railCollapseStateSupplier)
                        .build();

        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);

        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        mockTabIndexes(mTab1, mTab2, tab3);

        mMediator.resetWithListOfTabs(List.of(mTab1, mTab2), null, false);
        assertEquals(
                RailCollapseState.EXPANDED,
                mModelList.get(0).model.get(TabProperties.RAIL_COLLAPSE_STATE));
        assertEquals(
                RailCollapseState.EXPANDED,
                mModelList.get(1).model.get(TabProperties.RAIL_COLLAPSE_STATE));

        railCollapseStateSupplier.set(RailCollapseState.COLLAPSED);
        assertEquals(
                RailCollapseState.COLLAPSED,
                mModelList.get(0).model.get(TabProperties.RAIL_COLLAPSE_STATE));
        assertEquals(
                RailCollapseState.COLLAPSED,
                mModelList.get(1).model.get(TabProperties.RAIL_COLLAPSE_STATE));

        mTabModelObserverCaptor
                .getValue()
                .didAddTab(
                        tab3,
                        TabLaunchType.FROM_CHROME_UI,
                        TabCreationState.LIVE_IN_FOREGROUND,
                        false);
        assertEquals(
                RailCollapseState.COLLAPSED,
                mModelList.get(2).model.get(TabProperties.RAIL_COLLAPSE_STATE));
    }

    @Test
    public void testRailCollapseStateSupplier_unregistersOnDestroy() {
        SettableNonNullObservableSupplier<@RailCollapseState Integer> railCollapseStateSupplier =
                ObservableSuppliers.createNonNull(RailCollapseState.EXPANDED);
        mTabListConfig =
                new TabListConfig.Builder(TabListLayoutType.NESTED)
                        .setRailCollapseStateSupplier(railCollapseStateSupplier)
                        .build();

        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);
        assertTrue(railCollapseStateSupplier.hasObservers());

        mMediator.destroy();
        assertFalse(railCollapseStateSupplier.hasObservers());
    }

    @Test
    public void testToggleTabGroupExpansion_LogsHistogramVertical() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);

        List<Tab> tabs = List.of(mTab1);
        createTabGroup(tabs, TAB_GROUP_ID);
        when(mTabModel.getTabGroupCollapsed(TAB_GROUP_ID)).thenReturn(false);
        mMediator.resetWithListOfTabs(tabs, null, false);

        // The header card starts expanded.
        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.VerticalTabs.TabGroupCollapsed", true);

        // Toggle expansion (from expanded (false) to collapsed (true)).
        mMediator.toggleTabGroupExpansion(TAB_GROUP_ID);

        verify(mTabModel)
                .setTabGroupCollapsed(TAB_GROUP_ID, /* isCollapsed= */ true, /* animate= */ false);

        histogramWatcher.assertExpected();

        // Test expand. The mocked TabModel doesn't fire didChangeTabGroupCollapsed, so collapse the
        // header card by hand.
        mModelList
                .get(mModelList.indexFromTabGroupId(TAB_GROUP_ID))
                .model
                .set(TabProperties.IS_COLLAPSED, true);
        histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.VerticalTabs.TabGroupCollapsed", false);

        // Toggle expansion (from collapsed (true) to expanded (false)).
        mMediator.toggleTabGroupExpansion(TAB_GROUP_ID);

        verify(mTabModel)
                .setTabGroupCollapsed(TAB_GROUP_ID, /* isCollapsed= */ false, /* animate= */ false);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testToggleTabGroupExpansion_UnknownGroupIsNoOp() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(false);

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.VerticalTabs.TabGroupCollapsed")
                        .build();

        mMediator.toggleTabGroupExpansion(TAB_GROUP_ID);

        verify(mTabModel, never()).setTabGroupCollapsed(any(), anyBoolean(), anyBoolean());
        histogramWatcher.assertExpected();
    }

    @Test
    public void testToggleTabGroupExpansion_NoHeaderCardIsNoOp() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);
        // The TabModel holds the group, but the list has no header card for it.
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(true);

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.VerticalTabs.TabGroupCollapsed")
                        .build();

        mMediator.toggleTabGroupExpansion(TAB_GROUP_ID);

        verify(mTabModel, never()).setTabGroupCollapsed(any(), anyBoolean(), anyBoolean());
        histogramWatcher.assertExpected();
    }

    @Test
    public void testDataProvider_ToggleTabGroupExpansion_UsesGroupOwnerTabModel() {
        setUpProviderMediator(TabListLayoutType.NESTED, /* supportsModifierMultiSelect= */ false);
        createTabGroup(List.of(mTab2), TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        TabGroupItem groupItem =
                new TabGroupItem(TAB_GROUP_ID, /* isSelected= */ false, /* isCollapsed= */ true);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), groupItem));
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(false);
        when(mTabListDataProvider.getTabModelForTabGroupId(TAB_GROUP_ID))
                .thenReturn(mIncognitoTabModel);
        // The header card says collapsed while the owner TabModel mock says expanded, so the tap
        // expands.

        mMediator.toggleTabGroupExpansion(TAB_GROUP_ID);

        verify(mIncognitoTabModel)
                .setTabGroupCollapsed(TAB_GROUP_ID, /* isCollapsed= */ false, /* animate= */ false);
        verify(mTabModel, never()).setTabGroupCollapsed(any(), anyBoolean(), anyBoolean());
    }

    private void mockTabIndexes(Tab... tabs) {
        for (int i = 0; i < tabs.length; i++) {
            Tab tab = tabs[i];
            when(mTabModel.getTabAt(i)).thenReturn(tab);
            when(mTabModel.indexOf(tab)).thenReturn(i);
        }
        when(mTabModel.getCount()).thenReturn(tabs.length);
    }

    private void mockRepresentativeTabs(Tab... representativeTabs) {
        when(mTabModel.getIndividualTabAndGroupCount()).thenReturn(representativeTabs.length);
        for (int i = 0; i < representativeTabs.length; i++) {
            when(mTabModel.getRepresentativeTabAt(i)).thenReturn(representativeTabs[i]);
            if (representativeTabs[i] != null) {
                Mockito.lenient()
                        .when(mTabModel.representativeIndexOf(representativeTabs[i]))
                        .thenReturn(i);
            }
        }
    }

    private Tab prepareTab(int id, String title, GURL url) {
        Tab tab = TabUiUnitTestUtils.prepareTab(id, title, url);
        when(tab.getView()).thenReturn(mTabView);
        when(tab.isIncognito()).thenReturn(true);
        when(tab.getTitle()).thenReturn(title);
        when(tab.getAlertState()).thenReturn(TabAlert.NONE);
        int count = mTabModel.getCount();
        when(mTabModel.getTabAt(count)).thenReturn(tab);
        when(mTabModel.getCount()).thenReturn(count);
        when(mTabModel.getTabById(id)).thenReturn(tab);
        when(mIncognitoTabModel.getTabById(id)).thenReturn(tab);
        when(tab.getProfile()).thenReturn(mProfile);
        return tab;
    }

    private SavedTabGroup prepareSavedTabGroup(
            String syncId, String title, @TabGroupColorId int colorId, int numTabs) {
        List<SavedTabGroupTab> savedTabs = new ArrayList<>();
        for (int i = 0; i < numTabs; i++) {
            savedTabs.add(new SavedTabGroupTab());
        }

        SavedTabGroup savedTabGroup = new SavedTabGroup();
        savedTabGroup.syncId = syncId;
        savedTabGroup.title = title;
        savedTabGroup.color = colorId;
        savedTabGroup.savedTabs = savedTabs;
        return savedTabGroup;
    }

    private void prepareViewHolder(
            SimpleRecyclerViewAdapter.ViewHolder viewHolder, int id, int position) {
        viewHolder.model =
                new PropertyModel.Builder(TabProperties.ALL_KEYS_TAB_GRID)
                        .with(TabProperties.TAB_ID, id)
                        .with(CARD_TYPE, TAB)
                        .build();
        when(viewHolder.getAdapterPosition()).thenReturn(position);
    }

    private RecyclerView.ViewHolder prepareFakeViewHolder(View itemView, int index) {
        RecyclerView.ViewHolder viewHolder = new RecyclerView.ViewHolder(itemView) {};
        when(mRecyclerView.findViewHolderForAdapterPosition(index)).thenReturn(viewHolder);
        return viewHolder;
    }

    private TabGridItemTouchHelperCallback getItemTouchHelperCallback() {
        return (TabGridItemTouchHelperCallback) mMediator.getItemTouchHelperCallback(0f, 0f, 0f);
    }

    private void setUpTabListMediator(@TabListMediatorType int type, @TabListMode int mode) {
        if (mMediator != null) {
            mMediator.resetWithListOfTabs(null, null, false);
            mMediator.destroy();
            mMediator = null;
        }
        doNothing().when(mTabModel).addTabGroupObserver(mTabGroupObserverCaptor.capture());
        doNothing().when(mTabModel).addObserver(mTabModelObserverCaptor.capture());

        UngroupBarStatusHandler handler =
                type == TabListMediatorType.TAB_GRID_DIALOG ? mUngroupBarStatusHandler : null;
        mThumbnailProvider = mode == TabListMode.GRID ? getTabThumbnailCallback() : null;
        @TabComponentId
        int componentId =
                type == TabListMediatorType.VERTICAL_TABS
                        ? TabComponentId.VERTICAL_TABS
                        : TabComponentId.GRID_TAB_SWITCHER;

        @TabListLayoutType int layoutType = TabListLayoutType.FLAT;
        if (type == TabListMediatorType.VERTICAL_TABS) {
            layoutType = TabListLayoutType.NESTED;
        } else if (type == TabListMediatorType.TAB_SWITCHER) {
            layoutType = TabListLayoutType.GROUPED;
        }
        // Reuse pre-configured TabListConfig if it matches the target layout; otherwise
        // derive defaults.
        boolean hasMatchingConfig =
                mTabListConfig != null && mTabListConfig.layoutType == layoutType;
        @UiType
        int tabUiType =
                hasMatchingConfig
                        ? mTabListConfig.tabUiType
                        : (mode == TabListMode.BOTTOM_STRIP ? UiType.STRIP : UiType.TAB);
        boolean supportsTabGroups =
                hasMatchingConfig
                        ? mTabListConfig.supportsTabGroups
                        : (layoutType != TabListLayoutType.FLAT);
        boolean supportsMessageCards =
                hasMatchingConfig
                        ? mTabListConfig.supportsMessageCards
                        : (type == TabListMediatorType.TAB_SWITCHER);
        boolean supportsModifierMultiSelect =
                hasMatchingConfig
                        ? mTabListConfig.supportsModifierMultiSelect
                        : (type == TabListMediatorType.VERTICAL_TABS);
        boolean supportsTabLoadingState =
                hasMatchingConfig
                        ? mTabListConfig.supportsTabLoadingState
                        : (type == TabListMediatorType.VERTICAL_TABS);
        boolean supportsShrinkCloseAnimation =
                hasMatchingConfig
                        ? mTabListConfig.supportsShrinkCloseAnimation
                        : (mode == TabListMode.GRID);
        boolean supportsTabContextClick =
                hasMatchingConfig
                        ? mTabListConfig.supportsTabContextClick
                        : (type != TabListMediatorType.VERTICAL_TABS);
        boolean requiresThumbnailUpdateOnDeselect =
                hasMatchingConfig
                        ? mTabListConfig.requiresThumbnailUpdateOnDeselect
                        : (layoutType == TabListLayoutType.GROUPED);
        @TabClosingSource
        int tabClosingSource =
                hasMatchingConfig
                        ? mTabListConfig.tabClosingSource
                        : (type == TabListMediatorType.VERTICAL_TABS
                                ? TabClosingSource.VERTICAL_TAB_STRIP
                                : TabClosingSource.UNKNOWN);
        NonNullObservableSupplier<@RailCollapseState Integer> railCollapseStateSupplier =
                hasMatchingConfig ? mTabListConfig.railCollapseStateSupplier : null;
        TabHoverListener tabHoverListener =
                hasMatchingConfig ? mTabListConfig.tabHoverListener : null;
        TabUnderlineManager tabUnderlineManager =
                hasMatchingConfig
                        ? mTabListConfig.tabUnderlineManager
                        : (type == TabListMediatorType.VERTICAL_TABS ? mTabUnderlineManager : null);

        mTabListConfig =
                new TabListConfig.Builder(layoutType)
                        .setTabUiType(tabUiType)
                        .setSupportsTabGroups(supportsTabGroups)
                        .setSupportsMessageCards(supportsMessageCards)
                        .setSupportsModifierMultiSelect(supportsModifierMultiSelect)
                        .setSupportsTabLoadingState(supportsTabLoadingState)
                        .setSupportsShrinkCloseAnimation(supportsShrinkCloseAnimation)
                        .setSupportsTabContextClick(supportsTabContextClick)
                        .setRequiresThumbnailUpdateOnDeselect(requiresThumbnailUpdateOnDeselect)
                        .setTabClosingSource(tabClosingSource)
                        .setRailCollapseStateSupplier(railCollapseStateSupplier)
                        .setTabHoverListener(tabHoverListener)
                        .setTabUnderlineManager(tabUnderlineManager)
                        .build();

        mMediator =
                new MediatorBuilder()
                        .setThumbnailProvider(mThumbnailProvider)
                        .setUngroupBarStatusHandler(handler)
                        .setComponentId(componentId)
                        .setTabListConfig(mTabListConfig)
                        .build();
        TrackerFactory.setTrackerForTests(mTracker);
        mMediator.registerOrientationListener(mGridLayoutManager);

        mMediator.initWithNative(mProfile);

        initAndAssertAllProperties();
    }

    /**
     * Makes a merge onto {@code destinationTab} put it in {@code tabGroupId}, like the real
     * TabModel does, so the group creation dialog is shown for that group.
     */
    private void stubMergeOntoTab(Tab destinationTab, TabGroupId tabGroupId) {
        doAnswer(
                        invocation -> {
                            when(destinationTab.getTabGroupId()).thenReturn(tabGroupId);
                            return null;
                        })
                .when(mTabModel)
                .mergeListOfTabsToGroup(any(), eq(destinationTab), anyInt());
    }

    private void createTabGroup(List<Tab> tabs, @Nullable TabGroupId tabGroupId) {
        createTabGroup(tabs, tabGroupId, /* index= */ null);
    }

    private void createTabGroup(
            List<Tab> tabs, @Nullable TabGroupId tabGroupId, @Nullable Integer index) {
        when(mTabModel.getTabCountForGroup(tabGroupId)).thenReturn(tabs.size());
        when(mTabModel.containsTabGroup(tabGroupId)).thenReturn(true);
        when(mTabModel.getTabsInGroup(tabGroupId)).thenReturn(tabs);
        when(mTabModel.getTabGroupCollapsed(tabGroupId)).thenReturn(true);
        int firstTabId = tabs.get(0).getId();
        when(mTabModel.getGroupLastShownTabId(tabGroupId)).thenReturn(firstTabId);
        for (int i = 0; i < tabs.size(); i++) {
            Tab tab = tabs.get(i);
            when(mTabModel.getIndexOfTabInGroup(tab)).thenReturn(i);
            when(mTabModel.getRelatedTabList(tab.getId())).thenReturn(tabs);
            when(mTabModel.isTabInTabGroup(tab)).thenReturn(true);
            when(tab.getTabGroupId()).thenReturn(tabGroupId);
            if (index != null) {
                when(mTabModel.representativeIndexOf(tab)).thenReturn(index);
            }
        }
        int modelIndex = mMediator.getIndexFromTabId(firstTabId);
        if (modelIndex != TabModel.INVALID_TAB_INDEX) {
            PropertyModel model = mModelList.get(modelIndex).model;
            if (model.containsKey(TabProperties.TAB_GROUP_CARD_COLOR)) {
                model.set(TabProperties.TAB_GROUP_CARD_COLOR, TabGroupColorId.GREY);
                model.set(TabProperties.TAB_GROUP_ID, null);
            }
            model.set(TabProperties.TAB_GROUP_HEADER_ID, tabGroupId);
            @TabListLayoutType int layoutType = mTabListConfig.layoutType;
            boolean isCollapsed =
                    layoutType != TabListLayoutType.NESTED
                            || mTabModel.getTabGroupCollapsed(tabGroupId);
            model.set(TabProperties.IS_COLLAPSED, isCollapsed);
            if (layoutType == TabListLayoutType.GROUPED
                    && ChromeFeatureList.sAndroidTabUiRefactor.isEnabled()) {
                model.set(CARD_TYPE, TAB_GROUP);
            }
        }
    }

    private Tab setUpNestedLayoutWithTwoTabGroup(boolean isCollapsed) {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);
        mMediator.initWithNative(mProfile);
        mMediator.resetWithListOfTabs(null, null, false);

        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, tab3);
        createTabGroup(tabs, TAB_GROUP_ID);

        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(tabs);
        when(mTabModel.getTabGroupCollapsed(TAB_GROUP_ID)).thenReturn(isCollapsed);
        when(mTabModel.getTabGroupColorWithFallback(TAB_GROUP_ID)).thenReturn(COLOR_2);
        when(mTabModel.getTabById(TAB1_ID)).thenReturn(mTab1);
        when(mTabModel.getTabById(TAB3_ID)).thenReturn(tab3);
        mockTabIndexes(mTab1, tab3);

        mMediator.resetWithListOfTabs(List.of(mTab1), null, false);

        // Verify color initialization for nested children.
        if (!isCollapsed) {
            PropertyModel child1Model = mModelList.get(1).model;
            assertEquals(mTab1.getId(), child1Model.get(TabProperties.TAB_ID));
            assertEquals(COLOR_2, (int) child1Model.get(TabProperties.TAB_GROUP_CARD_COLOR));
            PropertyModel child3Model = mModelList.get(2).model;
            assertEquals(tab3.getId(), child3Model.get(TabProperties.TAB_ID));
            assertEquals(COLOR_2, (int) child3Model.get(TabProperties.TAB_GROUP_CARD_COLOR));
        }

        return tab3;
    }

    private void mockOptimizationGuideResponse(
            @OptimizationGuideDecision int decision, Map<GURL, Any> responses) {
        for (Map.Entry<GURL, Any> responseEntry : responses.entrySet()) {
            doAnswer(
                            (Answer<Object>)
                                    invocation -> {
                                        OptimizationGuideCallback callback =
                                                invocation.getArgument(2);
                                        callback.onOptimizationGuideDecision(
                                                decision, responseEntry.getValue());
                                        return null;
                                    })
                    .when(mOptimizationGuideBridge)
                    .canApplyOptimization(
                            eq(responseEntry.getKey()),
                            any(HintsProto.OptimizationType.class),
                            any(OptimizationGuideCallback.class));
        }
    }

    private void initWithThreeTabs() {
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, mTab2, tab3);
        mMediator.resetWithListOfTabs(tabs, null, false);
        assertThat(mModelList.size(), equalTo(3));
        assertThat(mModelList.get(0).model.get(TabProperties.IS_SELECTED), equalTo(true));
        assertThat(mModelList.get(1).model.get(TabProperties.IS_SELECTED), equalTo(false));
        assertThat(mModelList.get(2).model.get(TabProperties.IS_SELECTED), equalTo(false));
    }

    private void addSpecialItem(int index, @UiType int uiType, int itemIdentifier) {
        when(mPropertyModel.get(CARD_TYPE)).thenReturn(MESSAGE);
        if (isMessageCard(uiType)) {
            when(mPropertyModel.get(MESSAGE_TYPE)).thenReturn(itemIdentifier);
        }
        // Avoid auto-updating the layout when inserting the special card.
        when(mSpanSizeLookup.getSpanSize(anyInt())).thenReturn(1);
        mMediator.addSpecialItemToModel(index, uiType, mPropertyModel);
    }

    private void prepareTestMaybeShowPriceWelcomeMessage() {
        initAndAssertAllProperties();
        setPriceTrackingEnabledForTesting(true);
        PriceTrackingFeatures.setIsSignedInAndSyncEnabledForTesting(true);
        mPricePrefs.setBoolean(Pref.PRICE_TRACKING_PRICE_WELCOME_MESSAGE_CARD_ENABLED, true);
        PriceDrop priceDrop = new PriceDrop("1", "2");
        mPriceTabData = new PriceTabData(TAB1_ID, priceDrop);
        when(mShoppingPersistedTabData.getPriceDrop()).thenReturn(priceDrop);
    }

    private ThumbnailProvider getTabThumbnailCallback() {
        return spy(new TabContentManagerThumbnailProvider(mTabContentManager));
    }

    private static void setPriceTrackingEnabledForTesting(boolean value) {
        FeatureOverrides.enable(ChromeFeatureList.PRICE_ANNOTATIONS);
        PriceTrackingFeatures.setPriceAnnotationsEnabledForTesting(value);
    }

    private void assertAllUnset(PropertyModel model, List<PropertyKey> keys) {
        for (PropertyKey key : keys) {
            assertUnset(model, key);
        }
    }

    /** Asserts that the given key is null (aka "unset") in the given model. */
    private void assertUnset(PropertyModel model, PropertyKey propertyKey) {
        if (propertyKey instanceof ReadableObjectPropertyKey<?> objectKey) {
            assertNull(
                    "Expected property to be unset, property=" + objectKey, model.get(objectKey));
        } else {
            throw new AssertionError(
                    "Unsupported key type passed to function, add it to #assertUnset");
        }
    }

    private void setupSyncedGroup(boolean isShared) {
        SavedTabGroup savedTabGroup = new SavedTabGroup();
        savedTabGroup.title = GROUP_TITLE;
        savedTabGroup.collaborationId = isShared ? COLLABORATION_ID1 : null;
        when(mTabGroupSyncService.getGroup(any(LocalTabGroupId.class))).thenReturn(savedTabGroup);
    }

    private void updateTabAlertState(Tab tab, @TabAlert int alertState) {
        when(tab.getAlertState()).thenReturn(alertState);
        mTabObserverCaptor.getValue().onAlertStateChanged(tab, alertState);
    }

    private static ProductPrice createProductPrice(long amountMicros, String currencyCode) {
        return ProductPrice.newBuilder()
                .setCurrencyCode(currencyCode)
                .setAmountMicros(amountMicros)
                .build();
    }

    private void setUpActorState(Tab tab, @TabIndicatorStatus int status) {
        GlicEnabling.setEnabledForTesting(true);
        when(tab.isIncognito()).thenReturn(false);
        UiTabState state =
                new UiTabState(
                        tab.getId(),
                        mActorOverlayState,
                        mHandoffButtonState,
                        status,
                        tab.isIncognito(),
                        false);

        when(mActorUiTabController.getUiTabState()).thenReturn(state);
        tab.getUserDataHost().setUserData(ActorUiTabController.class, mActorUiTabController);
    }

    /** Set flags and initialize for verifying price drop behavior */
    private void prepareForPriceDrop() {
        setPriceTrackingEnabledForTesting(true);
        PriceTrackingFeatures.setIsSignedInAndSyncEnabledForTesting(true);
        PersistedTabDataConfiguration.setUseTestConfig(true);
        initAndAssertAllProperties();
    }

    /**
     * Reset mediator with non-incognito tabs which are optionally grouped
     *
     * @param isGrouped true if the tabs should be grouped.
     */
    private void resetWithRegularTabs(boolean isGrouped) {
        if (isGrouped) {
            when(mTabModel.getRelatedTabList(eq(TAB1_ID))).thenReturn(List.of(mTab1, mTab2));
            when(mTabModel.getRelatedTabList(eq(TAB2_ID))).thenReturn(List.of(mTab1, mTab2));
            when(mTab1.getTabGroupId()).thenReturn(TAB_GROUP_ID);
            when(mTab2.getTabGroupId()).thenReturn(TAB_GROUP_ID);
        } else {
            when(mTabModel.getRelatedTabList(eq(TAB1_ID))).thenReturn(List.of(mTab1));
            when(mTabModel.getRelatedTabList(eq(TAB2_ID))).thenReturn(List.of(mTab2));
            when(mTab1.getTabGroupId()).thenReturn(null);
            when(mTab2.getTabGroupId()).thenReturn(null);
        }
        List<Tab> tabs = List.of(mTab1, mTab2);
        when(mTab1.isIncognito()).thenReturn(false);
        when(mTab2.isIncognito()).thenReturn(false);
        mMediator.resetWithListOfTabs(tabs, null, false);
    }

    private void testOnMenuItemClickedCallback_CloseOrDeleteGroupInTabSwitcher(
            @IdRes int menuId,
            @Nullable ListViewTouchTracker listViewTouchTracker,
            boolean shouldAllowUndo,
            boolean shouldHideTabGroups) {
        assertTrue(menuId == R.id.close_tab_group || menuId == R.id.delete_tab_group);

        // Create tab group
        List<Tab> tabs = new ArrayList<>();
        for (int i = 0; i < mTabModel.getCount(); i++) {
            tabs.add(mTabModel.getTabAt(i));
        }
        List<Tab> group = List.of(mTab1, mTab2);
        createTabGroup(group, TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(tabs, null, false);

        // Assert that the callback performs as expected.
        assertNotNull(mModelList.get(POSITION1).model.get(TabProperties.TAB_ACTION_BUTTON_DATA));
        when(mTabModel.getTabAt(0)).thenReturn(mTab1);
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(tabs);

        // Act
        mMediator.onTabGroupMenuItemClicked(
                menuId, TAB_GROUP_ID, /* collaborationId= */ null, listViewTouchTracker);

        // Assert
        assertTrue(mModelList.get(POSITION1).model.get(TabProperties.USE_SHRINK_CLOSE_ANIMATION));
        verify(mTabModel, never()).getGroupLastShownTabId(any());
        verify(mTabRemover)
                .closeTabs(
                        eq(
                                TabClosureParams.forCloseTabGroup(mTabModel, TAB_GROUP_ID)
                                        .allowUndo(shouldAllowUndo)
                                        .hideTabGroups(shouldHideTabGroups)
                                        .build()),
                        /* allowDialog= */ eq(true),
                        any());
    }

    @Test
    public void testGetIndexFromTabIdAndGetModelFromTabId() {
        initAndAssertAllProperties();

        assertEquals(0, mMediator.getIndexFromTabId(TAB1_ID));
        assertEquals(1, mMediator.getIndexFromTabId(TAB2_ID));
        assertEquals(TabModel.INVALID_TAB_INDEX, mMediator.getIndexFromTabId(99999));

        assertEquals(mModelList.get(0).model, mMediator.getModelFromTabId(TAB1_ID));
        assertEquals(mModelList.get(1).model, mMediator.getModelFromTabId(TAB2_ID));
        assertNull(mMediator.getModelFromTabId(99999));
    }

    @Test
    public void testGetIndexFromTabGroupId_GroupCardPresent() {
        initAndAssertAllProperties();
        PropertyModel groupCardModel = mModelList.get(1).model;
        groupCardModel.set(CARD_TYPE, TAB_GROUP);
        groupCardModel.set(TabProperties.TAB_GROUP_HEADER_ID, TAB_GROUP_ID);

        assertEquals(1, mMediator.getIndexFromTabGroupId(TAB_GROUP_ID));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_TAB_UI_REFACTOR)
    public void testGetIndexFromTabGroupId_FallsBackToFirstTabInGroup() {
        initAndAssertAllProperties();
        // No group card exists, but the group's first tab is shown as a representative tab card.
        when(mTabModel.getTabsInGroup(TAB_GROUP_ID)).thenReturn(List.of(mTab2));

        assertEquals(1, mMediator.getIndexFromTabGroupId(TAB_GROUP_ID));
    }

    @Test
    public void testGetIndexFromTabGroupId_NotFound() {
        initAndAssertAllProperties();

        assertEquals(
                TabModel.INVALID_TAB_INDEX,
                mMediator.getIndexFromTabGroupId(TabGroupId.generateNew()));
    }

    // TabListDataProvider consumer tests.

    @Test
    public void testDataProvider_Destroy_RemovesObserver() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);

        mMediator.destroy();

        verify(mTabListDataProvider).removeObserver(mDataObserver);
    }

    @Test
    public void testDataProvider_ResetWithTabs_RequestsDataResetAndSkipsTabModelObserver() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);

        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);

        assertTrue(mMediator.isTrackingTabs());
        verify(mTabListDataProvider).requestDataReset();
        verify(mTabModel, never()).addObserver(any());
        verify(mTabModel, never()).addTabGroupObserver(any());
    }

    @Test
    public void testDataProvider_NullCurrentTabModel_ResetAndCallbacksWork() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mCurrentTabModelSupplier.set(null);

        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        assertTrue(mMediator.isTrackingTabs());
        verify(mTabListDataProvider).requestDataReset();

        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID)));
        assertTabIds(TAB1_ID);

        mDataObserver.onItemsInserted(List.of(createTabItem(TAB2_ID)), createTabItem(TAB1_ID));
        assertTabIds(TAB1_ID, TAB2_ID);

        mDataObserver.onItemsMoved(List.of(createTabItem(TAB2_ID)), /* after= */ null);
        assertTabIds(TAB2_ID, TAB1_ID);

        TabItem selectedTab2 =
                new TabItem(
                        TAB2_ID,
                        /* isSelected= */ true,
                        /* isPinned= */ false,
                        /* isMultiSelected= */ false,
                        /* isInForeground= */ false);
        mDataObserver.onItemUpdated(selectedTab2, PayloadType.SELECTION);
        assertTrue(mModelList.get(0).model.get(TabProperties.IS_SELECTED));

        mDataObserver.onItemsRemoved(List.of(createTabItem(TAB2_ID)));
        assertTabIds(TAB1_ID);
    }

    @Test
    public void testDataProvider_OnItemsInserted_CurrentModelNotInitialized_StillInserts() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        when(mTabModel.isTabStateInitialized()).thenReturn(false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID)));

        mDataObserver.onItemsInserted(List.of(createTabItem(TAB2_ID)), createTabItem(TAB1_ID));

        assertTabIds(TAB1_ID, TAB2_ID);
    }

    @Test
    public void testDataProvider_ResetWithNullTabs_StopsProviderAndClearsTabCards() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID)));
        mModelList.add(0, new ListItem(UiType.PRICE_MESSAGE, createMessageCardModel()));
        assertEquals(3, mModelList.size());
        clearInvocations(mTabListDataProvider);
        verify(mTab1, never()).removeObserver(mTabObserverCaptor.getValue());

        mMediator.resetWithListOfTabs(
                /* tabs= */ null, /* tabGroupSyncIds= */ null, /* quickMode= */ false);

        assertFalse(mMediator.isTrackingTabs());
        verify(mTabListDataProvider).stop();
        verify(mTabListDataProvider, never()).requestDataReset();
        verify(mTab1).removeObserver(mTabObserverCaptor.getValue());
        verify(mTabModel, never()).removeObserver(any());
        verify(mTabModel, never()).removeTabGroupObserver(any());
        // Only the non-tab item remains.
        assertEquals(1, mModelList.size());
        assertEquals(MESSAGE, mModelList.get(0).model.get(CARD_TYPE));
    }

    @Test
    public void testDataProvider_PrepareHiding_StopsProviderOnce() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);

        mMediator.prepareHiding();
        verify(mTabListDataProvider).stop();
        clearInvocations(mTabListDataProvider);

        mMediator.prepareHiding();
        assertFalse(mMediator.isTrackingTabs());
        verify(mTabListDataProvider, never()).stop();
    }

    @Test
    public void testDataProvider_PrepareHiding_NotTracking_DoesNotStopProvider() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);

        mMediator.prepareHiding();

        verify(mTabListDataProvider, never()).stop();
    }

    @Test
    public void testDataProvider_OnDataReset_NotTracking_Ignored() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);

        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID)));

        assertEquals(0, mModelList.size());
    }

    @Test
    public void testDataProvider_OnDataReset_BuildsTabCardsFromSnapshot() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);

        mDataObserver.onDataReset(List.of(createTabItem(TAB2_ID), createTabItem(TAB1_ID)));

        assertTabIds(TAB2_ID, TAB1_ID);
    }

    @Test
    public void testDataProvider_OnDataReset_ReplacesPreviousTabCards() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB2_ID), createTabItem(TAB1_ID)));

        // A second snapshot replaces the previous tab cards rather than appending to them.
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID)));

        assertTabIds(TAB1_ID);
    }

    @Test
    public void testDataProvider_OnDataReset_BuildsTabGroupCardFromSnapshot() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        createTabGroup(List.of(mTab1, newTab), TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, newTab), /* tabGroupSyncIds= */ null, /* quickMode= */ false);

        TabGroupItem groupItem =
                new TabGroupItem(TAB_GROUP_ID, /* isSelected= */ false, /* isCollapsed= */ true);

        mDataObserver.onDataReset(List.of(groupItem, createTabItem(TAB2_ID)));

        assertEquals(2, mModelList.size());
        PropertyModel groupModel = mModelList.get(0).model;
        assertTrue(TabProperties.isTabGroupHeader(groupModel));
        assertEquals(TAB_GROUP_ID, groupModel.get(TabProperties.TAB_GROUP_HEADER_ID));
        assertEquals(TAB2_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));
    }

    @Test
    public void testDataProvider_OnDataReset_InsertsAfterLeadingMessageCard() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mModelList.add(0, new ListItem(UiType.PRICE_MESSAGE, createMessageCardModel()));

        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID)));

        assertEquals(3, mModelList.size());
        assertEquals(MESSAGE, mModelList.get(0).model.get(CARD_TYPE));
        assertEquals(TAB1_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));
        assertEquals(TAB2_ID, mModelList.get(2).model.get(TabProperties.TAB_ID));
    }

    @Test
    public void testDataProvider_OnDataReset_PreservesMessageCardOnReReset() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mModelList.add(0, new ListItem(UiType.PRICE_MESSAGE, createMessageCardModel()));
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID)));

        // Re-resetting preserves the message card and keeps tabs after it.
        mDataObserver.onDataReset(List.of(createTabItem(TAB2_ID)));

        assertEquals(2, mModelList.size());
        assertEquals(MESSAGE, mModelList.get(0).model.get(CARD_TYPE));
        assertEquals(TAB2_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));
    }

    @Test
    public void testDataProvider_OnDataReset_IgnoresNullTab() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        int missingTabId = 99999;
        when(mTabModel.getTabById(missingTabId)).thenReturn(null);

        mDataObserver.onDataReset(List.of(createTabItem(missingTabId), createTabItem(TAB1_ID)));

        // The tab missing from the TabModel is skipped.
        assertTabIds(TAB1_ID);
    }

    @Test
    public void testDataProvider_OnDataReset_BuildsCardForTabFromAnotherModel() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        Tab otherModelTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        when(mTabModel.getTabById(TAB3_ID)).thenReturn(null);
        when(mTabListDataProvider.getTabById(TAB3_ID)).thenReturn(otherModelTab);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, otherModelTab), /* tabGroupSyncIds= */ null, /* quickMode= */ false);

        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB3_ID)));

        // The current TabModel doesn't have the tab, but the provider finds it.
        assertTabIds(TAB1_ID, TAB3_ID);
        assertNotNull(mModelList.get(1).model.get(TabProperties.THUMBNAIL_FETCHER));
    }

    @Test
    public void testDataProvider_PrepareHiding_RemovesObserversFromTabOfAnotherModel() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        Tab otherModelTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        when(mTabModel.getTabById(TAB3_ID)).thenReturn(null);
        when(mTabListDataProvider.getTabById(TAB3_ID)).thenReturn(otherModelTab);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, otherModelTab), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB3_ID)));
        verify(otherModelTab).addObserver(mTabObserverCaptor.getValue());

        mMediator.prepareHiding();

        // The current TabModel doesn't have the tab, but its observers are still removed.
        verify(otherModelTab).removeObserver(mTabObserverCaptor.getValue());
    }

    @Test
    public void testDataProvider_PrepareHiding_SkipsTabModelObservers() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        mMediator.resetWithListOfTabs(
                List.of(tab3), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB3_ID)));
        verify(tab3).addObserver(mTabObserverCaptor.capture());

        mMediator.prepareHiding();

        // With a provider, only per-tab observers were added, so only those are removed.
        verify(tab3).removeObserver(mTabObserverCaptor.getValue());
        verify(mTabModel, never()).removeObserver(any());
        verify(mTabModel, never()).removeTabGroupObserver(any());
    }

    @Test
    public void testDataProvider_CloseTabOfAnotherModel_ClosesThroughItsModel() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        Tab otherModelTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        when(mTabModel.getTabById(TAB3_ID)).thenReturn(null);
        when(mTabListDataProvider.getTabById(TAB3_ID)).thenReturn(otherModelTab);
        when(mTabListDataProvider.getTabModelForTabId(TAB3_ID)).thenReturn(mIncognitoTabModel);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, otherModelTab), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB3_ID)));

        closeTabFromCard(/* index= */ 1, mItemView2, TAB3_ID);

        TabClosureParams params = TabClosureParams.closeTab(otherModelTab).allowUndo(true).build();
        verify(mIncognitoTabRemover)
                .closeTabs(
                        eq(params),
                        /* allowDialog= */ eq(true),
                        mTabModelActionListenerCaptor.capture());
        verify(mTabRemover, never()).closeTabs(any(), anyBoolean(), any());
        // The after-close listener exists only if the callback found the tab from the other model.
        assertNotNull(mTabModelActionListenerCaptor.getValue());
    }

    @Test
    public void testDataProvider_CloseTabWithNoModel_DoesNotClose() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID)));
        when(mTabListDataProvider.getTabModelForTabId(TAB1_ID)).thenReturn(null);

        closeTabFromCard(/* index= */ 0, mItemView1, TAB1_ID);

        verify(mTabRemover, never()).closeTabs(any(), anyBoolean(), any());
        verify(mIncognitoTabRemover, never()).closeTabs(any(), anyBoolean(), any());
    }

    @Test
    public void testDataProvider_SelectTabOfAnotherModel_SelectsThroughItsModel() {
        // Without a click listener provider, a tap selects the tab in its TabModel directly.
        mTabListItemOnClickListenerProvider = null;
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        Tab otherModelTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        when(mTabModel.getTabById(TAB3_ID)).thenReturn(null);
        when(mTabListDataProvider.getTabById(TAB3_ID)).thenReturn(otherModelTab);
        when(mTabListDataProvider.getTabModelForTabId(TAB3_ID)).thenReturn(mIncognitoTabModel);
        when(mIncognitoTabModel.indexOf(otherModelTab)).thenReturn(2);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, otherModelTab), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB3_ID)));

        mModelList
                .get(1)
                .model
                .get(TabProperties.TAB_CLICK_LISTENER)
                .run(mItemView2, TAB3_ID, /* triggeringMotion= */ null);

        verify(mIncognitoTabModel).setIndex(eq(2), anyInt());
        verify(mTabModel, never()).setIndex(anyInt(), anyInt());
    }

    @Test
    public void testDataProvider_SelectTabWithNoModel_DoesNotSelect() {
        mTabListItemOnClickListenerProvider = null;
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID)));
        when(mTabListDataProvider.getTabModelForTabId(TAB1_ID)).thenReturn(null);

        mModelList
                .get(0)
                .model
                .get(TabProperties.TAB_CLICK_LISTENER)
                .run(mItemView1, TAB1_ID, /* triggeringMotion= */ null);

        verify(mTabModel, never()).setIndex(anyInt(), anyInt());
        verify(mIncognitoTabModel, never()).setIndex(anyInt(), anyInt());
    }

    @Test
    public void testDataProvider_GetGroupHeaderIndexForTabId_TabOfAnotherModel() {
        setUpProviderMediator(TabListLayoutType.NESTED, /* supportsModifierMultiSelect= */ false);
        Tab otherModelTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        createTabGroup(List.of(otherModelTab), TAB_GROUP_ID);
        when(mTabModel.getTabById(TAB3_ID)).thenReturn(null);
        when(mTabListDataProvider.getTabById(TAB3_ID)).thenReturn(otherModelTab);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, otherModelTab), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        TabGroupItem groupItem =
                new TabGroupItem(TAB_GROUP_ID, /* isSelected= */ false, /* isCollapsed= */ true);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), groupItem));

        assertEquals(1, mMediator.getGroupHeaderIndexForTabId(TAB3_ID));
    }

    @Test
    public void testDataProvider_GetTabModelForCard_GroupHeader_UsesGroupModel() {
        setUpProviderMediator(TabListLayoutType.NESTED, /* supportsModifierMultiSelect= */ false);
        when(mTabListDataProvider.getTabModelForTabGroupId(TAB_GROUP_ID))
                .thenReturn(mIncognitoTabModel);
        PropertyModel headerModel =
                new PropertyModel.Builder(TabProperties.ALL_KEYS_TAB_GRID)
                        .with(CARD_TYPE, TAB_GROUP)
                        .with(TabProperties.TAB_ID, TAB1_ID)
                        .with(TabProperties.TAB_GROUP_HEADER_ID, TAB_GROUP_ID)
                        .build();

        assertEquals(mIncognitoTabModel, mMediator.getTabModelForCard(headerModel));
        verify(mTabListDataProvider, never()).getTabModelForTabId(anyInt());
    }

    @Test
    public void testDataProvider_GetTabModelForCard_Tab_UsesTabModel() {
        setUpProviderMediator(TabListLayoutType.NESTED, /* supportsModifierMultiSelect= */ false);
        when(mTabListDataProvider.getTabModelForTabId(TAB3_ID)).thenReturn(mIncognitoTabModel);
        PropertyModel tabModel =
                new PropertyModel.Builder(TabProperties.ALL_KEYS_TAB_GRID)
                        .with(CARD_TYPE, TAB)
                        .with(TabProperties.TAB_ID, TAB3_ID)
                        .with(TabProperties.TAB_GROUP_ID, TAB_GROUP_ID)
                        .build();

        assertEquals(mIncognitoTabModel, mMediator.getTabModelForCard(tabModel));
        verify(mTabListDataProvider, never()).getTabModelForTabGroupId(any());
    }

    @Test
    public void testDataProvider_OnDataReset_IgnoresEmptyGroup() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        TabGroupId emptyGroupId = TabGroupId.generateNew();
        when(mTabModel.getTabsInGroup(emptyGroupId)).thenReturn(List.of());
        TabGroupItem emptyGroupItem =
                new TabGroupItem(emptyGroupId, /* isSelected= */ false, /* isCollapsed= */ true);

        mDataObserver.onDataReset(List.of(emptyGroupItem, createTabItem(TAB1_ID)));

        // The group with no tabs in the TabModel is skipped.
        assertTabIds(TAB1_ID);
    }

    @Test
    public void testDataProvider_OnDataReset_HoistsTrackPricesOnTabsCheck() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = List.of(mTab1, mTab2, tab3);
        mMediator.resetWithListOfTabs(tabs, /* tabGroupSyncIds= */ null, /* quickMode= */ false);

        setPriceTrackingEnabledForTesting(true);
        when(mIdentityManager.hasPrimaryAccount()).thenReturn(true);
        UnifiedConsentServiceBridge.setUrlKeyedAnonymizedDataCollectionEnabled(true);
        PersistedTabDataConfiguration.setUseTestConfig(true);
        when(mTab1.isIncognito()).thenReturn(false);
        when(mTab2.isIncognito()).thenReturn(false);
        when(tab3.isIncognito()).thenReturn(false);
        clearInvocations(mIdentityServicesProvider);

        mDataObserver.onDataReset(
                List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID), createTabItem(TAB3_ID)));

        assertThat(mModelList.size(), equalTo(3));
        for (int i = 0; i < 3; i++) {
            assertThat(
                    mModelList.get(i).model.get(TabProperties.SHOPPING_PERSISTED_TAB_DATA_FETCHER),
                    instanceOf(TabListMediator.ShoppingPersistedTabDataFetcher.class));
        }
        // isTrackPricesOnTabsEnabled() is evaluated once for all 3 tabs (+ 1 call from
        // isPriceWelcomeMessageCardEnabled in the coalesced updateLayout pass).
        verify(mIdentityServicesProvider, times(2)).getIdentityManager(mProfile);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC)
    public void testDataProvider_OnDataReset_SkipsRedundantActorUiUpdateInAddObservers() {
        GlicEnabling.setEnabledForTesting(true);
        when(mTab1.isIncognito()).thenReturn(false);
        when(mTab2.isIncognito()).thenReturn(false);
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        ActorUiTabController controller1 = Mockito.mock(ActorUiTabController.class);
        ActorUiTabController controller2 = Mockito.mock(ActorUiTabController.class);
        mTab1.getUserDataHost().setUserData(ActorUiTabController.class, controller1);
        mTab2.getUserDataHost().setUserData(ActorUiTabController.class, controller2);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);

        UiTabState state1 =
                new UiTabState(
                        TAB1_ID,
                        mActorOverlayState,
                        mHandoffButtonState,
                        TabIndicatorStatus.DYNAMIC,
                        /* borderGlowVisible= */ false,
                        false);
        UiTabState state2 =
                new UiTabState(
                        TAB2_ID,
                        mActorOverlayState,
                        mHandoffButtonState,
                        TabIndicatorStatus.STATIC,
                        /* borderGlowVisible= */ false,
                        false);
        when(controller1.getUiTabState()).thenReturn(state1);
        when(controller2.getUiTabState()).thenReturn(state2);
        clearInvocations(controller1, controller2);

        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID)));

        // Queried once per tab during model creation, but not again in addObserversForTab().
        verify(controller1, times(1)).getUiTabState();
        verify(controller2, times(1)).getUiTabState();
        assertEquals(state1, mModelList.get(0).model.get(TabProperties.ACTOR_UI_STATE));
        assertEquals(state2, mModelList.get(1).model.get(TabProperties.ACTOR_UI_STATE));
    }

    @Test
    public void testDataProvider_OnDataReset_UnchangedItems_PreservesTabModels() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        List<TabListItem> items = List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID));
        mDataObserver.onDataReset(items);
        PropertyModel model1 = mModelList.get(0).model;
        PropertyModel model2 = mModelList.get(1).model;

        mDataObserver.onDataReset(items);

        assertEquals(2, mModelList.size());
        assertSame(model1, mModelList.get(0).model);
        assertSame(model2, mModelList.get(1).model);
    }

    @Test
    public void testDataProvider_OnDataReset_ChangedItems_RebuildsTabModels() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID)));
        PropertyModel model1 = mModelList.get(0).model;

        mDataObserver.onDataReset(List.of(createTabItem(TAB2_ID), createTabItem(TAB1_ID)));

        assertTabIds(TAB2_ID, TAB1_ID);
        assertNotSame(model1, mModelList.get(0).model);
    }

    @Test
    public void testDataProvider_OnDataReset_UnchangedItems_PreservesGroupModel() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        createTabGroup(List.of(mTab1, newTab), TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, newTab), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        TabGroupItem groupItem =
                new TabGroupItem(TAB_GROUP_ID, /* isSelected= */ false, /* isCollapsed= */ true);
        List<TabListItem> items = List.of(groupItem, createTabItem(TAB2_ID));
        mDataObserver.onDataReset(items);
        PropertyModel groupModel = mModelList.get(0).model;
        PropertyModel tabModel = mModelList.get(1).model;

        mDataObserver.onDataReset(items);

        assertEquals(2, mModelList.size());
        assertSame(groupModel, mModelList.get(0).model);
        assertSame(tabModel, mModelList.get(1).model);
        assertEquals(TAB_GROUP_ID, groupModel.get(TabProperties.TAB_GROUP_HEADER_ID));
    }

    @Test
    public void testDataProvider_OnDataReset_UnchangedItems_UpdatesGroupColorFromProvider() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        createTabGroup(List.of(mTab1, newTab), TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, newTab), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        TabGroupItem groupItem =
                new TabGroupItem(TAB_GROUP_ID, /* isSelected= */ false, /* isCollapsed= */ true);
        List<TabListItem> items = List.of(groupItem, createTabItem(TAB2_ID));
        mDataObserver.onDataReset(items);
        // The current TabModel still reports GREY, but the provider's model has the group as BLUE.
        when(mTabListDataProvider.getTabGroupColor(TAB_GROUP_ID)).thenReturn(TabGroupColorId.BLUE);

        mDataObserver.onDataReset(items);

        assertThat(
                mModelList.get(0).model.get(TabProperties.TAB_GROUP_CARD_COLOR),
                equalTo(TabGroupColorId.BLUE));
    }

    @Test
    public void testDataProvider_Flat_GroupedTab_DoesNotReadGroupColor() {
        setUpProviderMediator(TabListLayoutType.FLAT, /* supportsModifierMultiSelect= */ false);
        when(mTab1.getTabGroupId()).thenReturn(TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        List<TabListItem> items = List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID));
        mDataObserver.onDataReset(items);

        // Unchanged items update cards in place through updateTab.
        mDataObserver.onDataReset(items);

        verify(mTabListDataProvider, never()).getTabGroupColor(any());
        verify(mTabModel, never()).getTabGroupColorWithFallback(any());
    }

    @Test
    public void testDataProvider_OnDataReset_UnchangedItems_SkipsMessageCards() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID)));
        mModelList.add(
                /* position= */ 1, new ListItem(UiType.PRICE_MESSAGE, createMessageCardModel()));
        PropertyModel model0 = mModelList.get(0).model;
        PropertyModel messageModel = mModelList.get(1).model;
        PropertyModel model2 = mModelList.get(2).model;

        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID)));

        assertEquals(3, mModelList.size());
        assertSame(model0, mModelList.get(0).model);
        assertSame(messageModel, mModelList.get(1).model);
        assertSame(model2, mModelList.get(2).model);
    }

    @Test
    public void testDataProvider_OnDataReset_UnchangedItems_UpdatesGroupTabIdWhenFirstTabChanges() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        createTabGroup(List.of(mTab1, newTab), TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, newTab), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        TabGroupItem groupItem =
                new TabGroupItem(TAB_GROUP_ID, /* isSelected= */ false, /* isCollapsed= */ true);
        List<TabListItem> items = List.of(groupItem);
        mDataObserver.onDataReset(items);
        PropertyModel groupModel = mModelList.get(0).model;
        assertEquals(TAB1_ID, groupModel.get(TabProperties.TAB_ID));

        // The group's first tab changes while the group itself stays the same.
        createTabGroup(List.of(newTab, mTab1), TAB_GROUP_ID);
        mDataObserver.onDataReset(items);

        assertEquals(1, mModelList.size());
        assertSame(groupModel, mModelList.get(0).model);
        assertEquals(TAB3_ID, groupModel.get(TabProperties.TAB_ID));
    }

    @Test
    public void testDataProvider_OnDataReset_UnchangedItems_NonQuickModeUpdatesSelectedThumbnail() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        List<TabListItem> items = List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID));
        mDataObserver.onDataReset(items);
        PropertyModel model = mModelList.get(0).model;
        model.set(TabProperties.IS_SELECTED, true);
        ThumbnailFetcher oldFetcher = model.get(TabProperties.THUMBNAIL_FETCHER);
        assertNotNull(oldFetcher);

        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(items);

        assertSame(model, mModelList.get(0).model);
        assertNotSame(oldFetcher, model.get(TabProperties.THUMBNAIL_FETCHER));
    }

    @Test
    public void testDataProvider_OnDataReset_QuickModeConsumedByFirstDataReset() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        List<TabListItem> items = List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID));
        mDataObserver.onDataReset(items);
        PropertyModel model = mModelList.get(0).model;
        model.set(TabProperties.IS_SELECTED, true);
        ThumbnailFetcher oldFetcher = model.get(TabProperties.THUMBNAIL_FETCHER);
        assertNotNull(oldFetcher);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ true);
        mDataObserver.onDataReset(items);
        assertSame(oldFetcher, model.get(TabProperties.THUMBNAIL_FETCHER));

        // A provider-driven reset without a new resetWithListOfTabs must not reuse quick mode.
        mDataObserver.onDataReset(items);

        assertSame(model, mModelList.get(0).model);
        assertNotSame(oldFetcher, model.get(TabProperties.THUMBNAIL_FETCHER));
    }

    @Test
    public void testDataProvider_OnDataReset_UnchangedItems_ReattachesTabObserversAfterHiding() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        List<TabListItem> items = List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID));
        mDataObserver.onDataReset(items);
        PropertyModel model = mModelList.get(0).model;
        verify(mTab1, times(1)).addObserver(mTabObserverCaptor.getValue());

        mMediator.prepareHiding();
        verify(mTab1, times(1)).removeObserver(mTabObserverCaptor.getValue());
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(items);

        assertSame(model, mModelList.get(0).model);
        verify(mTab1, times(2)).addObserver(mTabObserverCaptor.getValue());
        verify(mTab2, times(2)).addObserver(mTabObserverCaptor.getValue());
    }

    @Test
    public void testDataProvider_OnDataReset_NestedCollapsedGroup_SkipsMemberObservers() {
        setUpProviderMediator(TabListLayoutType.NESTED, /* supportsModifierMultiSelect= */ false);
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        Tab tab4 = prepareTab(TAB4_ID, TAB4_TITLE, TAB4_URL);
        createTabGroup(List.of(tab3, tab4), TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, tab3, tab4), /* tabGroupSyncIds= */ null, /* quickMode= */ false);

        mDataObserver.onDataReset(
                List.of(
                        createTabItem(TAB1_ID),
                        new TabGroupItem(
                                TAB_GROUP_ID, /* isSelected= */ false, /* isCollapsed= */ true)));

        assertEquals(2, mModelList.size());
        assertTrue(TabProperties.isTabGroupHeader(mModelList.get(1).model));
        verify(tab3, never()).addObserver(any());
        verify(tab4, never()).addObserver(any());
    }

    @Test
    public void testDataProvider_OnDataReset_NestedGroup_UsesItemCollapsedState() {
        setUpProviderMediator(TabListLayoutType.NESTED, /* supportsModifierMultiSelect= */ false);
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        Tab tab4 = prepareTab(TAB4_ID, TAB4_TITLE, TAB4_URL);
        createTabGroup(List.of(tab3, tab4), TAB_GROUP_ID);
        when(mTabModel.getTabGroupCollapsed(TAB_GROUP_ID)).thenReturn(false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, tab3, tab4), /* tabGroupSyncIds= */ null, /* quickMode= */ false);

        mDataObserver.onDataReset(
                List.of(
                        createTabItem(TAB1_ID),
                        new TabGroupItem(
                                TAB_GROUP_ID, /* isSelected= */ false, /* isCollapsed= */ true)));

        // The card follows the provider's item, not the TabModel.
        assertTrue(mModelList.get(1).model.get(TabProperties.IS_COLLAPSED));
    }

    @Test
    public void testDataProvider_OnDataReset_UnchangedItems_UpdatesGroupCollapsedState() {
        TabGroupItem groupItem =
                setupGroupCardInProviderMediator(
                        TabListLayoutType.NESTED, /* isCollapsed= */ false);
        PropertyModel groupModel = mModelList.get(1).model;
        assertFalse(groupModel.get(TabProperties.IS_COLLAPSED));

        mDataObserver.onDataReset(
                List.of(createTabItem(TAB1_ID), groupItem.withCollapsed(/* isCollapsed= */ true)));

        // The matching card is refreshed in place and takes the item's collapsed state.
        assertSame(groupModel, mModelList.get(1).model);
        assertTrue(groupModel.get(TabProperties.IS_COLLAPSED));
    }

    @Test
    public void testDataProvider_OnItemsInserted_NotTracking_Ignored() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);

        mDataObserver.onItemsInserted(List.of(createTabItem(TAB1_ID)), /* after= */ null);

        assertEquals(0, mModelList.size());
    }

    @Test
    public void testDataProvider_OnItemsInserted_AtStart_AttachesObserver() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID)));

        mDataObserver.onItemsInserted(List.of(createTabItem(TAB2_ID)), /* after= */ null);

        assertTabIds(TAB2_ID, TAB1_ID);
        verify(mTab2).addObserver(mTabObserverCaptor.getValue());
    }

    @Test
    public void testDataProvider_OnItemsInserted_AfterTabItem_AttachesObserver() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2, tab3), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID)));

        mDataObserver.onItemsInserted(List.of(createTabItem(TAB3_ID)), createTabItem(TAB1_ID));

        assertTabIds(TAB1_ID, TAB3_ID, TAB2_ID);
        verify(tab3).addObserver(mTabObserverCaptor.getValue());
    }

    @Test
    public void testDataProvider_OnItemsInserted_AfterTabGroupItem_InsertsContiguously() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        Tab tab4 = prepareTab(TAB4_ID, TAB4_TITLE, TAB4_URL);
        createTabGroup(List.of(mTab1), TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2, tab3, tab4),
                /* tabGroupSyncIds= */ null,
                /* quickMode= */ false);
        TabGroupItem groupItem =
                new TabGroupItem(TAB_GROUP_ID, /* isSelected= */ false, /* isCollapsed= */ false);
        mDataObserver.onDataReset(List.of(groupItem, createTabItem(TAB2_ID)));

        // Simulates expanding the group into its member tabs.
        mDataObserver.onItemsInserted(
                List.of(createTabItem(TAB3_ID), createTabItem(TAB4_ID)), groupItem);

        assertEquals(4, mModelList.size());
        assertTrue(TabProperties.isTabGroupHeader(mModelList.get(0).model));
        assertEquals(TAB3_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));
        assertEquals(TAB4_ID, mModelList.get(2).model.get(TabProperties.TAB_ID));
        assertEquals(TAB2_ID, mModelList.get(3).model.get(TabProperties.TAB_ID));
        verify(tab3).addObserver(mTabObserverCaptor.getValue());
        verify(tab4).addObserver(mTabObserverCaptor.getValue());
    }

    @Test
    public void testDataProvider_OnItemsInserted_TabGroupItem_AttachesGroupMemberObservers() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        Tab tab4 = prepareTab(TAB4_ID, TAB4_TITLE, TAB4_URL);
        createTabGroup(List.of(tab3, tab4), TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, tab3, tab4), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID)));
        // Only the provider knows the group's tabs, as when the group is in another TabModel.
        when(mTabModel.getTabsInGroup(any())).thenReturn(List.of());
        when(mTabListDataProvider.getTabsInGroup(TAB_GROUP_ID)).thenReturn(List.of(tab3, tab4));

        mDataObserver.onItemsInserted(
                List.of(
                        new TabGroupItem(
                                TAB_GROUP_ID, /* isSelected= */ false, /* isCollapsed= */ true)),
                createTabItem(TAB1_ID));

        assertEquals(2, mModelList.size());
        assertEquals(TAB1_ID, mModelList.get(0).model.get(TabProperties.TAB_ID));
        assertTrue(TabProperties.isTabGroupHeader(mModelList.get(1).model));
        assertEquals(TAB_GROUP_ID, mModelList.get(1).model.get(TabProperties.TAB_GROUP_HEADER_ID));
        verify(tab3).addObserver(mTabObserverCaptor.getValue());
        verify(tab4).addObserver(mTabObserverCaptor.getValue());
    }

    @Test
    public void testDataProvider_OnItemsInserted_TabGroupItem_NestedLayout_SkipsObservers() {
        setUpProviderMediator(TabListLayoutType.NESTED, /* supportsModifierMultiSelect= */ false);
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        Tab tab4 = prepareTab(TAB4_ID, TAB4_TITLE, TAB4_URL);
        createTabGroup(List.of(tab3, tab4), TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, tab3, tab4), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID)));

        mDataObserver.onItemsInserted(
                List.of(
                        new TabGroupItem(
                                TAB_GROUP_ID, /* isSelected= */ false, /* isCollapsed= */ true)),
                createTabItem(TAB1_ID));

        assertEquals(2, mModelList.size());
        assertTrue(TabProperties.isTabGroupHeader(mModelList.get(1).model));
        // The nested layout does not represent group children with group cards.
        verify(tab3, never()).addObserver(any());
        verify(tab4, never()).addObserver(any());
    }

    @Test
    public void testDataProvider_OnItemsMoved_NotTracking_Ignored() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mModelList.add(createTabListItem(TAB1_ID));
        mModelList.add(createTabListItem(TAB2_ID));

        mDataObserver.onItemsMoved(List.of(createTabItem(TAB1_ID)), createTabItem(TAB2_ID));

        assertTabIds(TAB1_ID, TAB2_ID);
    }

    @Test
    public void testDataProvider_OnItemsMoved_TabItem_MovesDown() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2, tab3), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(
                List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID), createTabItem(TAB3_ID)));

        mDataObserver.onItemsMoved(List.of(createTabItem(TAB1_ID)), createTabItem(TAB3_ID));

        assertTabIds(TAB2_ID, TAB3_ID, TAB1_ID);
    }

    @Test
    public void testDataProvider_OnItemsMoved_TabItem_MovesUp() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2, tab3), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(
                List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID), createTabItem(TAB3_ID)));

        mDataObserver.onItemsMoved(List.of(createTabItem(TAB3_ID)), /* after= */ null);

        assertTabIds(TAB3_ID, TAB1_ID, TAB2_ID);
    }

    @Test
    public void testDataProvider_OnItemsMoved_ToStart_AfterLeadingMessageCard() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2, tab3), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mModelList.add(0, new ListItem(UiType.PRICE_MESSAGE, createMessageCardModel()));
        mDataObserver.onDataReset(
                List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID), createTabItem(TAB3_ID)));

        mDataObserver.onItemsMoved(List.of(createTabItem(TAB3_ID)), /* after= */ null);

        assertEquals(4, mModelList.size());
        assertEquals(MESSAGE, mModelList.get(0).model.get(CARD_TYPE));
        assertEquals(TAB3_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));
        assertEquals(TAB1_ID, mModelList.get(2).model.get(TabProperties.TAB_ID));
        assertEquals(TAB2_ID, mModelList.get(3).model.get(TabProperties.TAB_ID));
    }

    @Test
    public void testDataProvider_OnItemsMoved_MissingCard_Ignored() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID)));

        mDataObserver.onItemsMoved(List.of(createTabItem(TAB2_ID)), createTabItem(TAB1_ID));

        assertTabIds(TAB1_ID);
    }

    @Test
    public void testDataProvider_OnItemsMoved_TabGroupItem_MovesGroupCard() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        Tab tab4 = prepareTab(TAB4_ID, TAB4_TITLE, TAB4_URL);
        createTabGroup(List.of(tab3, tab4), TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2, tab3, tab4),
                /* tabGroupSyncIds= */ null,
                /* quickMode= */ false);
        TabGroupItem groupItem =
                new TabGroupItem(TAB_GROUP_ID, /* isSelected= */ false, /* isCollapsed= */ true);
        mDataObserver.onDataReset(
                List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID), groupItem));

        mDataObserver.onItemsMoved(List.of(groupItem), /* after= */ null);

        assertEquals(3, mModelList.size());
        assertTrue(TabProperties.isTabGroupHeader(mModelList.get(0).model));
        assertEquals(TAB_GROUP_ID, mModelList.get(0).model.get(TabProperties.TAB_GROUP_HEADER_ID));
        assertEquals(TAB1_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));
        assertEquals(TAB2_ID, mModelList.get(2).model.get(TabProperties.TAB_ID));
    }

    @Test
    public void testDataProvider_OnItemsMoved_NestedGroupWithChildren_StaysContiguous() {
        setUpProviderMediator(TabListLayoutType.NESTED, /* supportsModifierMultiSelect= */ false);
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        Tab tab4 = prepareTab(TAB4_ID, TAB4_TITLE, TAB4_URL);
        createTabGroup(List.of(tab3, tab4), TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2, tab3, tab4),
                /* tabGroupSyncIds= */ null,
                /* quickMode= */ false);
        TabGroupItem groupItem =
                new TabGroupItem(TAB_GROUP_ID, /* isSelected= */ false, /* isCollapsed= */ false);
        mDataObserver.onDataReset(
                List.of(
                        groupItem,
                        createTabItem(TAB3_ID),
                        createTabItem(TAB4_ID),
                        createTabItem(TAB1_ID),
                        createTabItem(TAB2_ID)));
        assertEquals(5, mModelList.size());

        // Simulates moving an expanded group header and its children after TAB1.
        mDataObserver.onItemsMoved(
                List.of(groupItem, createTabItem(TAB3_ID), createTabItem(TAB4_ID)),
                createTabItem(TAB1_ID));

        assertEquals(5, mModelList.size());
        assertEquals(TAB1_ID, mModelList.get(0).model.get(TabProperties.TAB_ID));
        assertTrue(TabProperties.isTabGroupHeader(mModelList.get(1).model));
        assertEquals(TAB_GROUP_ID, mModelList.get(1).model.get(TabProperties.TAB_GROUP_HEADER_ID));
        assertEquals(TAB3_ID, mModelList.get(2).model.get(TabProperties.TAB_ID));
        assertEquals(TAB4_ID, mModelList.get(3).model.get(TabProperties.TAB_ID));
        assertEquals(TAB2_ID, mModelList.get(4).model.get(TabProperties.TAB_ID));
    }

    @Test
    public void testDataProvider_OnItemsRemoved_NotTracking_Ignored() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mModelList.add(createTabListItem(TAB1_ID));
        clearInvocations(mTab1);

        mDataObserver.onItemsRemoved(List.of(createTabItem(TAB1_ID)));

        assertTabIds(TAB1_ID);
        verify(mTab1, never()).removeObserver(any());
    }

    @Test
    public void testDataProvider_OnItemUpdated_NotTracking_Ignored() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        ListItem item = createTabListItem(TAB1_ID);
        item.model.set(TabProperties.IS_SELECTED, false);
        mModelList.add(item);

        mDataObserver.onItemUpdated(
                createTabItem(TAB1_ID).withSelected(/* isSelected= */ true), PayloadType.SELECTION);

        assertFalse(item.model.get(TabProperties.IS_SELECTED));
    }

    @Test
    public void testDataProvider_OnItemsRemoved_TabItem_RemovesCardAndDetachesObserver() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID)));
        clearInvocations(mTab1, mTab2);

        mDataObserver.onItemsRemoved(List.of(createTabItem(TAB1_ID)));

        assertTabIds(TAB2_ID);
        verify(mTab1).removeObserver(mTabObserverCaptor.getValue());
        verify(mTab2, never()).removeObserver(any());
    }

    @Test
    public void
            testDataProvider_OnItemsRemoved_TabGroupItem_RemovesCardAndDetachesMemberObservers() {
        TabGroupItem groupItem =
                setupGroupCardInProviderMediator(
                        TabListLayoutType.GROUPED, /* isCollapsed= */ true);
        Tab tab3 = mTabModel.getTabById(TAB3_ID);
        Tab tab4 = mTabModel.getTabById(TAB4_ID);
        clearInvocations(mTab1, tab3, tab4);

        mDataObserver.onItemsRemoved(List.of(groupItem));

        assertTabIds(TAB1_ID);
        verify(tab3).removeObserver(mTabObserverCaptor.getValue());
        verify(tab4).removeObserver(mTabObserverCaptor.getValue());
        verify(mTab1, never()).removeObserver(any());
    }

    @Test
    public void testDataProvider_OnItemsRemoved_MissingCard_Ignored() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID)));
        clearInvocations(mTab1, mTab2);

        mDataObserver.onItemsRemoved(List.of(createTabItem(TAB2_ID)));

        assertTabIds(TAB1_ID);
        verify(mTab1, never()).removeObserver(any());
        verify(mTab2, never()).removeObserver(any());
    }

    @Test
    public void testDataProvider_OnItemsRemoved_TabMergedIntoGroup_KeepsObserver() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID)));
        // Simulates mTab1 merging into an existing group that mTab2 represents.
        when(mTab1.getTabGroupId()).thenReturn(TAB_GROUP_ID);
        clearInvocations(mTab1);

        mDataObserver.onItemsRemoved(List.of(createTabItem(TAB1_ID)));

        assertTabIds(TAB2_ID);
        // The group card still represents the tab, so it stays observed.
        verify(mTab1, never()).removeObserver(any());
    }

    @Test
    public void testDataProvider_OnItemsRemoved_TabOfAnotherModelMergedIntoGroup_KeepsObserver() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        Tab otherModelTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        when(mTabModel.getTabById(TAB3_ID)).thenReturn(null);
        when(mTabListDataProvider.getTabById(TAB3_ID)).thenReturn(otherModelTab);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, otherModelTab), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB3_ID)));
        when(otherModelTab.getTabGroupId()).thenReturn(TAB_GROUP_ID);
        clearInvocations(otherModelTab);

        mDataObserver.onItemsRemoved(List.of(createTabItem(TAB3_ID)));

        assertTabIds(TAB1_ID);
        verify(otherModelTab, never()).removeObserver(any());
    }

    @Test
    public void testDataProvider_OnItemsRemoved_TabGoneFromModel_DetachesObserver() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID)));
        // The tab is gone from the TabModel, so it's found through the observer manager and
        // detached even though it looks grouped.
        when(mTabModel.getTabById(TAB1_ID)).thenReturn(null);
        when(mTab1.getTabGroupId()).thenReturn(TAB_GROUP_ID);
        clearInvocations(mTab1);

        mDataObserver.onItemsRemoved(List.of(createTabItem(TAB1_ID)));

        assertTabIds(TAB2_ID);
        verify(mTab1).removeObserver(mTabObserverCaptor.getValue());
    }

    @Test
    public void testDataProvider_OnItemsRemoved_ExpandedNestedGroup_RemovesAllCards() {
        setUpProviderMediator(TabListLayoutType.NESTED, /* supportsModifierMultiSelect= */ false);
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        Tab tab4 = prepareTab(TAB4_ID, TAB4_TITLE, TAB4_URL);
        createTabGroup(List.of(tab3, tab4), TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2, tab3, tab4),
                /* tabGroupSyncIds= */ null,
                /* quickMode= */ false);
        TabGroupItem groupItem =
                new TabGroupItem(TAB_GROUP_ID, /* isSelected= */ false, /* isCollapsed= */ false);
        mDataObserver.onDataReset(
                List.of(
                        groupItem,
                        createTabItem(TAB3_ID),
                        createTabItem(TAB4_ID),
                        createTabItem(TAB1_ID),
                        createTabItem(TAB2_ID)));
        assertEquals(5, mModelList.size());
        clearInvocations(tab3, tab4);

        // An expanded group is removed as one run, header then its tabs.
        mDataObserver.onItemsRemoved(
                List.of(groupItem, createTabItem(TAB3_ID), createTabItem(TAB4_ID)));

        assertTabIds(TAB1_ID, TAB2_ID);
        assertEquals(2, mModelList.size());
        verify(tab3).removeObserver(mTabObserverCaptor.getValue());
        verify(tab4).removeObserver(mTabObserverCaptor.getValue());
    }

    @Test
    public void testDataProvider_OnTabClosureUndone_RecordsUndoMetric() {
        var userActionTester = new UserActionTester();
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID)));
        closeTabFromCard(/* index= */ 0, mItemView1, TAB1_ID);

        mDataObserver.onTabClosureUndone(TAB1_ID);

        assertTrue(userActionTester.getActions().contains("GridTabSwitch.UndoCloseTab"));
        userActionTester.tearDown();
    }

    @Test
    public void testDataProvider_OnTabClosureCommitted_ClearsUndoTracking() {
        var userActionTester = new UserActionTester();
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID)));
        closeTabFromCard(/* index= */ 0, mItemView1, TAB1_ID);

        mDataObserver.onTabClosureCommitted(TAB1_ID);
        mDataObserver.onTabClosureUndone(TAB1_ID);

        assertFalse(userActionTester.getActions().contains("GridTabSwitch.UndoCloseTab"));
        userActionTester.tearDown();
    }

    @Test
    public void testDataProvider_OnTabDestroyed_DetachesObservers() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID)));
        clearInvocations(mTab1, mTab2);

        mTabObserverCaptor.getValue().onDestroyed(mTab1);

        verify(mTab1).removeObserver(mTabObserverCaptor.getValue());
        verify(mTab2, never()).removeObserver(any());
    }

    @Test
    public void testDataProvider_OnItemUpdated_Title_UpdatesGroupCardTitle() {
        TabGroupItem groupItem =
                setupGroupCardInProviderMediator(
                        TabListLayoutType.GROUPED, /* isCollapsed= */ true);
        // Only the provider's model has the title, not the current TabModel.
        when(mTabListDataProvider.getTabGroupTitle(TAB_GROUP_ID))
                .thenReturn(CUSTOMIZED_DIALOG_TITLE1);
        assertThat(
                mModelList.get(1).model.get(TabProperties.TITLE),
                not(equalTo(CUSTOMIZED_DIALOG_TITLE1)));

        mDataObserver.onItemUpdated(groupItem, PayloadType.TITLE);

        assertThat(
                mModelList.get(1).model.get(TabProperties.TITLE),
                equalTo(CUSTOMIZED_DIALOG_TITLE1));
    }

    @Test
    public void testDataProvider_OnItemUpdated_Color_UpdatesGroupCardColor() {
        TabGroupItem groupItem =
                setupGroupCardInProviderMediator(
                        TabListLayoutType.GROUPED, /* isCollapsed= */ true);
        when(mTabListDataProvider.getTabGroupColor(TAB_GROUP_ID)).thenReturn(TabGroupColorId.BLUE);
        assertThat(
                mModelList.get(1).model.get(TabProperties.TAB_GROUP_CARD_COLOR),
                not(equalTo(TabGroupColorId.BLUE)));

        mDataObserver.onItemUpdated(groupItem, PayloadType.COLOR);

        assertThat(
                mModelList.get(1).model.get(TabProperties.TAB_GROUP_CARD_COLOR),
                equalTo(TabGroupColorId.BLUE));
    }

    @Test
    public void testDataProvider_OnItemUpdated_Collapsed_UpdatesGroupCardIsCollapsed() {
        TabGroupItem groupItem =
                setupGroupCardInProviderMediator(
                        TabListLayoutType.NESTED, /* isCollapsed= */ false);
        assertFalse(mModelList.get(1).model.get(TabProperties.IS_COLLAPSED));
        int sizeBeforeUpdate = mModelList.size();

        mDataObserver.onItemUpdated(
                groupItem.withCollapsed(/* isCollapsed= */ true), PayloadType.COLLAPSED);

        assertTrue(mModelList.get(1).model.get(TabProperties.IS_COLLAPSED));
        assertEquals(sizeBeforeUpdate, mModelList.size());
    }

    @Test
    public void testDataProvider_OnItemUpdated_TabGroupOrder_RefreshesGroupThumbnail() {
        TabGroupItem groupItem =
                setupGroupCardInProviderMediator(
                        TabListLayoutType.GROUPED, /* isCollapsed= */ true);
        ThumbnailFetcher oldFetcher = mModelList.get(1).model.get(TabProperties.THUMBNAIL_FETCHER);
        assertNotNull(oldFetcher);

        mDataObserver.onItemUpdated(groupItem, PayloadType.TAB_GROUP_ORDER);

        ThumbnailFetcher newFetcher = mModelList.get(1).model.get(TabProperties.THUMBNAIL_FETCHER);
        assertNotNull(newFetcher);
        assertNotSame(oldFetcher, newFetcher);
    }

    @Test
    public void testDataProvider_OnItemUpdated_TabGroupOrder_Nested_KeepsThumbnail() {
        TabGroupItem groupItem =
                setupGroupCardInProviderMediator(
                        TabListLayoutType.NESTED, /* isCollapsed= */ false);
        PropertyModel groupModel = mModelList.get(1).model;
        ThumbnailFetcher before = groupModel.get(TabProperties.THUMBNAIL_FETCHER);
        assertNotNull(before);

        mDataObserver.onItemUpdated(groupItem, PayloadType.TAB_GROUP_ORDER);

        assertSame(before, groupModel.get(TabProperties.THUMBNAIL_FETCHER));
    }

    @Test
    public void testDataProvider_OnItemUpdated_GroupMembership_UpdatesGroupCardTitle() {
        TabGroupItem groupItem =
                setupGroupCardInProviderMediator(
                        TabListLayoutType.GROUPED, /* isCollapsed= */ true);
        Tab tab3 = mTabModel.getTabById(TAB3_ID);
        Tab tab4 = mTabModel.getTabById(TAB4_ID);
        assertThat(mModelList.get(1).model.get(TabProperties.TITLE), equalTo("2 tabs"));
        // Simulates mTab2 joining the group.
        when(mTabListDataProvider.getTabsInGroup(TAB_GROUP_ID))
                .thenReturn(List.of(tab3, tab4, mTab2));

        mDataObserver.onItemUpdated(groupItem, PayloadType.GROUP_MEMBERSHIP);

        assertThat(mModelList.get(1).model.get(TabProperties.TITLE), equalTo("3 tabs"));
        assertEquals(2, mModelList.size());

        // A closing member isn't counted in the default title.
        when(mTab2.isClosing()).thenReturn(true);
        mDataObserver.onItemUpdated(groupItem, PayloadType.GROUP_MEMBERSHIP);

        assertThat(mModelList.get(1).model.get(TabProperties.TITLE), equalTo("2 tabs"));
    }

    @Test
    public void testDataProvider_OnItemUpdated_GroupMembership_DetachesClosedMember() {
        TabGroupItem groupItem =
                setupGroupCardInProviderMediator(
                        TabListLayoutType.GROUPED, /* isCollapsed= */ true);
        Tab tab3 = mTabModel.getTabById(TAB3_ID);
        Tab tab4 = mTabModel.getTabById(TAB4_ID);
        // Simulates tab4 closing (pending undo): it keeps its group id but leaves the group's tabs.
        // Only the provider sees it leave. The current TabModel still lists it.
        when(mTabListDataProvider.getTabsInGroup(TAB_GROUP_ID)).thenReturn(List.of(tab3));
        clearInvocations(mTab1, tab3, tab4);

        mDataObserver.onItemUpdated(groupItem, PayloadType.GROUP_MEMBERSHIP);

        verify(tab4).removeObserver(mTabObserverCaptor.getValue());
        verify(tab3, never()).removeObserver(any());
        verify(mTab1, never()).removeObserver(any());
        assertEquals(2, mModelList.size());
    }

    @Test
    public void testDataProvider_GroupCardDescriptions_EmptyWhenProviderHasNoTabs() {
        setupGroupCardInProviderMediator(TabListLayoutType.GROUPED, /* isCollapsed= */ true);
        // The current TabModel still has the group's tabs, but the provider has none.
        when(mTabListDataProvider.getTabCountForGroup(TAB_GROUP_ID)).thenReturn(0);
        PropertyModel groupModel = mModelList.get(1).model;

        assertEquals(
                "",
                groupModel.get(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER).resolve(mContext));
        assertEquals(
                "",
                groupModel
                        .get(TabProperties.ACTION_BUTTON_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext));
    }

    @Test
    public void testDataProvider_GroupCardDescriptions_UseProviderGroupColorAndTitle() {
        setupGroupCardInProviderMediator(TabListLayoutType.GROUPED, /* isCollapsed= */ true);
        // The current TabModel reports GREY and no title, but the provider's model has the group
        // as BLUE with a title.
        when(mTabListDataProvider.getTabGroupColor(TAB_GROUP_ID)).thenReturn(TabGroupColorId.BLUE);
        when(mTabListDataProvider.getTabGroupTitle(TAB_GROUP_ID))
                .thenReturn(CUSTOMIZED_DIALOG_TITLE1);
        String blueDesc =
                mResources.getString(
                        TabGroupColorPickerUtils.getTabGroupColorPickerItemColorAccessibilityString(
                                TabGroupColorId.BLUE));
        PropertyModel groupModel = mModelList.get(1).model;

        String contentDesc =
                groupModel
                        .get(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext)
                        .toString();
        assertTrue(contentDesc.contains(blueDesc));
        assertTrue(contentDesc.contains(CUSTOMIZED_DIALOG_TITLE1));
        String actionButtonDesc =
                groupModel
                        .get(TabProperties.ACTION_BUTTON_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext)
                        .toString();
        assertTrue(actionButtonDesc.contains(blueDesc));
        assertTrue(actionButtonDesc.contains(CUSTOMIZED_DIALOG_TITLE1));
    }

    @Test
    public void testDataProvider_GroupHeaderContextMenuAction_UsesProviderGroupTitle() {
        setupGroupCardInProviderMediator(TabListLayoutType.GROUPED, /* isCollapsed= */ true);
        // The card has no title yet, and only the provider's model has the group's title.
        mModelList.get(1).model.set(TabProperties.TITLE, "");
        when(mTabListDataProvider.getTabGroupTitle(TAB_GROUP_ID))
                .thenReturn(CUSTOMIZED_DIALOG_TITLE1);
        when(mItemView1.getContext()).thenReturn(mContext);
        when(mItemView1.getParent()).thenReturn(mRecyclerView);
        when(mRecyclerView.getChildAdapterPosition(mItemView1)).thenReturn(1);
        mMediator.setupAccessibilityDelegate(mTabGridAccessibilityHelper);

        mMediator
                .getAccessibilityDelegateForTesting()
                .onInitializeAccessibilityNodeInfo(mItemView1, mAccessibilityNodeInfo);

        ArgumentCaptor<AccessibilityAction> actionCaptor =
                ArgumentCaptor.forClass(AccessibilityAction.class);
        verify(mAccessibilityNodeInfo, atLeastOnce()).addAction(actionCaptor.capture());
        String expectedLabel =
                mContext.getString(
                        R.string.tab_group_menu_accessibility_text, CUSTOMIZED_DIALOG_TITLE1);
        assertTrue(
                actionCaptor.getAllValues().stream()
                        .anyMatch(
                                a ->
                                        a.getId() == R.id.tab_context_menu
                                                && expectedLabel.equals(a.getLabel())));
    }

    @EnableFeatures(ChromeFeatureList.GLIC)
    @Test
    public void testDataProvider_OnItemsInserted_TabGroupItem_ThumbnailUsesProviderGroupTabs() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        Tab tab4 = prepareTab(TAB4_ID, TAB4_TITLE, TAB4_URL);
        createTabGroup(List.of(tab3, tab4), TAB_GROUP_ID);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, tab3, tab4), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID)));
        setUpActorState(tab4, TabIndicatorStatus.DYNAMIC);
        // Only the provider has the group, as when it's in another TabModel.
        when(mTabModel.containsTabGroup(any())).thenReturn(false);
        when(mTabModel.getTabsInGroup(any())).thenReturn(List.of());
        when(mTabListDataProvider.getTabsInGroup(TAB_GROUP_ID)).thenReturn(List.of(tab3, tab4));
        when(mTabListDataProvider.getTabGroupColor(TAB_GROUP_ID)).thenReturn(COLOR_2);

        mDataObserver.onItemsInserted(
                List.of(
                        new TabGroupItem(
                                TAB_GROUP_ID, /* isSelected= */ false, /* isCollapsed= */ true)),
                createTabItem(TAB1_ID));

        assertThat(
                mModelList.get(1).model.get(TabProperties.TAB_GROUP_CARD_COLOR), equalTo(COLOR_2));
        ArgumentCaptor<MultiThumbnailMetadata> metadataCaptor =
                ArgumentCaptor.forClass(MultiThumbnailMetadata.class);
        mModelList
                .get(1)
                .model
                .get(TabProperties.THUMBNAIL_FETCHER)
                .fetch(new Size(100, 100), /* isSelected= */ false, d -> {});
        verify(mThumbnailProvider, atLeastOnce())
                .getTabThumbnailWithCallback(metadataCaptor.capture(), any(), anyBoolean(), any());
        assertEquals(TAB_GROUP_ID, metadataCaptor.getValue().tabGroupId);
        assertEquals(List.of(TAB4_ID), metadataCaptor.getValue().actingTabIds);
        assertEquals(Integer.valueOf(COLOR_2), metadataCaptor.getValue().tabGroupColor);
    }

    @Test
    public void testDataProvider_GroupCard_UsesProviderIncognito() {
        // Only the provider says incognito; the current TabModel doesn't.
        when(mTabListDataProvider.isIncognitoBranded()).thenReturn(true);
        when(mTabListDataProvider.isOffTheRecord()).thenReturn(true);
        when(mTabListDataProvider.getProfile()).thenReturn(mProfile);

        setupGroupCardInProviderMediator(TabListLayoutType.GROUPED, /* isCollapsed= */ true);
        PropertyModel groupModel = mModelList.get(1).model;

        // Group menu: created on bind, with the incognito Profile's collaboration service.
        verify(mTabListDataProvider).getProfile();
        // Color dot.
        assertTrue(
                groupModel
                        .get(TabProperties.TAB_GROUP_COLOR_VIEW_PROVIDER)
                        .isIncognitoForTesting());
        // Thumbnail.
        groupModel
                .get(TabProperties.THUMBNAIL_FETCHER)
                .fetch(new Size(100, 100), /* isSelected= */ false, d -> {});
        verify(mThumbnailProvider, atLeastOnce())
                .getTabThumbnailWithCallback(
                        mMultiThumbnailMetadataCaptor.capture(), any(), anyBoolean(), any());
        assertTrue(mMultiThumbnailMetadataCaptor.getValue().isIncognito);
    }

    @Test
    public void testTabGroupOverflowMenu_NonIncognitoOffTheRecord() {
        Profile otrProfile = Mockito.mock(Profile.class);
        CollaborationService otrCollaborationService = Mockito.mock(CollaborationService.class);
        ServiceStatus otrServiceStatus = Mockito.mock(ServiceStatus.class);
        when(otrServiceStatus.isAllowedToJoin()).thenReturn(false);
        when(otrServiceStatus.isAllowedToCreate()).thenReturn(false);
        when(otrCollaborationService.getServiceStatus()).thenReturn(otrServiceStatus);
        CollaborationServiceFactory.setForTesting(otrCollaborationService);

        when(mServiceStatus.isAllowedToCreate()).thenReturn(true);
        when(mTabModel.isOffTheRecord()).thenReturn(true);
        when(mTabModel.getProfile()).thenReturn(otrProfile);
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> group1 = List.of(mTab2, tab3);
        createTabGroup(group1, TAB_GROUP_ID);

        mMediator.resetWithListOfTabs(group1, /* tabGroupSyncIds= */ null, /* quickMode= */ false);

        TabListGroupMenuCoordinator menuCoordinator = mMediator.getTabListGroupMenuCoordinator();
        assertNotNull(menuCoordinator);
        ModelList menuItems = new ModelList();
        menuCoordinator.configureMenuItemsForTesting(menuItems, TAB_GROUP_ID);

        assertEquals(3, menuItems.size());
        assertEquals(
                R.id.close_tab_group,
                menuItems.get(0).model.get(ListMenuItemProperties.MENU_ITEM_ID));
        assertEquals(
                R.id.edit_group_name,
                menuItems.get(1).model.get(ListMenuItemProperties.MENU_ITEM_ID));
        assertEquals(
                R.id.ungroup_tab, menuItems.get(2).model.get(ListMenuItemProperties.MENU_ITEM_ID));
        assertEquals(
                BrowserUiListMenuUtils.getDefaultTextAppearanceStyle(),
                menuItems.get(0).model.get(ListMenuItemProperties.TEXT_APPEARANCE_ID));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.DATA_SHARING})
    public void testDataProvider_SharedGroupDescription_UsesProviderOffTheRecord() {
        when(mProfile.isOffTheRecord()).thenReturn(false);
        when(mTabGroupSyncFeaturesJniMock.isTabGroupSyncEnabled(mProfile)).thenReturn(true);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        setupSyncedGroup(/* isShared= */ true);
        // Only the provider says off the record, so the shared group isn't described as shared.
        when(mTabListDataProvider.isOffTheRecord()).thenReturn(true);
        when(mTabListDataProvider.getProfile()).thenReturn(mProfile);

        setupGroupCardInProviderMediator(TabListLayoutType.GROUPED, /* isCollapsed= */ true);

        String expected =
                mResources.getString(
                        R.string
                                .accessibility_open_tab_group_overflow_menu_with_group_name_with_color,
                        TabGroupTitleUtils.getDefaultTitle(mActivity, /* numRelatedTabs= */ 2),
                        mResources.getString(
                                TabGroupColorPickerUtils
                                        .getTabGroupColorPickerItemColorAccessibilityString(
                                                TabGroupColorId.GREY)));
        assertThat(
                mModelList
                        .get(1)
                        .model
                        .get(TabProperties.ACTION_BUTTON_DESCRIPTION_TEXT_RESOLVER)
                        .resolve(mContext),
                equalTo(expected));
    }

    @Test
    public void testDataProvider_UpdateLayout_UsesProviderOffTheRecord() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID)));
        addSpecialItem(1, UiType.PRICE_MESSAGE, PRICE_MESSAGE);
        doAnswer(
                        invocation -> {
                            int position = invocation.getArgument(0);
                            int itemType = mModelList.get(position).type;
                            if (itemType == UiType.PRICE_MESSAGE) {
                                return mGridLayoutManager.getSpanCount();
                            }
                            return 1;
                        })
                .when(mSpanSizeLookup)
                .getSpanSize(anyInt());
        setPriceTrackingEnabledForTesting(true);
        PriceTrackingFeatures.setIsSignedInAndSyncEnabledForTesting(true);
        mPricePrefs.setBoolean(Pref.PRICE_TRACKING_PRICE_WELCOME_MESSAGE_CARD_ENABLED, true);
        // Only the provider says off the record (non-incognito), so the price message isn't moved.
        when(mTabListDataProvider.isOffTheRecord()).thenReturn(true);

        mMediator.updateLayout();

        assertThat(mModelList.lastIndexForMessageItemFromType(PRICE_MESSAGE), equalTo(1));
    }

    @Test
    public void testDataProvider_RecordPriceAnnotationsEnabledMetrics_UsesProviderOffTheRecord() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        setPriceTrackingEnabledForTesting(true);
        PriceTrackingFeatures.setIsSignedInAndSyncEnabledForTesting(true);
        // Last recorded a day ago, so only off-the-record keeps it from recording now.
        mPricePrefs.setLong(
                Pref.PRICE_TRACKING_ANNOTATIONS_ENABLED_METRICS_TIMESTAMP,
                System.currentTimeMillis() - TimeUnit.DAYS.toMillis(1));
        // Only the provider says off the record (non-incognito).
        when(mTabListDataProvider.isOffTheRecord()).thenReturn(true);
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Commerce.PriceDrop.AnnotationsEnabled")
                        .build();

        mMediator.recordPriceAnnotationsEnabledMetrics();

        watcher.assertExpected();
    }

    @Test
    public void testDataProvider_QuickDeleteAnimation_UsesProviderGroupTabs() {
        setupGroupCardInProviderMediator(TabListLayoutType.GROUPED, /* isCollapsed= */ true);
        Tab tab3 = mTabModel.getTabById(TAB3_ID);
        Tab tab4 = mTabModel.getTabById(TAB4_ID);
        Rect tab1Rect = new Rect();
        tab1Rect.bottom = 1;
        when(mTabListRecyclerView.getRectOfCurrentThumbnail(0)).thenReturn(tab1Rect);
        Rect groupRect = new Rect();
        groupRect.bottom = 2;
        when(mTabListRecyclerView.getRectOfCurrentThumbnail(1)).thenReturn(groupRect);
        // The current TabModel only knows tab3. The provider's group also has tab4.
        when(mTabModel.getTabsInGroup(any())).thenReturn(List.of(tab3));
        when(mTabListDataProvider.getTabsInGroup(TAB_GROUP_ID)).thenReturn(List.of(tab3, tab4));
        TreeMap<Integer, List<PropertyModel>> resultMap = new TreeMap<>();

        mMediator.getOrderOfTabsForQuickDeleteAnimation(
                mTabListRecyclerView, List.of(mTab1, tab3), resultMap);

        // Only part of the group is deleted, so only tab1's card animates.
        assertThat(resultMap.keySet(), contains(1));
        assertThat(resultMap.get(1), contains(mModelList.get(0).model));
    }

    @Test
    public void testDataProvider_OnItemUpdated_GroupMembership_TabItem_JoinsGroup() {
        setUpProviderMediator(TabListLayoutType.NESTED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID)));
        assertEquals(1, mModelList.size());
        assertNull(mModelList.get(0).model.get(TabProperties.TAB_GROUP_ID));
        // Simulates mTab1 joining a group whose children stay visible in the nested layout.
        when(mTab1.getTabGroupId()).thenReturn(TAB_GROUP_ID);
        when(mTabListDataProvider.getTabGroupColor(TAB_GROUP_ID)).thenReturn(COLOR_2);

        mDataObserver.onItemUpdated(createTabItem(TAB1_ID), PayloadType.GROUP_MEMBERSHIP);

        PropertyModel model = mModelList.get(0).model;
        assertEquals(TAB_GROUP_ID, model.get(TabProperties.TAB_GROUP_ID));
        assertThat(model.get(TabProperties.TAB_GROUP_CARD_COLOR), equalTo(COLOR_2));
        // The child stays a tab card rather than turning into a group header.
        assertEquals(TAB, model.get(CARD_TYPE));
        assertNull(model.get(TabProperties.TAB_GROUP_HEADER_ID));
        assertEquals(1, mModelList.size());
    }

    @Test
    public void testDataProvider_OnItemUpdated_GroupMembership_TabItem_LeavesGroup() {
        setUpProviderMediator(TabListLayoutType.NESTED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        when(mTab1.getTabGroupId()).thenReturn(TAB_GROUP_ID);
        when(mTabListDataProvider.getTabGroupColor(TAB_GROUP_ID)).thenReturn(COLOR_2);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID)));
        assertEquals(1, mModelList.size());
        assertEquals(TAB_GROUP_ID, mModelList.get(0).model.get(TabProperties.TAB_GROUP_ID));
        // Simulates mTab1 moving out of the group.
        when(mTab1.getTabGroupId()).thenReturn(null);

        mDataObserver.onItemUpdated(createTabItem(TAB1_ID), PayloadType.GROUP_MEMBERSHIP);

        PropertyModel model = mModelList.get(0).model;
        assertNull(model.get(TabProperties.TAB_GROUP_ID));
        assertNull(model.get(TabProperties.TAB_GROUP_CARD_COLOR));
        assertEquals(TAB, model.get(CARD_TYPE));
        assertEquals(1, mModelList.size());
    }

    @Test
    public void testDataProvider_OnItemUpdated_GroupMembership_TabOfAnotherModel() {
        setUpProviderMediator(TabListLayoutType.NESTED, /* supportsModifierMultiSelect= */ false);
        Tab otherModelTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        when(mTabModel.getTabById(TAB3_ID)).thenReturn(null);
        when(mTabListDataProvider.getTabById(TAB3_ID)).thenReturn(otherModelTab);
        mMediator.resetWithListOfTabs(
                List.of(otherModelTab), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB3_ID)));
        assertNull(mModelList.get(0).model.get(TabProperties.TAB_GROUP_ID));

        when(otherModelTab.getTabGroupId()).thenReturn(TAB_GROUP_ID);
        when(mTabListDataProvider.getTabGroupColor(TAB_GROUP_ID)).thenReturn(COLOR_2);
        mDataObserver.onItemUpdated(createTabItem(TAB3_ID), PayloadType.GROUP_MEMBERSHIP);

        PropertyModel model = mModelList.get(0).model;
        assertEquals(TAB_GROUP_ID, model.get(TabProperties.TAB_GROUP_ID));
        assertThat(model.get(TabProperties.TAB_GROUP_CARD_COLOR), equalTo(COLOR_2));

        when(otherModelTab.getTabGroupId()).thenReturn(null);
        mDataObserver.onItemUpdated(createTabItem(TAB3_ID), PayloadType.GROUP_MEMBERSHIP);

        assertNull(model.get(TabProperties.TAB_GROUP_ID));
        assertNull(model.get(TabProperties.TAB_GROUP_CARD_COLOR));
    }

    @Test
    public void testDataProvider_OnItemUpdated_TabItem_NoOp() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID)));
        ListItem first = mModelList.get(0);
        ListItem second = mModelList.get(1);

        mDataObserver.onItemUpdated(createTabItem(TAB1_ID), PayloadType.TITLE);

        assertEquals(2, mModelList.size());
        assertSame(first, mModelList.get(0));
        assertSame(second, mModelList.get(1));
        assertTabIds(TAB1_ID, TAB2_ID);
    }

    @Test
    public void testDataProvider_OnItemUpdated_Selection_MovesTabSelection() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID)));
        assertEquals(2, mModelList.size());
        mModelList.get(0).model.set(TabProperties.IS_SELECTED, true);
        mModelList.get(1).model.set(TabProperties.IS_SELECTED, false);

        // Providers send the deselect before the select.
        mDataObserver.onItemUpdated(
                createTabItem(TAB1_ID).withSelected(/* isSelected= */ false),
                PayloadType.SELECTION);
        mDataObserver.onItemUpdated(
                createTabItem(TAB2_ID).withSelected(/* isSelected= */ true), PayloadType.SELECTION);

        assertFalse(mModelList.get(0).model.get(TabProperties.IS_SELECTED));
        assertTrue(mModelList.get(1).model.get(TabProperties.IS_SELECTED));
    }

    @Test
    public void testDataProvider_OnItemUpdated_Selection_SelectsGroupCard() {
        setupGroupCardInProviderMediator(TabListLayoutType.GROUPED, /* isCollapsed= */ true);
        PropertyModel groupCardModel = mModelList.get(1).model;
        groupCardModel.set(TabProperties.IS_SELECTED, false);

        mDataObserver.onItemUpdated(
                new TabGroupItem(TAB_GROUP_ID, /* isSelected= */ true, /* isCollapsed= */ true),
                PayloadType.SELECTION);

        assertTrue(groupCardModel.get(TabProperties.IS_SELECTED));

        mDataObserver.onItemUpdated(
                new TabGroupItem(TAB_GROUP_ID, /* isSelected= */ false, /* isCollapsed= */ true),
                PayloadType.SELECTION);

        assertFalse(groupCardModel.get(TabProperties.IS_SELECTED));
    }

    @Test
    public void testDataProvider_OnItemUpdated_Selection_MissingCard_NoOp() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID)));
        PropertyModel model = mModelList.get(0).model;
        model.set(TabProperties.IS_SELECTED, true);

        mDataObserver.onItemUpdated(
                createTabItem(TAB2_ID).withSelected(/* isSelected= */ true), PayloadType.SELECTION);
        mDataObserver.onItemUpdated(
                createTabItem(TAB2_ID).withSelected(/* isSelected= */ false),
                PayloadType.SELECTION);

        assertEquals(1, mModelList.size());
        assertTrue(model.get(TabProperties.IS_SELECTED));
    }

    @Test
    public void testDataProvider_OnDataReset_HighlightsProvidersSelectedTab() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        // The current TabModel's current tab is mTab1, but the provider highlights mTab2.
        when(mTabListDataProvider.getSelectedTab()).thenReturn(mTab2);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);

        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID)));

        assertFalse(mModelList.get(0).model.get(TabProperties.IS_SELECTED));
        assertTrue(mModelList.get(1).model.get(TabProperties.IS_SELECTED));
    }

    @Test
    public void testDataProvider_OnDataReset_NoSelectedTab_HighlightsNothing() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        when(mTabListDataProvider.getSelectedTab()).thenReturn(null);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);

        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID)));

        assertFalse(mModelList.get(0).model.get(TabProperties.IS_SELECTED));
        assertFalse(mModelList.get(1).model.get(TabProperties.IS_SELECTED));
    }

    @Test
    public void testDataProvider_OnDataReset_HighlightsGroupCardOfProvidersSelectedTab() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        when(mTabListItemOnClickListenerProvider.isTabGroupSelected(any(), any())).thenReturn(null);
        Tab newTab = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        createTabGroup(List.of(mTab2, newTab), TAB_GROUP_ID);
        when(mTabListDataProvider.getSelectedTab()).thenReturn(newTab);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2, newTab), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        TabGroupItem groupItem =
                new TabGroupItem(TAB_GROUP_ID, /* isSelected= */ true, /* isCollapsed= */ true);

        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), groupItem));

        assertFalse(mModelList.get(0).model.get(TabProperties.IS_SELECTED));
        assertTrue(mModelList.get(1).model.get(TabProperties.IS_SELECTED));
    }

    @Test
    public void testDataProvider_SetTabActionState_HighlightsProvidersSelectedTab() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID)));
        when(mTabListDataProvider.getSelectedTab()).thenReturn(mTab2);

        mMediator.setTabActionState(TabActionState.SELECTABLE);
        mMediator.setTabActionState(TabActionState.CLOSABLE);

        assertFalse(mModelList.get(0).model.get(TabProperties.IS_SELECTED));
        assertTrue(mModelList.get(1).model.get(TabProperties.IS_SELECTED));
    }

    @Test
    public void testDataProvider_OnItemUpdated_PinState_UpdatesPinState() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        when(mTab1.getIsPinned()).thenReturn(false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID)));
        PropertyModel model = mModelList.get(0).model;
        assertFalse(model.get(TabProperties.IS_PINNED));

        when(mTab1.getIsPinned()).thenReturn(true);
        mDataObserver.onItemUpdated(
                createTabItem(TAB1_ID).withPinned(/* isPinned= */ true), PayloadType.PIN_STATE);

        assertTrue(model.get(TabProperties.IS_PINNED));
        assertEquals(TabActionButtonType.PIN, model.get(TabProperties.TAB_ACTION_BUTTON_DATA).type);

        when(mTab1.getIsPinned()).thenReturn(false);
        mDataObserver.onItemUpdated(
                createTabItem(TAB1_ID).withPinned(/* isPinned= */ false), PayloadType.PIN_STATE);

        assertFalse(model.get(TabProperties.IS_PINNED));
        assertEquals(
                TabActionButtonType.CLOSE, model.get(TabProperties.TAB_ACTION_BUTTON_DATA).type);

        mDataObserver.onItemUpdated(
                createTabItem(TAB2_ID).withPinned(/* isPinned= */ true), PayloadType.PIN_STATE);

        assertEquals(1, mModelList.size());
        assertFalse(model.get(TabProperties.IS_PINNED));
        assertEquals(
                TabActionButtonType.CLOSE, model.get(TabProperties.TAB_ACTION_BUTTON_DATA).type);
    }

    @Test
    public void testDataProvider_OnItemUpdated_PinState_Nested_ReinsertsCardAtSameIndex() {
        setUpProviderMediator(TabListLayoutType.NESTED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID)));
        ListItem before = mModelList.get(1);
        assertFalse(before.model.get(TabProperties.IS_PINNED));
        mModelList.addObserver(mListObserver);

        when(mTab2.getIsPinned()).thenReturn(true);
        mDataObserver.onItemUpdated(
                createTabItem(TAB2_ID).withPinned(/* isPinned= */ true), PayloadType.PIN_STATE);

        // The card is re-inserted so the adapter re-resolves its view type from IS_PINNED.
        InOrder inOrder = Mockito.inOrder(mListObserver);
        inOrder.verify(mListObserver).onItemRangeRemoved(eq(mModelList), eq(1), eq(1));
        inOrder.verify(mListObserver).onItemRangeInserted(eq(mModelList), eq(1), eq(1));
        assertEquals(2, mModelList.size());
        assertSame(before, mModelList.get(1));
        assertTrue(before.model.get(TabProperties.IS_PINNED));
        assertTabIds(TAB1_ID, TAB2_ID);
    }

    @Test
    public void testDataProvider_OnItemUpdated_MultiSelection_UpdatesIsMultiSelected() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ true);
        mMediator.resetWithListOfTabs(
                List.of(mTab1), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID)));
        PropertyModel model = mModelList.get(0).model;
        assertFalse(model.get(TabProperties.IS_MULTI_SELECTED));

        mDataObserver.onItemUpdated(
                createTabItem(TAB1_ID).withMultiSelected(/* isMultiSelected= */ true),
                PayloadType.MULTI_SELECTION);

        assertTrue(model.get(TabProperties.IS_MULTI_SELECTED));

        mDataObserver.onItemUpdated(
                createTabItem(TAB1_ID).withMultiSelected(/* isMultiSelected= */ false),
                PayloadType.MULTI_SELECTION);

        assertFalse(model.get(TabProperties.IS_MULTI_SELECTED));
    }

    @Test
    public void testDataProvider_OnItemUpdated_MultiSelection_MissingCard_NoOp() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ true);
        mMediator.resetWithListOfTabs(
                List.of(mTab1), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID)));
        PropertyModel model = mModelList.get(0).model;

        mDataObserver.onItemUpdated(
                createTabItem(TAB2_ID).withMultiSelected(/* isMultiSelected= */ true),
                PayloadType.MULTI_SELECTION);

        assertEquals(1, mModelList.size());
        assertFalse(model.get(TabProperties.IS_MULTI_SELECTED));
    }

    @Test
    public void testDataProvider_OnItemUpdated_MultiSelection_Disabled_NoOp() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        assertFalse(mTabListConfig.supportsModifierMultiSelect);
        mMediator.resetWithListOfTabs(
                List.of(mTab1), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID)));
        PropertyModel model = mModelList.get(0).model;

        mDataObserver.onItemUpdated(
                createTabItem(TAB1_ID).withMultiSelected(/* isMultiSelected= */ true),
                PayloadType.MULTI_SELECTION);

        assertFalse(model.get(TabProperties.IS_MULTI_SELECTED));
    }

    @Test
    public void testOnTabPinnedStateChanged_ProviderMode_Ignored() {
        setUpProviderMediator(TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID), createTabItem(TAB2_ID)));
        ListItem first = mModelList.get(0);
        ListItem second = mModelList.get(1);
        mModelList.addObserver(mListObserver);

        // The provider owns pin updates, so the legacy tab observer must not touch the list.
        when(mTab1.getIsPinned()).thenReturn(true);
        mTabObserverCaptor.getValue().onTabPinnedStateChanged(mTab1, /* isPinned= */ true);

        assertFalse(first.model.get(TabProperties.IS_PINNED));
        assertSame(first, mModelList.get(0));
        assertSame(second, mModelList.get(1));
        assertTabIds(TAB1_ID, TAB2_ID);
        verify(mListObserver, never()).onItemRangeRemoved(any(), anyInt(), anyInt());
        verify(mListObserver, never()).onItemRangeInserted(any(), anyInt(), anyInt());
    }

    @Test
    public void testOnTabDestroyed_LegacyMode_DetachesObservers() {
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        clearInvocations(mTab1, mTab2);

        mTabObserverCaptor.getValue().onDestroyed(mTab1);

        verify(mTab1).removeObserver(mTabObserverCaptor.getValue());
        verify(mTab2, never()).removeObserver(any());
    }

    @Test
    public void testDataProvider_NestedEndToEnd_ExpandMoveCollapseAndModelSwitch() {
        // Create every tab first, since prepareTab re-stubs mTabModel.getCount().
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        Tab incognitoTab = prepareTab(TAB4_ID, TAB4_TITLE, TAB4_URL);
        List<Tab> tabs = new ArrayList<>(List.of(mTab1, mTab2, tab3));
        stubTabModelWithTabs(mTabModel, tabs);
        when(mTab1.getTabGroupId()).thenReturn(TAB_GROUP_ID);
        when(mTab2.getTabGroupId()).thenReturn(TAB_GROUP_ID);
        when(mTabModel.getTabGroupCollapsed(TAB_GROUP_ID)).thenReturn(true);

        GroupedTabListDataProvider provider =
                new GroupedTabListDataProvider(
                        TabListDataProvider.createSingleModelListSupplier(mCurrentTabModelSupplier),
                        /* supportsGroupExpansion= */ true);
        setUpMediatorWithProvider(
                TabListLayoutType.NESTED, /* supportsModifierMultiSelect= */ true, provider);
        mMediator.resetWithListOfTabs(
                Collections.emptyList(), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        verify(mTabModel, atLeastOnce()).addTabGroupObserver(mTabGroupObserverCaptor.capture());
        TabGroupObserver groupObserver = mTabGroupObserverCaptor.getValue();

        // Collapsed group: [Group, TAB3].
        assertEquals(2, mModelList.size());
        assertTrue(TabProperties.isTabGroupHeader(mModelList.get(0).model));
        assertEquals(TAB3_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));

        // Expand inserts the children after the header: [Group, TAB1, TAB2, TAB3].
        when(mTabModel.getTabGroupCollapsed(TAB_GROUP_ID)).thenReturn(false);
        groupObserver.didChangeTabGroupCollapsed(
                TAB_GROUP_ID, /* isCollapsed= */ false, /* animate= */ false);
        assertEquals(4, mModelList.size());
        assertTrue(TabProperties.isTabGroupHeader(mModelList.get(0).model));
        assertEquals(TAB1_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));
        assertEquals(TAB2_ID, mModelList.get(2).model.get(TabProperties.TAB_ID));
        assertEquals(TAB3_ID, mModelList.get(3).model.get(TabProperties.TAB_ID));

        // Moving the group after TAB3 moves the header and children as one block:
        // [TAB3, Group, TAB1, TAB2].
        tabs.clear();
        tabs.addAll(List.of(tab3, mTab1, mTab2));
        groupObserver.onTabGroupMoved(
                TAB_GROUP_ID, /* tabModelOldIndex= */ 0, /* tabModelNewIndex= */ 1);
        assertEquals(4, mModelList.size());
        assertEquals(TAB3_ID, mModelList.get(0).model.get(TabProperties.TAB_ID));
        assertTrue(TabProperties.isTabGroupHeader(mModelList.get(1).model));
        assertEquals(TAB1_ID, mModelList.get(2).model.get(TabProperties.TAB_ID));
        assertEquals(TAB2_ID, mModelList.get(3).model.get(TabProperties.TAB_ID));

        // Collapse removes the children: [TAB3, Group].
        when(mTabModel.getTabGroupCollapsed(TAB_GROUP_ID)).thenReturn(true);
        groupObserver.didChangeTabGroupCollapsed(
                TAB_GROUP_ID, /* isCollapsed= */ true, /* animate= */ false);
        assertEquals(2, mModelList.size());
        assertEquals(TAB3_ID, mModelList.get(0).model.get(TabProperties.TAB_ID));
        assertTrue(TabProperties.isTabGroupHeader(mModelList.get(1).model));

        // Switching to the incognito model and resetting rebuilds from the new model. The switch
        // alone keeps the old tabs' observers; the host's reset removes them.
        verify(tab3).addObserver(mTabObserverCaptor.capture());
        stubTabModelWithTabs(mIncognitoTabModel, new ArrayList<>(List.of(incognitoTab)));
        when(mIncognitoTabModel.index()).thenReturn(0);
        mCurrentTabModelSupplier.set(mIncognitoTabModel);
        verify(tab3, never()).removeObserver(any());
        mMediator.resetWithListOfTabs(
                Collections.emptyList(), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        verify(tab3).removeObserver(mTabObserverCaptor.getValue());
        assertEquals(1, mModelList.size());
        assertEquals(TAB4_ID, mModelList.get(0).model.get(TabProperties.TAB_ID));

        provider.destroy();
    }

    @Test
    public void testDataProvider_GroupedEndToEnd_MergeUngroupAndDissolve() {
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        stubTabModelWithTabs(mTabModel, new ArrayList<>(List.of(mTab1, mTab2, tab3)));

        GroupedTabListDataProvider provider =
                new GroupedTabListDataProvider(
                        TabListDataProvider.createSingleModelListSupplier(mCurrentTabModelSupplier),
                        /* supportsGroupExpansion= */ false);
        setUpMediatorWithProvider(
                TabListLayoutType.GROUPED, /* supportsModifierMultiSelect= */ false, provider);
        mMediator.resetWithListOfTabs(
                Collections.emptyList(), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        verify(mTabModel, atLeastOnce()).addTabGroupObserver(mTabGroupObserverCaptor.capture());
        TabGroupObserver groupObserver = mTabGroupObserverCaptor.getValue();
        assertEquals(3, mModelList.size());

        // Merging TAB1 and TAB2 replaces both tab cards with one group card: [Group, TAB3].
        when(mTab1.getTabGroupId()).thenReturn(TAB_GROUP_ID);
        when(mTab2.getTabGroupId()).thenReturn(TAB_GROUP_ID);
        groupObserver.didMergeTabToGroup(mTab1, /* isDestinationTab= */ true);
        groupObserver.didMergeTabToGroup(mTab2, /* isDestinationTab= */ false);
        assertEquals(2, mModelList.size());
        assertEquals(TAB_GROUP_ID, mModelList.get(0).model.get(TabProperties.TAB_GROUP_HEADER_ID));
        assertEquals(TAB3_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));

        // Ungrouping TAB2 adds its tab card back after the group: [Group, TAB2, TAB3].
        when(mTab2.getTabGroupId()).thenReturn(null);
        groupObserver.didMoveTabOutOfGroup(mTab2, TAB_GROUP_ID);
        assertEquals(3, mModelList.size());
        assertEquals(TAB_GROUP_ID, mModelList.get(0).model.get(TabProperties.TAB_GROUP_HEADER_ID));
        assertEquals(TAB2_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));
        assertEquals(TAB3_ID, mModelList.get(2).model.get(TabProperties.TAB_ID));

        // Ungrouping the last tab dissolves the group: [TAB1, TAB2, TAB3].
        when(mTab1.getTabGroupId()).thenReturn(null);
        groupObserver.onTabGroupRemoving(TAB_GROUP_ID);
        groupObserver.didMoveTabOutOfGroup(mTab1, TAB_GROUP_ID);
        groupObserver.didRemoveTabGroup(TAB_GROUP_ID, DidRemoveTabGroupReason.UNGROUP);
        assertEquals(3, mModelList.size());
        assertEquals(TAB1_ID, mModelList.get(0).model.get(TabProperties.TAB_ID));
        assertEquals(TAB2_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));
        assertEquals(TAB3_ID, mModelList.get(2).model.get(TabProperties.TAB_ID));

        provider.destroy();
    }

    @Test
    public void testDataProvider_GetItemTouchHelperCallback_AssertsWhenReorderUnsupported() {
        setUpMediatorWithProvider(
                TabListLayoutType.GROUPED,
                /* supportsModifierMultiSelect= */ false,
                mTabListDataProvider);

        when(mTabListDataProvider.supportsReorder()).thenReturn(false);
        assertThrows(AssertionError.class, this::getItemTouchHelperCallback);

        when(mTabListDataProvider.supportsReorder()).thenReturn(true);
        assertNotNull(getItemTouchHelperCallback());
    }

    @Test
    public void testDataProvider_FlatEndToEnd_AddPinMoveCloseUndoAndCommit() {
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        List<Tab> tabs = new ArrayList<>(List.of(mTab1, mTab2));
        stubTabModelWithTabs(mTabModel, tabs);

        FlatTabListDataProvider provider =
                new FlatTabListDataProvider(
                        TabListDataProvider.createSingleModelListSupplier(mCurrentTabModelSupplier),
                        /* highlightTabModelSupplier= */ null,
                        /* filter= */ null,
                        /* comparator= */ null,
                        /* supportsMultipleModels= */ false);
        setUpMediatorWithProvider(
                TabListLayoutType.FLAT, /* supportsModifierMultiSelect= */ false, provider);
        mMediator.resetWithListOfTabs(
                Collections.emptyList(), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        verify(mTabModel, atLeastOnce()).addObserver(mTabModelObserverCaptor.capture());
        TabModelObserver modelObserver = mTabModelObserverCaptor.getValue();
        assertEquals(2, mModelList.size());

        // Adding TAB3 at index 1: [TAB1, TAB3, TAB2].
        tabs.add(1, tab3);
        modelObserver.didAddTab(
                tab3,
                TabLaunchType.FROM_CHROME_UI,
                TabCreationState.LIVE_IN_FOREGROUND,
                /* markedForSelection= */ false);
        assertEquals(3, mModelList.size());
        assertEquals(TAB1_ID, mModelList.get(0).model.get(TabProperties.TAB_ID));
        assertEquals(TAB3_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));
        assertEquals(TAB2_ID, mModelList.get(2).model.get(TabProperties.TAB_ID));

        // Pinning TAB2 moves it first, then changes its pin state: [TAB2, TAB1, TAB3].
        when(mTab2.getIsPinned()).thenReturn(true);
        tabs.remove(mTab2);
        tabs.add(0, mTab2);
        modelObserver.didMoveTab(mTab2, /* newIndex= */ 0, /* curIndex= */ 2);
        modelObserver.didChangePinState(mTab2);
        assertEquals(TAB2_ID, mModelList.get(0).model.get(TabProperties.TAB_ID));
        assertEquals(TAB1_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));
        assertEquals(TAB3_ID, mModelList.get(2).model.get(TabProperties.TAB_ID));

        // Closing TAB1 removes it and undo restores it in place.
        tabs.remove(mTab1);
        modelObserver.didRemoveTabForClosure(mTab1);
        assertEquals(2, mModelList.size());
        tabs.add(1, mTab1);
        modelObserver.tabClosureUndone(mTab1);
        assertEquals(3, mModelList.size());
        assertEquals(TAB1_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));

        // Closing again and committing leaves [TAB2, TAB3].
        tabs.remove(mTab1);
        modelObserver.didRemoveTabForClosure(mTab1);
        modelObserver.tabClosureCommitted(mTab1);
        assertEquals(2, mModelList.size());
        assertEquals(TAB2_ID, mModelList.get(0).model.get(TabProperties.TAB_ID));
        assertEquals(TAB3_ID, mModelList.get(1).model.get(TabProperties.TAB_ID));

        provider.destroy();
    }

    @Test
    public void testNestedSplitView_InitialResetPopulatesBeforeInsertAndLinksPartner() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);
        mMediator.resetWithListOfTabs(
                /* tabs= */ null, /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        stubSplitTabs(mTabModel, SPLIT_TAB_ID, mTab1, mTab2);
        mForegroundTabsSupplier.set(List.of(mTab1, mTab2));

        List<Integer> observedPositions = new ArrayList<>();
        List<SplitTabId> observedSplitIds = new ArrayList<>();
        List<Boolean> observedForeground = new ArrayList<>();
        mModelList.addObserver(
                new ListObserver<>() {
                    @Override
                    public void onItemRangeInserted(ListObservable source, int index, int count) {
                        PropertyModel model = mModelList.get(index).model;
                        observedPositions.add(model.get(TabProperties.SPLIT_POSITION));
                        observedSplitIds.add(model.get(TabProperties.SPLIT_TAB_ID));
                        observedForeground.add(model.get(TabProperties.IS_IN_FOREGROUND));
                    }
                });
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);

        assertEquals(List.of(SplitViewPosition.START, SplitViewPosition.END), observedPositions);
        assertEquals(List.of(SPLIT_TAB_ID, SPLIT_TAB_ID), observedSplitIds);
        assertEquals(List.of(true, true), observedForeground);
        assertSame(
                mModelList.get(1).model,
                mModelList.get(0).model.get(TabProperties.SPLIT_PARTNER_MODEL));
        assertNull(mModelList.get(1).model.get(TabProperties.SPLIT_PARTNER_MODEL));
    }

    @Test
    public void testNestedSplitView_AddedAndRemoved_UsesUpdateAndClearsPartner() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);
        mModelList.addObserver(mListObserver);

        stubSplitTabs(mTabModel, SPLIT_TAB_ID, mTab1, mTab2);
        mTabModelObserverCaptor
                .getValue()
                .onSplitTabAdded(SPLIT_TAB_ID, List.of(mTab1, mTab2), SPLIT_VISUAL_DATA);

        assertEquals(
                SplitViewPosition.START, mModelList.get(0).model.get(TabProperties.SPLIT_POSITION));
        assertEquals(
                SplitViewPosition.END, mModelList.get(1).model.get(TabProperties.SPLIT_POSITION));
        assertSame(
                mModelList.get(1).model,
                mModelList.get(0).model.get(TabProperties.SPLIT_PARTNER_MODEL));
        verify(mListObserver)
                .onItemRangeChanged(
                        mModelList, /* index= */ 0, /* count= */ 1, /* payload= */ null);
        verify(mListObserver)
                .onItemRangeChanged(
                        mModelList, /* index= */ 1, /* count= */ 1, /* payload= */ null);
        verify(mListObserver, never()).onItemRangeRemoved(any(), anyInt(), anyInt());
        verify(mListObserver, never()).onItemRangeInserted(any(), anyInt(), anyInt());
        Mockito.clearInvocations((Object) mListObserver);

        // Reversing panes updates positions and swaps SPLIT_PARTNER_MODEL onto the new START tab.
        stubSplitTabs(mTabModel, SPLIT_TAB_ID, mTab2, mTab1);
        mTabModelObserverCaptor
                .getValue()
                .onSplitTabContentsChanged(
                        SPLIT_TAB_ID, List.of(mTab1, mTab2), List.of(mTab2, mTab1));

        assertEquals(
                SplitViewPosition.END, mModelList.get(0).model.get(TabProperties.SPLIT_POSITION));
        assertEquals(
                SplitViewPosition.START, mModelList.get(1).model.get(TabProperties.SPLIT_POSITION));
        assertNull(mModelList.get(0).model.get(TabProperties.SPLIT_PARTNER_MODEL));
        assertSame(
                mModelList.get(0).model,
                mModelList.get(1).model.get(TabProperties.SPLIT_PARTNER_MODEL));
        verify(mListObserver)
                .onItemRangeChanged(
                        mModelList, /* index= */ 0, /* count= */ 1, /* payload= */ null);
        verify(mListObserver)
                .onItemRangeChanged(
                        mModelList, /* index= */ 1, /* count= */ 1, /* payload= */ null);
        Mockito.clearInvocations((Object) mListObserver);

        when(mTab1.getSplitTabId()).thenReturn(null);
        when(mTab2.getSplitTabId()).thenReturn(null);
        mTabModelObserverCaptor.getValue().onSplitTabRemoved(SPLIT_TAB_ID, List.of(mTab2, mTab1));

        assertEquals(
                SplitViewPosition.NONE, mModelList.get(0).model.get(TabProperties.SPLIT_POSITION));
        assertEquals(
                SplitViewPosition.NONE, mModelList.get(1).model.get(TabProperties.SPLIT_POSITION));
        assertNull(mModelList.get(0).model.get(TabProperties.SPLIT_PARTNER_MODEL));
        verify(mListObserver)
                .onItemRangeChanged(
                        mModelList, /* index= */ 0, /* count= */ 1, /* payload= */ null);
        verify(mListObserver)
                .onItemRangeChanged(
                        mModelList, /* index= */ 1, /* count= */ 1, /* payload= */ null);
    }

    @Test
    public void testNestedSplitView_InPlaceResetWhileHidden_NotifiesPositionChange() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);
        mMediator.prepareHiding();
        mModelList.addObserver(mListObserver);

        stubSplitTabs(mTabModel, SPLIT_TAB_ID, mTab1, mTab2);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);

        assertEquals(
                SplitViewPosition.START, mModelList.get(0).model.get(TabProperties.SPLIT_POSITION));
        assertEquals(
                SplitViewPosition.END, mModelList.get(1).model.get(TabProperties.SPLIT_POSITION));
        assertSame(
                mModelList.get(1).model,
                mModelList.get(0).model.get(TabProperties.SPLIT_PARTNER_MODEL));
        verify(mListObserver)
                .onItemRangeChanged(
                        mModelList, /* index= */ 0, /* count= */ 1, /* payload= */ null);
        verify(mListObserver)
                .onItemRangeChanged(
                        mModelList, /* index= */ 1, /* count= */ 1, /* payload= */ null);
    }

    @Test
    public void testNestedSplitView_LegacyForegroundObserver() {
        setUpTabListMediator(TabListMediatorType.VERTICAL_TABS, TabListMode.VERTICAL);

        mForegroundTabsSupplier.set(List.of(mTab1, mTab2));
        assertTrue(mModelList.get(0).model.get(TabProperties.IS_IN_FOREGROUND));
        assertTrue(mModelList.get(1).model.get(TabProperties.IS_IN_FOREGROUND));

        mForegroundTabsSupplier.set(List.of(mTab1));
        assertTrue(mModelList.get(0).model.get(TabProperties.IS_IN_FOREGROUND));
        assertFalse(mModelList.get(1).model.get(TabProperties.IS_IN_FOREGROUND));

        mMediator.prepareHiding();
        assertFalse(mForegroundTabsSupplier.hasObservers());
    }

    @Test
    public void testNestedSplitView_DataProvider_ForegroundSecondaryModelAndDetachedClear() {
        setUpProviderMediator(TabListLayoutType.NESTED, /* supportsModifierMultiSelect= */ false);
        TabModel secondaryModel = Mockito.mock(TabModel.class);
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        Tab tab4 = prepareTab(TAB4_ID, TAB4_TITLE, TAB4_URL);
        when(mTabListDataProvider.getTabById(TAB3_ID)).thenReturn(tab3);
        when(mTabListDataProvider.getTabById(TAB4_ID)).thenReturn(tab4);
        when(mTabListDataProvider.getTabModelForTabId(TAB3_ID)).thenReturn(secondaryModel);
        when(mTabListDataProvider.getTabModelForTabId(TAB4_ID)).thenReturn(secondaryModel);

        mMediator.resetWithListOfTabs(
                List.of(mTab1), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        TabItem item3 = createTabItem(TAB3_ID);
        TabItem item4 = createTabItem(TAB4_ID);
        mDataObserver.onDataReset(List.of(item3, item4));

        stubSplitTabs(secondaryModel, SPLIT_TAB_ID, tab3, tab4);
        mDataObserver.onItemUpdated(item3, PayloadType.SPLIT_STATE);
        mDataObserver.onItemUpdated(item4, PayloadType.SPLIT_STATE);
        mDataObserver.onItemUpdated(
                item3.withInForeground(/* isInForeground= */ true), PayloadType.FOREGROUND);

        assertEquals(SPLIT_TAB_ID, mModelList.get(0).model.get(TabProperties.SPLIT_TAB_ID));
        assertEquals(
                SplitViewPosition.START, mModelList.get(0).model.get(TabProperties.SPLIT_POSITION));
        assertEquals(
                SplitViewPosition.END, mModelList.get(1).model.get(TabProperties.SPLIT_POSITION));
        assertSame(
                mModelList.get(1).model,
                mModelList.get(0).model.get(TabProperties.SPLIT_PARTNER_MODEL));
        assertTrue(mModelList.get(0).model.get(TabProperties.IS_IN_FOREGROUND));
        assertFalse(mModelList.get(1).model.get(TabProperties.IS_IN_FOREGROUND));

        // Detached tabs (already absent from TabModel when onSplitTabRemoved fires) still clear.
        mModelList.addObserver(mListObserver);
        when(mTabListDataProvider.getTabById(TAB3_ID)).thenReturn(null);
        when(tab4.getSplitTabId()).thenReturn(null);
        mDataObserver.onItemUpdated(item3, PayloadType.SPLIT_STATE);
        mDataObserver.onItemUpdated(item4, PayloadType.SPLIT_STATE);

        assertNull(mModelList.get(0).model.get(TabProperties.SPLIT_TAB_ID));
        assertEquals(
                SplitViewPosition.NONE, mModelList.get(0).model.get(TabProperties.SPLIT_POSITION));
        assertNull(mModelList.get(0).model.get(TabProperties.SPLIT_PARTNER_MODEL));
        assertEquals(
                SplitViewPosition.NONE, mModelList.get(1).model.get(TabProperties.SPLIT_POSITION));
        verify(mListObserver)
                .onItemRangeChanged(
                        mModelList, /* index= */ 0, /* count= */ 1, /* payload= */ null);
        verify(mListObserver)
                .onItemRangeChanged(
                        mModelList, /* index= */ 1, /* count= */ 1, /* payload= */ null);
    }

    @Test
    public void testSplitView_TabGroupHeaderCard_IgnoresForegroundSplitAndPartner() {
        createTabGroup(List.of(mTab2), TAB_GROUP_ID);
        stubSplitTabs(mTabModel, SPLIT_TAB_ID, mTab1, mTab2);
        mForegroundTabsSupplier.set(List.of(mTab1, mTab2));

        mMediator.resetWithListOfTabs(
                List.of(mTab1, mTab2), /* tabGroupSyncIds= */ null, /* quickMode= */ false);

        PropertyModel tab1Model = mModelList.get(0).model;
        PropertyModel groupHeaderModel = mModelList.get(1).model;
        assertTrue(TabProperties.isTabGroupHeader(groupHeaderModel));
        assertTrue(tab1Model.get(TabProperties.IS_IN_FOREGROUND));
        assertEquals(SplitViewPosition.START, tab1Model.get(TabProperties.SPLIT_POSITION));
        assertNull(tab1Model.get(TabProperties.SPLIT_PARTNER_MODEL));
        assertFalse(groupHeaderModel.get(TabProperties.IS_IN_FOREGROUND));
        assertNull(groupHeaderModel.get(TabProperties.SPLIT_TAB_ID));
        assertEquals(SplitViewPosition.NONE, groupHeaderModel.get(TabProperties.SPLIT_POSITION));
        assertNull(groupHeaderModel.get(TabProperties.SPLIT_PARTNER_MODEL));

        // Subsequent foreground and split updates still leave the group header card untouched.
        mForegroundTabsSupplier.set(List.of(mTab2));
        mTabModelObserverCaptor
                .getValue()
                .onSplitTabAdded(SPLIT_TAB_ID, List.of(mTab1, mTab2), SPLIT_VISUAL_DATA);
        assertFalse(groupHeaderModel.get(TabProperties.IS_IN_FOREGROUND));
        assertNull(groupHeaderModel.get(TabProperties.SPLIT_TAB_ID));
        assertEquals(SplitViewPosition.NONE, groupHeaderModel.get(TabProperties.SPLIT_POSITION));
        assertNull(groupHeaderModel.get(TabProperties.SPLIT_PARTNER_MODEL));
        assertNull(tab1Model.get(TabProperties.SPLIT_PARTNER_MODEL));
    }

    /**
     * Replaces {@link #mMediator} with one backed by {@link #mTabListDataProvider} and an empty
     * model list, so tests can drive the captured {@link TabListDataObserver} directly.
     *
     * @param layoutType The {@link TabListLayoutType} to use for the mediator.
     * @param supportsModifierMultiSelect Whether the tab list config supports modifier
     *     multi-select.
     */
    private void setUpProviderMediator(
            @TabListLayoutType int layoutType, boolean supportsModifierMultiSelect) {
        if (supportsModifierMultiSelect) {
            when(mTabListDataProvider.supportsReorder()).thenReturn(true);
        }
        setUpMediatorWithProvider(layoutType, supportsModifierMultiSelect, mTabListDataProvider);
        when(mTabListDataProvider.getTabById(anyInt()))
                .thenAnswer(invocation -> mTabModel.getTabById(invocation.getArgument(0)));
        when(mTabListDataProvider.getTabModelForTabId(anyInt()))
                .thenAnswer(
                        invocation ->
                                mTabModel.getTabById(invocation.getArgument(0)) != null
                                        ? mTabModel
                                        : null);
        when(mTabListDataProvider.getSelectedTab())
                .thenAnswer(invocation -> TabModelUtils.getCurrentTab(mTabModel));
        when(mTabListDataProvider.getForegroundTabs())
                .thenAnswer(invocation -> mForegroundTabsSupplier.get());
        when(mTabListDataProvider.getTabsInGroup(any()))
                .thenAnswer(invocation -> mTabModel.getTabsInGroup(invocation.getArgument(0)));
        when(mTabListDataProvider.getTabCountForGroup(any()))
                .thenAnswer(invocation -> mTabModel.getTabCountForGroup(invocation.getArgument(0)));
        when(mTabListDataProvider.getTabGroupColor(any()))
                .thenAnswer(
                        invocation ->
                                mTabModel.getTabGroupColorWithFallback(invocation.getArgument(0)));
        when(mTabListDataProvider.getTabGroupTitle(any())).thenReturn(UNSET_TAB_GROUP_TITLE);

        verify(mTabListDataProvider).addObserver(mTabListDataObserverCaptor.capture());
        mDataObserver = mTabListDataObserverCaptor.getValue();
    }

    /**
     * Replaces {@link #mMediator} with one backed by {@code dataProvider} and an empty model list.
     *
     * @param layoutType The {@link TabListLayoutType} to use for the mediator.
     * @param supportsModifierMultiSelect Whether the tab list config supports modifier
     *     multi-select.
     * @param dataProvider The {@link TabListDataProvider} backing the mediator.
     */
    private void setUpMediatorWithProvider(
            @TabListLayoutType int layoutType,
            boolean supportsModifierMultiSelect,
            TabListDataProvider dataProvider) {
        mMediator.resetWithListOfTabs(
                /* tabs= */ null, /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mMediator.destroy();
        clearInvocations(mTabModel);

        mModelList = new TabListModel();
        mTabListConfig =
                new TabListConfig.Builder(layoutType)
                        .setTabUiType(UiType.TAB)
                        .setSupportsTabGroups(layoutType != TabListLayoutType.FLAT)
                        .setSupportsMessageCards(/* supportsMessageCards= */ true)
                        .setSupportsModifierMultiSelect(supportsModifierMultiSelect)
                        .setDataProvider(dataProvider)
                        .build();
        mMediator =
                new MediatorBuilder()
                        .setThumbnailProvider(mThumbnailProvider)
                        .setTabListConfig(mTabListConfig)
                        .build();
        mMediator.registerOrientationListener(mGridLayoutManager);
        mMediator.initWithNative(mProfile);
    }

    /**
     * Stubs {@code model} so its tab and group queries read from {@code tabs}. Tests mutate {@code
     * tabs} (order or group ids) to simulate {@link TabModel} changes seen by a real provider.
     *
     * @param model The {@link TabModel} spy to stub.
     * @param tabs The live, ordered list of tabs in {@code model}.
     */
    private void stubTabModelWithTabs(TabModel model, List<Tab> tabs) {
        when(model.getCount()).thenAnswer(inv -> tabs.size());
        when(model.getTabAt(anyInt()))
                .thenAnswer(
                        inv -> {
                            int index = inv.getArgument(0);
                            return index >= 0 && index < tabs.size() ? tabs.get(index) : null;
                        });
        when(model.indexOf(any())).thenAnswer(inv -> tabs.indexOf(inv.getArgument(0)));
        when(model.getTabById(anyInt()))
                .thenAnswer(
                        inv -> {
                            int tabId = inv.getArgument(0);
                            for (Tab tab : tabs) {
                                if (tab.getId() == tabId) return tab;
                            }
                            return null;
                        });
        when(model.iterator()).thenAnswer(inv -> new ArrayList<>(tabs).iterator());
        when(model.getTabsInGroup(any()))
                .thenAnswer(
                        inv -> {
                            TabGroupId tabGroupId = inv.getArgument(0);
                            List<Tab> result = new ArrayList<>();
                            if (tabGroupId == null) return result;
                            for (Tab tab : tabs) {
                                if (tabGroupId.equals(tab.getTabGroupId()) && !tab.isClosing()) {
                                    result.add(tab);
                                }
                            }
                            return result;
                        });
        when(model.getTabCountForGroup(any()))
                .thenAnswer(inv -> model.getTabsInGroup(inv.getArgument(0)).size());
        when(model.containsTabGroup(any()))
                .thenAnswer(inv -> !model.getTabsInGroup(inv.getArgument(0)).isEmpty());
        when(model.isTabInTabGroup(any()))
                .thenAnswer(inv -> ((Tab) inv.getArgument(0)).getTabGroupId() != null);
        when(model.getRelatedTabList(anyInt()))
                .thenAnswer(
                        inv -> {
                            Tab tab = model.getTabById(inv.getArgument(0));
                            if (tab == null) return Collections.emptyList();
                            TabGroupId tabGroupId = tab.getTabGroupId();
                            return tabGroupId != null
                                    ? model.getTabsInGroup(tabGroupId)
                                    : Collections.singletonList(tab);
                        });
        when(model.getForegroundTabsSupplier())
                .thenReturn(ObservableSuppliers.createNonNull(List.of()));
    }

    /**
     * Sets up a provider mediator holding {@code mTab1} followed by a group card for {@code
     * TAB_GROUP_ID} containing two other tabs.
     *
     * @param layoutType The {@link TabListLayoutType} to use for the mediator.
     * @param isCollapsed Whether the inserted group card is collapsed.
     * @return The {@link TabGroupItem} that was inserted as the group card.
     */
    private TabGroupItem setupGroupCardInProviderMediator(
            @TabListLayoutType int layoutType, boolean isCollapsed) {
        setUpProviderMediator(layoutType, /* supportsModifierMultiSelect= */ false);
        Tab tab3 = prepareTab(TAB3_ID, TAB3_TITLE, TAB3_URL);
        Tab tab4 = prepareTab(TAB4_ID, TAB4_TITLE, TAB4_URL);
        createTabGroup(List.of(tab3, tab4), TAB_GROUP_ID);
        when(mTabModel.getTabGroupCollapsed(TAB_GROUP_ID)).thenReturn(isCollapsed);
        mMediator.resetWithListOfTabs(
                List.of(mTab1, tab3, tab4), /* tabGroupSyncIds= */ null, /* quickMode= */ false);
        mDataObserver.onDataReset(List.of(createTabItem(TAB1_ID)));
        TabGroupItem groupItem =
                new TabGroupItem(TAB_GROUP_ID, /* isSelected= */ false, isCollapsed);
        mDataObserver.onItemsInserted(List.of(groupItem), createTabItem(TAB1_ID));
        assertEquals(2, mModelList.size());
        return groupItem;
    }

    private void closeTabFromCard(int index, View itemView, int tabId) {
        mModelList
                .get(index)
                .model
                .get(TabProperties.TAB_ACTION_BUTTON_DATA)
                .tabActionListener
                .run(itemView, tabId, /* triggeringMotion= */ null);
    }

    private static void stubSplitTabs(TabModel model, SplitTabId splitId, Tab first, Tab second) {
        SplitTabData splitData =
                new SplitTabData(splitId, List.of(first, second), SPLIT_VISUAL_DATA);
        when(first.getSplitTabId()).thenReturn(splitId);
        when(second.getSplitTabId()).thenReturn(splitId);
        when(model.getSplitTabData(splitId)).thenReturn(splitData);
    }

    private static TabItem createTabItem(int tabId) {
        return new TabItem(
                tabId,
                /* isSelected= */ false,
                /* isPinned= */ false,
                /* isMultiSelected= */ false,
                /* isInForeground= */ false);
    }

    private static ListItem createTabListItem(int tabId) {
        return new ListItem(
                UiType.TAB,
                new PropertyModel.Builder(TabProperties.ALL_KEYS_TAB_GRID)
                        .with(CARD_TYPE, TAB)
                        .with(TabProperties.TAB_ID, tabId)
                        .build());
    }

    private void assertTabIds(Integer... expected) {
        List<Integer> actual = new ArrayList<>();
        for (ListItem item : mModelList) {
            actual.add(item.model.get(TabProperties.TAB_ID));
        }
        assertEquals(List.of(expected), actual);
    }

    private static PropertyModel createMessageCardModel() {
        return new PropertyModel.Builder(CARD_TYPE).with(CARD_TYPE, MESSAGE).build();
    }

    // End of TabListDataProvider consumer tests.
}
