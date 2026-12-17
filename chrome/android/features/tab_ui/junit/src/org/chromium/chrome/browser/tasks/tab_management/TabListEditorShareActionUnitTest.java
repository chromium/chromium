// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.content.Intent;
import android.graphics.drawable.Drawable;

import androidx.appcompat.content.res.AppCompatResources;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.RuntimeEnvironment;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorAction.ActionDelegate;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorAction.ActionObserver;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorAction.ButtonType;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorAction.IconPosition;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorAction.ShowMode;
import org.chromium.chrome.browser.tasks.tab_management.TabListMediator.TabListLayoutType;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel;
import org.chromium.components.browser_ui.share.ShareParams;
import org.chromium.components.browser_ui.widget.selectable_list.SelectionDelegate;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtilsJni;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayList;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/** Unit tests for {@link TabListEditorShareAction}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabListEditorShareActionUnitTest {

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private SelectionDelegate<TabListEditorItemSelectionId> mSelectionDelegate;
    @Mock private ActionDelegate mDelegate;
    @Mock private WebDistillerUrlUtilsJni mWebDistillerUrlUtilsJni;
    @Mock private Profile mProfile;
    @Mock private Profile mIncognitoProfile;
    private Context mContext;
    private MockTabModel mTabModel;
    private TabListEditorShareAction mAction;

    Map<Integer, GURL> mIdUrlMap =
            Map.of(
                    1,
                    JUnitTestGURLs.URL_1,
                    2,
                    JUnitTestGURLs.URL_2,
                    3,
                    JUnitTestGURLs.URL_3,
                    4,
                    JUnitTestGURLs.NTP_URL,
                    5,
                    JUnitTestGURLs.ABOUT_BLANK);

    @Before
    public void setUp() {
        mContext = RuntimeEnvironment.getApplication();
        mAction =
                (TabListEditorShareAction)
                        TabListEditorShareAction.createAction(
                                mContext, ShowMode.MENU_ONLY, ButtonType.TEXT, IconPosition.START);
        mTabModel =
                spy(
                        new MockTabModel(
                                mProfile,
                                new MockTabModel.MockTabModelDelegate() {
                                    @Override
                                    public MockTab createTab(int id, boolean incognito) {
                                        Profile profile = incognito ? mIncognitoProfile : mProfile;
                                        MockTab tab = new MockTab(id, profile);
                                        tab.setGurlOverrideForTesting(mIdUrlMap.get(id));
                                        return tab;
                                    }
                                }));
        when(mIncognitoProfile.isOffTheRecord()).thenReturn(true);
        WebDistillerUrlUtilsJni.setInstanceForTesting(mWebDistillerUrlUtilsJni);
    }

    @Test
    public void testInherentActionProperties() {
        mAction.configure(() -> mTabModel, mSelectionDelegate, mDelegate, TabListLayoutType.FLAT);

        Drawable drawable =
                AppCompatResources.getDrawable(mContext, R.drawable.tab_list_editor_share_icon);
        drawable.setBounds(0, 0, drawable.getIntrinsicWidth(), drawable.getIntrinsicHeight());

        Assert.assertEquals(
                R.id.tab_list_editor_share_menu_item,
                mAction.getPropertyModel().get(TabListEditorActionProperties.MENU_ITEM_ID));
        Assert.assertEquals(
                R.plurals.tab_selection_editor_share_tabs_action_button,
                mAction.getPropertyModel()
                        .get(TabListEditorActionProperties.TITLE_RESOURCE_ID));
        Assert.assertEquals(
                true,
                mAction.getPropertyModel().get(TabListEditorActionProperties.TITLE_IS_PLURAL));
        Assert.assertEquals(
                R.plurals.accessibility_tab_selection_editor_share_tabs_action_button,
                mAction.getPropertyModel()
                        .get(TabListEditorActionProperties.CONTENT_DESCRIPTION_RESOURCE_ID)
                        .intValue());
        Assert.assertNotNull(
                mAction.getPropertyModel().get(TabListEditorActionProperties.ICON));
    }

    @Test
    public void testShareActionNoTabs() {
        mAction.configure(() -> mTabModel, mSelectionDelegate, mDelegate, TabListLayoutType.FLAT);

        mAction.onSelectionStateChange(new ArrayList<>());
        Assert.assertEquals(
                false, mAction.getPropertyModel().get(TabListEditorActionProperties.ENABLED));
        Assert.assertEquals(
                0, mAction.getPropertyModel().get(TabListEditorActionProperties.ITEM_COUNT));
    }

    @Test
    public void testShareActionWithOneTab() throws Exception {
        mAction.configure(() -> mTabModel, mSelectionDelegate, mDelegate, TabListLayoutType.FLAT);

        mAction.setSkipUrlCheckForTesting(true);
        List<Integer> tabIds = new ArrayList<>();
        tabIds.add(1);
        List<TabListEditorItemSelectionId> itemIds = new ArrayList<>();
        itemIds.add(TabListEditorItemSelectionId.createTabId(1));

        List<Tab> tabs = new ArrayList<>();
        for (int id : tabIds) {
            tabs.add(mTabModel.addTab(id));
        }

        Set<TabListEditorItemSelectionId> itemIdsSet = new LinkedHashSet<>(itemIds);
        when(mSelectionDelegate.getSelectedItems()).thenReturn(itemIdsSet);
        when(mWebDistillerUrlUtilsJni.getOriginalUrlFromDistillerUrl(any(String.class)))
                .thenReturn(JUnitTestGURLs.URL_1);

        mAction.onSelectionStateChange(itemIds);
        Assert.assertEquals(
                true, mAction.getPropertyModel().get(TabListEditorActionProperties.ENABLED));
        Assert.assertEquals(
                1, mAction.getPropertyModel().get(TabListEditorActionProperties.ITEM_COUNT));

        ShareParams shareParams =
                new ShareParams.Builder(
                                tabs.get(0).getWindowAndroid(),
                                tabs.get(0).getTitle(),
                                tabs.get(0).getUrl().getSpec())
                        .setText("")
                        .build();

        final CallbackHelper helper = new CallbackHelper();
        ActionObserver observer =
                new ActionObserver() {
                    @Override
                    public void preProcessSelectedTabs(List<Tab> tabs) {
                        helper.notifyCalled();
                    }
                };
        mAction.addActionObserver(observer);

        TabListEditorShareAction.setIntentCallbackForTesting(
                result -> {
                    Assert.assertEquals(Intent.ACTION_SEND, result.getAction());
                    Assert.assertEquals(
                            shareParams.getTextAndUrl(), result.getStringExtra(Intent.EXTRA_TEXT));
                    Assert.assertEquals("text/plain", result.getType());
                    Assert.assertEquals(
                            "1 link from Chrome", result.getStringExtra(Intent.EXTRA_TITLE));
                    Assert.assertNotNull(result.getClipData());
                    Assert.assertNotEquals(
                            0, result.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION);
                });

        Assert.assertTrue(mAction.perform());

        helper.waitForOnly();
        mAction.removeActionObserver(observer);

        Assert.assertTrue(mAction.perform());
        Assert.assertEquals(1, helper.getCallCount());

        mAction.setSkipUrlCheckForTesting(false);
    }

    @Test
    public void testShareActionWithMultipleTabs() throws Exception {
        mAction.configure(() -> mTabModel, mSelectionDelegate, mDelegate, TabListLayoutType.FLAT);

        mAction.setSkipUrlCheckForTesting(true);
        List<Integer> tabIds = new ArrayList<>();
        tabIds.add(1);
        tabIds.add(2);
        tabIds.add(3);
        List<TabListEditorItemSelectionId> itemIds = new ArrayList<>();
        itemIds.add(TabListEditorItemSelectionId.createTabId(1));
        itemIds.add(TabListEditorItemSelectionId.createTabId(2));
        itemIds.add(TabListEditorItemSelectionId.createTabId(3));

        List<Tab> tabs = new ArrayList<>();
        for (int id : tabIds) {
            tabs.add(mTabModel.addTab(id));
        }
        Set<TabListEditorItemSelectionId> itemIdsSet = new LinkedHashSet<>(itemIds);
        when(mSelectionDelegate.getSelectedItems()).thenReturn(itemIdsSet);

        mAction.onSelectionStateChange(itemIds);
        Assert.assertEquals(
                true, mAction.getPropertyModel().get(TabListEditorActionProperties.ENABLED));
        Assert.assertEquals(
                3, mAction.getPropertyModel().get(TabListEditorActionProperties.ITEM_COUNT));

        ShareParams shareParams =
                new ShareParams.Builder(tabs.get(0).getWindowAndroid(), "", "")
                        .setText(
                                "1. https://www.one.com/\n"
                                        + "2. https://www.two.com/\n"
                                        + "3. https://www.three.com/\n")
                        .build();

        final CallbackHelper helper = new CallbackHelper();
        ActionObserver observer =
                new ActionObserver() {
                    @Override
                    public void preProcessSelectedTabs(List<Tab> tabs) {
                        helper.notifyCalled();
                    }
                };
        mAction.addActionObserver(observer);

        TabListEditorShareAction.setIntentCallbackForTesting(
                result -> {
                    Assert.assertEquals(Intent.ACTION_SEND, result.getAction());
                    Assert.assertEquals(
                            shareParams.getTextAndUrl(), result.getStringExtra(Intent.EXTRA_TEXT));
                    Assert.assertEquals("text/plain", result.getType());
                    Assert.assertEquals(
                            "3 links from Chrome", result.getStringExtra(Intent.EXTRA_TITLE));
                    Assert.assertNotNull(result.getClipData());
                    Assert.assertNotEquals(
                            0, result.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION);
                });

        Assert.assertTrue(mAction.perform());

        helper.waitForOnly();
        mAction.removeActionObserver(observer);

        Assert.assertTrue(mAction.perform());
        Assert.assertEquals(1, helper.getCallCount());

        mAction.setSkipUrlCheckForTesting(false);
    }

    @Test
    public void testShareActionWithAllFilterableTabs_flatLayout() throws Exception {
        mAction.configure(() -> mTabModel, mSelectionDelegate, mDelegate, TabListLayoutType.FLAT);

        List<Integer> tabIds = new ArrayList<>();
        tabIds.add(4);
        tabIds.add(5);
        List<TabListEditorItemSelectionId> itemIds = new ArrayList<>();
        itemIds.add(TabListEditorItemSelectionId.createTabId(4));
        itemIds.add(TabListEditorItemSelectionId.createTabId(5));

        for (int id : tabIds) {
            mTabModel.addTab(id);
        }
        Set<TabListEditorItemSelectionId> itemIdsSet = new LinkedHashSet<>(itemIds);
        when(mSelectionDelegate.getSelectedItems()).thenReturn(itemIdsSet);

        mAction.onSelectionStateChange(itemIds);
        Assert.assertEquals(
                false, mAction.getPropertyModel().get(TabListEditorActionProperties.ENABLED));
        Assert.assertEquals(
                2, mAction.getPropertyModel().get(TabListEditorActionProperties.ITEM_COUNT));
    }

    @Test
    public void testShareActionWithAllFilterableTabs_groupedLayout() throws Exception {
        mAction.configure(
                () -> mTabModel, mSelectionDelegate, mDelegate, TabListLayoutType.GROUPED);

        List<Integer> tabIds = new ArrayList<>();
        tabIds.add(4);
        tabIds.add(5);
        List<TabListEditorItemSelectionId> itemIds = new ArrayList<>();
        itemIds.add(TabListEditorItemSelectionId.createTabId(4));
        itemIds.add(TabListEditorItemSelectionId.createTabId(5));

        for (int id : tabIds) {
            mTabModel.addTab(id);
        }
        Set<TabListEditorItemSelectionId> itemIdsSet = new LinkedHashSet<>(itemIds);
        when(mSelectionDelegate.getSelectedItems()).thenReturn(itemIdsSet);

        mAction.onSelectionStateChange(itemIds);
        Assert.assertEquals(
                false, mAction.getPropertyModel().get(TabListEditorActionProperties.ENABLED));
        Assert.assertEquals(
                2, mAction.getPropertyModel().get(TabListEditorActionProperties.ITEM_COUNT));
    }

    @Test
    public void testShareActionWithTabGroup_groupedLayout() {
        mAction.configure(
                () -> mTabModel, mSelectionDelegate, mDelegate, TabListLayoutType.GROUPED);
        Tab tab4 = mTabModel.addTab(4);
        Tab tab1 = mTabModel.addTab(1);
        TabGroupId groupId = TabGroupId.generateNew();
        doReturn(List.of(tab4, tab1)).when(mTabModel).getTabsInGroup(groupId);
        doReturn(2).when(mTabModel).getTabCountForGroup(groupId);

        List<TabListEditorItemSelectionId> itemIds =
                List.of(TabListEditorItemSelectionId.createTabGroupId(groupId));
        when(mSelectionDelegate.getSelectedItems()).thenReturn(new LinkedHashSet<>(itemIds));

        mAction.onSelectionStateChange(itemIds);
        Assert.assertEquals(
                true, mAction.getPropertyModel().get(TabListEditorActionProperties.ENABLED));
        Assert.assertEquals(
                2, mAction.getPropertyModel().get(TabListEditorActionProperties.ITEM_COUNT));
    }
}
