// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.search_engines.settings.custom_search_engine;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.content.res.Resources;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.RuntimeEnvironment;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.search_engines.R;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.search_engines.settings.common.SiteSearchProperties;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper;
import org.chromium.chrome.browser.ui.favicon.FaviconHelperJni;
import org.chromium.components.favicon.LargeIconBridgeJni;
import org.chromium.components.search_engines.SearchEngineSettingsDataProvider;
import org.chromium.components.search_engines.TemplateUrl;
import org.chromium.components.search_engines.TemplateUrlCategory;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.ui.listmenu.BasicListMenu;
import org.chromium.ui.listmenu.ListMenuDelegate;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.ModelListAdapter;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.List;

@RunWith(BaseRobolectricTestRunner.class)
public class CustomSearchEngineMediatorUnitTest {
    @Rule public MockitoRule mockitoRule = MockitoJUnit.rule();

    private Context mContext;
    private Resources mResources;

    @Mock private ModelList mModelList;
    @Mock private Profile mProfile;
    @Mock private TemplateUrlService mTemplateUrlService;
    @Mock private SearchEngineSettingsDataProvider mSettingsDataProvider;
    @Mock private TemplateUrl mTemplateUrl;
    @Mock private LargeIconBridgeJni mLargeIconBridgeJni;
    @Mock private FaviconHelper.Natives mFaviconHelperJni;
    @Mock private Callback<String> mOnEditSearchEngine;
    @Mock private Callback<String> mOnRemoveSearchEngine;

    private CustomSearchEngineMediator mMediator;

    @Before
    public void setUp() {
        mContext = RuntimeEnvironment.getApplication();
        mResources = mContext.getResources();
        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);
        LargeIconBridgeJni.setInstanceForTesting(mLargeIconBridgeJni);
        FaviconHelperJni.setInstanceForTesting(mFaviconHelperJni);
        when(mFaviconHelperJni.init()).thenReturn(1L);

        List<TemplateUrl> urls = new ArrayList<>();
        urls.add(mTemplateUrl);
        when(mSettingsDataProvider.getTemplateUrlsByCategory(TemplateUrlCategory.DEFAULT))
                .thenReturn(urls);
        when(mTemplateUrl.getKeyword()).thenReturn("keyword");
        when(mTemplateUrl.getShortName()).thenReturn("My Search Engine");
        when(mTemplateUrl.getFaviconURL()).thenReturn(GURL.emptyGURL());

        doAnswer(
                        invocation -> {
                            Runnable runnable = invocation.getArgument(0);
                            runnable.run();
                            return null;
                        })
                .when(mTemplateUrlService)
                .runWhenLoaded(any());

        mMediator =
                new CustomSearchEngineMediator(
                        mContext,
                        mModelList,
                        mProfile,
                        mSettingsDataProvider,
                        mOnEditSearchEngine,
                        mOnRemoveSearchEngine);
    }

    @Test
    public void testRefreshList() {
        Mockito.clearInvocations(mModelList, mTemplateUrlService, mSettingsDataProvider);

        mMediator.onTemplateURLServiceChanged();

        verify(mModelList).clear();
        verify(mSettingsDataProvider).getTemplateUrlsByCategory(TemplateUrlCategory.DEFAULT);
        verify(mModelList).add(any(ListItem.class));
    }

    @Test
    public void testMenu_doesNotAccessTemplateUrlAfterListItemCreation() {
        ArgumentCaptor<ListItem> itemCaptor = ArgumentCaptor.forClass(ListItem.class);
        verify(mModelList).add(itemCaptor.capture());
        ListMenuDelegate delegate =
                itemCaptor.getValue().model.get(SiteSearchProperties.MENU_DELEGATE);
        // The TemplateUrl is not guaranteed to stay valid once the list item has been created.
        Mockito.clearInvocations(mTemplateUrl);

        BasicListMenu listMenu = (BasicListMenu) delegate.getListMenu();
        listMenu.clickItemForTesting(0);

        verify(mOnEditSearchEngine).onResult("keyword");
        Mockito.verifyNoInteractions(mTemplateUrl);
    }

    @Test
    public void testMenuDelegate() {
        ArgumentCaptor<ListItem> itemCaptor = ArgumentCaptor.forClass(ListItem.class);
        verify(mModelList).add(itemCaptor.capture());

        PropertyModel model = itemCaptor.getValue().model;
        ListMenuDelegate delegate = model.get(SiteSearchProperties.MENU_DELEGATE);

        assertNotNull(delegate);

        BasicListMenu listMenu = (BasicListMenu) delegate.getListMenu();
        ModelListAdapter adapter = listMenu.getContentAdapter();
        assertEquals(3, adapter.getCount());

        ListItem item0 = (ListItem) adapter.getItem(0);
        assertEquals(
                R.string.site_search_list_menu_edit,
                item0.model.get(ListMenuItemProperties.TITLE_ID));

        ListItem item1 = (ListItem) adapter.getItem(1);
        assertEquals(
                R.string.site_search_list_menu_make_default,
                item1.model.get(ListMenuItemProperties.TITLE_ID));

        ListItem item2 = (ListItem) adapter.getItem(2);
        assertEquals(
                R.string.site_search_list_menu_delete,
                item2.model.get(ListMenuItemProperties.TITLE_ID));
    }

    @Test
    public void testEditClicked() {
        String keyword = "keyword";
        when(mTemplateUrl.getKeyword()).thenReturn(keyword);

        mMediator.onMenuItemClicked(R.string.site_search_list_menu_edit, "keyword");

        verify(mOnEditSearchEngine).onResult("keyword");
    }

    @Test
    public void testMakeDefaultClicked() {
        String keyword = "keyword";
        when(mTemplateUrl.getKeyword()).thenReturn(keyword);

        mMediator.onMenuItemClicked(R.string.site_search_list_menu_make_default, "keyword");

        verify(mTemplateUrlService).setSearchEngine(keyword);
    }

    @Test
    public void testDeleteClicked() {
        String keyword = "keyword";
        when(mTemplateUrl.getKeyword()).thenReturn(keyword);

        mMediator.onMenuItemClicked(R.string.site_search_list_menu_delete, "keyword");

        verify(mOnRemoveSearchEngine).onResult("keyword");
    }

    @Test
    public void testMenuDelegate_DefaultSearchEngine() {
        when(mTemplateUrlService.getDefaultSearchEngineTemplateUrl()).thenReturn(mTemplateUrl);

        Mockito.clearInvocations(mModelList, mTemplateUrlService);
        mMediator.onTemplateURLServiceChanged();

        ArgumentCaptor<ListItem> itemCaptor = ArgumentCaptor.forClass(ListItem.class);
        verify(mModelList).add(itemCaptor.capture());

        PropertyModel model = itemCaptor.getValue().model;
        ListMenuDelegate delegate = model.get(SiteSearchProperties.MENU_DELEGATE);

        assertNotNull(delegate);

        BasicListMenu listMenu = (BasicListMenu) delegate.getListMenu();
        ModelListAdapter adapter = listMenu.getContentAdapter();
        assertEquals(1, adapter.getCount());

        ListItem item0 = (ListItem) adapter.getItem(0);
        assertEquals(
                R.string.site_search_list_menu_edit,
                item0.model.get(ListMenuItemProperties.TITLE_ID));
    }
}
