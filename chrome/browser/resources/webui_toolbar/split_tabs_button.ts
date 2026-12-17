// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './toolbar_chip_button.js';
import '//resources/cr_elements/cr_icon/cr_icon.js';
import '/strings.m.js';
import './icons.js';

import {assertNotReachedCase} from '//resources/js/assert.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {TrackedElementManager} from '//resources/js/tracked_element/tracked_element_manager.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import {MenuSourceType} from '//resources/mojo/ui/base/mojom/menu_source_type.mojom-webui.js';
import {BUTTON_LEFT, BUTTON_RIGHT, getClickSourceType, getContextMenuPosition, getContextMenuSourceType, HelpBubbleAnchorMixin, HighlightTracker, isPrimaryClick, roundedIconsEnabled} from '/shared/toolbar_button.js';
import {ContextMenuType, SplitTabActiveLocation} from '/shared/toolbar_ui_api_data_model.mojom-webui.js';
import type {SplitTabsControlState} from '/shared/toolbar_ui_api_data_model.mojom-webui.js';

import {BrowserProxyImpl, INVALID_SHOW_SPLIT_TABS_ACTION_MENU_HANDLE} from './browser_proxy.js';
import type {BrowserProxy} from './browser_proxy.js';
import type {OverflowableButtonState} from './overflowable_button.js';
import {OverflowableButtonMixin} from './overflowable_button.js';
import {getHtml} from './split_tabs_button.html.js';
import {getCss} from './toolbar_button.css.js';

const SplitTabsButtonElementBase =
    HelpBubbleAnchorMixin(OverflowableButtonMixin(CrLitElement));

