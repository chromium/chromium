// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome/browser/resources/side_panel/bookmarks/icons.html.js';
import 'chrome/browser/resources/side_panel/shared/sp_heading.js';
import 'chrome/browser/resources/side_panel/shared/sp_icons.html.js';
import 'ui/webui/resources/cr_elements/cr_action_menu/cr_action_menu.js';
import 'ui/webui/resources/cr_elements/cr_icon/cr_icon.js';
import 'ui/webui/resources/cr_elements/cr_icon_button/cr_icon_button.js';
import 'ui/webui/resources/cr_elements/icons.html.js';
import '/strings.m.js';

import type {BookmarksApiProxy} from 'chrome/browser/resources/side_panel/bookmarks/bookmarks_api_proxy.js';
import {BookmarksApiProxyImpl} from 'chrome/browser/resources/side_panel/bookmarks/bookmarks_api_proxy.js';
import {getCss} from 'chrome/browser/resources/side_panel/bookmarks/power_bookmarks_list_header.css.js';
import {getHtml} from 'chrome/browser/resources/side_panel/bookmarks/power_bookmarks_list_header.html.js';
import {recordSortType} from 'chrome/browser/resources/side_panel/bookmarks/power_bookmarks_metrics.js';
import {PowerBookmarksService} from 'chrome/browser/resources/side_panel/bookmarks/power_bookmarks_service.js';
import {getFolderLabel} from 'chrome/browser/resources/side_panel/bookmarks/power_bookmarks_utils.js';
import type {BookmarksTreeNode} from 'chrome/browser/ui/webui/side_panel/bookmarks/bookmarks.mojom-webui.js';
import {SortOrder} from 'chrome/browser/ui/webui/side_panel/bookmarks/bookmarks.mojom-webui.js';
import type {PropertyValues} from 'third_party/lit/v3_0/lit.rollup.js';
import {CrLitElement} from 'third_party/lit/v3_0/lit.rollup.js';
import type {CrActionMenuElement} from 'ui/webui/resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {CrIconButtonElement} from 'ui/webui/resources/cr_elements/cr_icon_button/cr_icon_button.js';
import {loadTimeData} from 'ui/webui/resources/js/load_time_data.js';

interface SortOption {
  sortOrder: SortOrder;
  label: string;
  lowerLabel: string;
}

export interface PowerBookmarksListHeaderElement {
  $: {
    editButton: CrIconButtonElement,
    sortMenu: CrActionMenuElement,
    viewButton: CrIconButtonElement,
  };
}

