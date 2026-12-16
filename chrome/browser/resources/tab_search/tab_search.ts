// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './app.js';

export type {Range, SearchOptions} from '/tab_group_shared/search.js';
export {search} from '/tab_group_shared/search.js';
export type {SearchApiProxy} from '/tab_group_shared/search_api_proxy.js';
export {SearchApiProxyImpl} from '/tab_group_shared/search_api_proxy.js';
export {SelectableLazyListElement} from './selectable_lazy_list.js';
export {SplitNewTabPageAppElement} from './split_view/app.js';
export {getHostname, getTitle, ItemData, SplitViewData, TabData, TabItemType} from './tab_data.js';
export {Color as TabGroupColor} from './tab_group_types.mojom-webui.js';
export type {BrowserProxy, PageHandlerInterface, PageRemote, ProfileData, RecentlyClosedTab, SwitchToTabInfo, Tab, TabGroup, TokenRange, Window} from './tab_search.mojom-webui.js';
export {browserProxyFactory, SplitTabLayout} from './tab_search.mojom-webui.js';
export type {TabSearchApiProxy} from './tab_search_api_proxy.js';
export {TabSearchApiProxyImpl} from './tab_search_api_proxy.js';
export {TabSearchItemElement} from './tab_search_item.js';
export {SEARCH_QUERY_MAX_LENGTH, TabSearchPageElement, TabSearchUserAction} from './tab_search_page.js';
export {TabSearchSplitItemElement} from './tab_search_split_item.js';
export {TabAlertState} from './tabs.mojom-webui.js';
export {TitleItem} from './title_item.js';