export class SplitTabsButtonElement extends SplitTabsButtonElementBase {
  static get is() {
    return 'split-tabs-button';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      ...super.properties,
      state: {type: Object},
    };
  }

  override accessor state: SplitTabsControlState&OverflowableButtonState = {
    isCurrentTabSplit: false,
    location: SplitTabActiveLocation.kStart,

    // These fields are from OverflowableButtonState (in addition to
    // SplitTabsControlState), and are used by OverflowableButtonMixin.
    shouldBeShown: false,
    isContextMenuVisible: false,
    isActionMenuVisible: false,
    menuOpenToken: 0,
  };
  private browserProxy_: BrowserProxy = BrowserProxyImpl.getInstance();

  private showMenuListenerHandle_: number =
      INVALID_SHOW_SPLIT_TABS_ACTION_MENU_HANDLE;

  // Tracks whether this button's context menu is showing.
  contextMenuTracker: HighlightTracker = new HighlightTracker(BUTTON_RIGHT);

  // Tracks whether this button's left-click action menu is showing, to avoid
  // reopening it when the left-click that dismissed it is reposted on Windows.
  private actionMenuTracker_: HighlightTracker =
      new HighlightTracker(BUTTON_LEFT);

  override connectedCallback() {
    super.connectedCallback();
    // Call `showActionMenuAndPreventOverflow()` directly instead of showing
    // the context menu directly, just in case WebUI page tab hasn't yet been
    // informed been informed that the tab has been split. There's still the
    // opposite issue, where the tab was unsplit before this message reached the
    // renderer, but since the browser process checks split tab state
    // immediately before sending this message, it's unlikely that the WebUI
    // renderer process will have more up-to-date state information that the
    // browser process code that decided to invoke this method to show a menu
    // rather than to split the tab.
    this.showMenuListenerHandle_ =
        this.browserProxy_.addShowSplitTabsActionMenuListener(() => {
          this.showActionMenuAndPreventOverflow(
              ContextMenuType.kSplitTabsAction, MenuSourceType.kNone);
        });
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.browserProxy_.removeShowSplitTabsActionMenuListener(
        this.showMenuListenerHandle_);
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    if (changedProperties.has('state')) {
      this.contextMenuTracker.onHighlightChanged(
          this.state.isContextMenuVisible);
      this.actionMenuTracker_.onHighlightChanged(
          this.state.isActionMenuVisible);
    }
  }

  protected getIcon(): string {
    let iconName = 'split_scene';
    if (this.state.isCurrentTabSplit) {
      switch (this.state.location) {
        case SplitTabActiveLocation.kStart:
          iconName = 'split_scene_left';
          break;
        case SplitTabActiveLocation.kEnd:
          iconName = 'split_scene_right';
          break;
        case SplitTabActiveLocation.kTop:
          iconName = 'split_scene_up';
          break;
        case SplitTabActiveLocation.kBottom:
          iconName = 'split_scene_down';
          break;
        case SplitTabActiveLocation.kUnspecified:
          break;
        default:
          assertNotReachedCase(this.state.location);
      }
    }
    if (!roundedIconsEnabled()) {
      iconName += '_old';
    }
    return `webui-toolbar:${iconName}`;
  }

  protected getLabel(): string {
    if (!this.state.isCurrentTabSplit) {
      return loadTimeData.getString('splitTabsButtonAccNamePinned');
    }
    const isRtl = loadTimeData.getString('textdirection') === 'rtl';
    let labelId = '';
    switch (this.state.location) {
      case SplitTabActiveLocation.kStart:
        labelId = isRtl ? 'splitTabsButtonAccNameEnabledRight' :
                          'splitTabsButtonAccNameEnabledLeft';
        break;
      case SplitTabActiveLocation.kEnd:
        labelId = isRtl ? 'splitTabsButtonAccNameEnabledLeft' :
                          'splitTabsButtonAccNameEnabledRight';
        break;
      case SplitTabActiveLocation.kTop:
        labelId = 'splitTabsButtonAccNameEnabledTop';
        break;
      case SplitTabActiveLocation.kBottom:
        labelId = 'splitTabsButtonAccNameEnabledBottom';
        break;
      case SplitTabActiveLocation.kUnspecified:
        labelId = 'splitTabsButtonAccNamePinned';
        break;
      default:
        assertNotReachedCase(this.state.location);
    }
    return loadTimeData.getString(labelId);
  }

  protected getTooltip_(): string {
    return this.adjustTooltipForHelpBubble(this.getLabel());
  }

  /**
   * Pointer and mouse clicks should be handled by onPointerdown to trigger
   * immediate response to match native Views behavior.
   * @param e the PointerEvent associated with the click.
   * @returns
   */
  protected onPointerdown(e: PointerEvent) {
    this.contextMenuTracker.onPointerdown(e);
    this.actionMenuTracker_.onPointerdown(e);
    // Only handle primary (left) clicks. Right clicks (including Mac
    // Ctrl+LeftClick) are handled by the @contextmenu listener. Split tabs
    // button does not support middle click.
    if (!isPrimaryClick(e)) {
      return;
    }
    if (this.actionMenuTracker_.shouldSkipClick(e)) {
      return;
    }
    this.handleAction_(getClickSourceType(e));
  }

  protected onClick(e: MouseEvent) {
    // Only keyboard `click` (Enter/Space) are handled here, which triggers a
    // left-click equivalent. Keyboard 'click' has detail === 0.
    if (e.detail === 0) {
      this.handleAction_(getClickSourceType(e));
    }
  }

  private handleAction_(sourceType: MenuSourceType) {
    TrackedElementManager.getInstance().notifyElementActivated(this);
    if (this.state.isCurrentTabSplit) {
      // If already split, show the action menu. Use
      // showActionMenuAndPreventOverflow() so that button becomes visible if
      // it has currently overflowed, as would be the case when invoked from a
      // showSplitTabsActionMenu() call from the browser process.
      this.showActionMenuAndPreventOverflow(
          ContextMenuType.kSplitTabsAction, sourceType);
    } else {
      // If not split, enters split view. The browser rejects the request with
      // `kFailedPrecondition` if the tab is already split, which can happen
      // when `state` is stale (e.g. on a fast double-click).
      this.browserProxy_.browserControlsHandler.splitActiveTab().catch(
          (error: unknown) => {
            console.warn('splitActiveTab() failed:', error);
          });
    }
  }

  protected onContextmenu(e: PointerEvent) {
    e.preventDefault();
    if (this.contextMenuTracker.shouldSkipClick(e)) {
      return;
    }
    this.browserProxy_.toolbarUIHandler.showContextMenu(
        ContextMenuType.kSplitTabsContext, getContextMenuPosition(this),
        getContextMenuSourceType(e), /*showMenuToken=*/ null);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'split-tabs-button': SplitTabsButtonElement;
  }
}

customElements.define(SplitTabsButtonElement.is, SplitTabsButtonElement);