export class PowerBookmarksListHeaderElement extends CrLitElement {
  static get is() {
    return 'power-bookmarks-list-header';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      activeFolder: {type: Object},
      activeSortType_: {type: Object},
      activeSortIndex_: {type: Number},
      compact: {type: Boolean},
      disableEdit: {type: Boolean},
      editing: {type: Boolean},
      sortTypes_: {type: Array},
      titleA_: {type: String},
      titleB_: {type: String},
      activeTitle_: {type: String},
      transitioningTitle_: {type: String},
      transitionDirection_: {type: String},
    };
  }

  private bookmarksApi_: BookmarksApiProxy =
      BookmarksApiProxyImpl.getInstance();
  accessor activeFolder: BookmarksTreeNode|undefined = undefined;
  accessor compact: boolean = false;
  accessor disableEdit: boolean = false;
  accessor editing: boolean = false;
  protected accessor titleA_: string = '';
  protected accessor titleB_: string = '';
  private accessor activeTitle_: 'a'|'b' = 'a';
  private accessor transitioningTitle_: 'a'|'b'|'' = '';
  private accessor transitionDirection_: 'forward'|'backward'|'' = '';
  private rootTransitioning_: boolean = false;
  private titleTransitionTimer_: number|null = null;
  protected accessor activeSortType_: SortOption;
  private accessor activeSortIndex_: number =
      loadTimeData.getInteger('sortOrder');
  protected accessor sortTypes_: SortOption[] = [
    {
      sortOrder: SortOrder.kNewest,
      label: loadTimeData.getString('sortNewest'),
      lowerLabel: loadTimeData.getString('sortNewestLower'),
    },
    {
      sortOrder: SortOrder.kOldest,
      label: loadTimeData.getString('sortOldest'),
      lowerLabel: loadTimeData.getString('sortOldestLower'),
    },
    {
      sortOrder: SortOrder.kLastOpened,
      label: loadTimeData.getString('sortLastOpened'),
      lowerLabel: loadTimeData.getString('sortLastOpenedLower'),
    },
    {
      sortOrder: SortOrder.kAlphabetical,
      label: loadTimeData.getString('sortAlphabetically'),
      lowerLabel: loadTimeData.getString('sortAlphabetically'),
    },
    {
      sortOrder: SortOrder.kReverseAlphabetical,
      label: loadTimeData.getString('sortReverseAlphabetically'),
      lowerLabel: loadTimeData.getString('sortReverseAlphabetically'),
    },
  ];
  protected readonly webuiRoundedIconsEnabled_: boolean =
      loadTimeData.getBoolean('webuiRoundedIconsEnabled');
  private bookmarksService_: PowerBookmarksService =
      PowerBookmarksService.getInstance();

  constructor() {
    super();
    this.activeSortType_ = this.sortTypes_[this.activeSortIndex_]!;
  }

  override connectedCallback() {
    super.connectedCallback();
    recordSortType(this.sortTypes_[this.activeSortIndex_]!.sortOrder);
    this.titleA_ = getFolderLabel(this.activeFolder);
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    if (this.titleTransitionTimer_) {
      clearTimeout(this.titleTransitionTimer_);
    }
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    if (changedPrivateProperties.has('activeSortIndex_')) {
      this.onActiveSortIndexChanged_();
    }

    if (changedProperties.has('activeFolder')) {
      if (this.transitioningTitle_ === '') {
        const label = getFolderLabel(this.activeFolder);
        if (this.activeTitle_ === 'a') {
          this.titleA_ = label;
        } else {
          this.titleB_ = label;
        }
      }
    }
  }

  protected getBackButtonLabel_(): string {
    const parentFolder = this.bookmarksService_.findBookmarkWithId(
        this.activeFolder ? this.activeFolder.parentId : undefined);
    return loadTimeData.getStringF(
        'backButtonLabel', getFolderLabel(parentFolder));
  }

  protected shouldHideBackButton_(): boolean {
    return !this.activeFolder;
  }

  protected disableBackButton_(): boolean {
    return !this.activeFolder || this.editing;
  }

  protected getViewButtonIcon_() {
    return this.compact ? (loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
                               'bookmarks:view-list' :
                               'bookmarks:compact-view-old') :
                          (loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
                               'bookmarks:list' :
                               'bookmarks:visual-view-old');
  }

  protected getViewButtonTooltip_() {
    return this.compact ? loadTimeData.getString('compactView') :
                          loadTimeData.getString('visualView');
  }

  protected getViewButtonA11yLabel_() {
    return this.compact ? loadTimeData.getString('switchToVisualView') :
                          loadTimeData.getString('switchToCompactView');
  }

  protected onBackButtonClick_() {
    this.fire('back-clicked');
  }

  protected onShowSortMenuClick_(event: MouseEvent) {
    event.preventDefault();
    event.stopPropagation();
    this.$.sortMenu.showAt(event.target as HTMLElement);
  }

  protected onViewToggleClick_(event: MouseEvent) {
    event.preventDefault();
    event.stopPropagation();
    this.fire('view-toggled');
  }

  protected onBulkEditClick_(event: MouseEvent) {
    event.preventDefault();
    event.stopPropagation();
    this.fire('bulk-edit');
  }

  protected getSortMenuItemLowerLabel_(sortType: SortOption): string {
    return loadTimeData.getStringF('sortByType', sortType.lowerLabel);
  }

  protected sortMenuItemIsSelected_(sortType: SortOption): boolean {
    return this.sortTypes_[this.activeSortIndex_]!.sortOrder ===
        sortType.sortOrder;
  }

  protected onSortTypeClick_(event: MouseEvent) {
    event.preventDefault();
    event.stopPropagation();
    this.$.sortMenu.close();
    const target = event.currentTarget as HTMLElement;
    const index = parseInt(target.dataset['index']!, 10);
    const sortOption = this.sortTypes_[index]!;
    this.activeSortIndex_ = index;
    this.bookmarksApi_.setSortOrder(sortOption.sortOrder);
    recordSortType(sortOption.sortOrder);
  }

  private onActiveSortIndexChanged_() {
    this.activeSortType_ = this.sortTypes_[this.activeSortIndex_]!;
    this.fire('sort-changed', {
      index: this.activeSortIndex_,
      sortOrder: this.sortTypes_[this.activeSortIndex_]!.sortOrder,
    });
  }

  protected getTitleContainerClass_(): string {
    return this.transitionDirection_ ?
        `direction-${this.transitionDirection_}` :
        '';
  }

  protected getTitleClass_(titleId: 'a'|'b'): string {
    const classes: string[] = ['title-span'];
    if (this.activeTitle_ === titleId) {
      classes.push('active');
    }
    if (this.transitioningTitle_ === titleId ||
        (this.transitioningTitle_ !== '' && this.activeTitle_ !== titleId)) {
      classes.push('transitioning');
    }
    return classes.join(' ');
  }

  protected getRootHeaderClass_(): string {
    const classes: string[] = ['header-item'];
    if (!this.activeFolder) {
      classes.push('active');
    }
    if (this.rootTransitioning_) {
      classes.push('transitioning');
    }
    return classes.join(' ');
  }

  protected getFolderHeaderClass_(): string {
    const classes: string[] = ['header-item'];
    if (this.activeFolder) {
      classes.push('active');
    }
    if (this.rootTransitioning_) {
      classes.push('transitioning');
    }
    return classes.join(' ');
  }

  /**
   * Animates the folder label inside the header by switching between
   * double-buffered title spans (titleA_ and titleB_).
   */
  async transitionFolderLabel(
      newFolder: BookmarksTreeNode|undefined, forward: boolean) {
    const newLabel = getFolderLabel(newFolder);
    const currentActive = this.activeTitle_;
    const targetTitle = currentActive === 'a' ? 'b' : 'a';

    // Populate the inactive title buffer with the new folder name.
    if (targetTitle === 'a') {
      this.titleA_ = newLabel;
    } else {
      this.titleB_ = newLabel;
    }

    // If navigating to/from the root ("All Bookmarks"), we transition between
    // the root header and the folder header containers.
    const toOrFromRoot = !this.activeFolder || !newFolder;
    if (toOrFromRoot) {
      this.rootTransitioning_ = true;
    }

    // Set transition directions and trigger re-render.
    this.transitionDirection_ = forward ? 'forward' : 'backward';
    this.transitioningTitle_ = targetTitle;
    this.activeTitle_ = targetTitle;

    await this.updateComplete;

    // Set a timer to clear transition classes once the 200ms animation ends.
    if (this.titleTransitionTimer_) {
      clearTimeout(this.titleTransitionTimer_);
    }
    this.titleTransitionTimer_ = setTimeout(() => {
      this.transitioningTitle_ = '';
      this.transitionDirection_ = '';
      this.rootTransitioning_ = false;
    }, 200);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'power-bookmarks-list-header': PowerBookmarksListHeaderElement;
  }
}

customElements.define(
    PowerBookmarksListHeaderElement.is, PowerBookmarksListHeaderElement);
