// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './toolbar_chip_button.js';
import '/shared/icon_from_table.js';

import {assertNotReachedCase} from '//resources/js/assert.js';
import {TrackedElementManager} from '//resources/js/tracked_element/tracked_element_manager.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import {MenuSourceType} from '//resources/mojo/ui/base/mojom/menu_source_type.mojom-webui.js';
import {getExtensionActionKey, isExtensionAction, isExtensionsMenuButton, isRequestAccessButton} from '/shared/extension_action_id.js';
import {FlatEdge} from '/shared/extensions_bar_data_model.mojom-webui.js';
import type {ExtensionActionInfo} from '/shared/extensions_bar_data_model.mojom-webui.js';
import {HelpBubbleRegistrationTracker} from '/shared/help_bubble_registration_tracker.js';
import {BUTTON_RIGHT, getContextMenuSourceType, HighlightTracker} from '/shared/toolbar_button.js';
import type {OverflowMenuItem} from '/shared/toolbar_ui_api.mojom-webui.js';
import {ExtensionHoverCardUpdateType} from '/shared/toolbar_ui_api_data_model.mojom-webui.js';

import {BrowserProxyImpl} from './browser_proxy.js';
import {ElementMoveObserver} from './element_move_observer.js';
import {getCss} from './extension.css.js';
import {getHtml} from './extension.html.js';
import {OverflowableToolbarActionMixin} from './overflowable_toolbar_action_mixin.js';
import {ToolbarActionMixin} from './toolbar_action_mixin.js';
import type {ToolbarChipButtonElement} from './toolbar_chip_button.js';

const initialState: ExtensionActionInfo = {
  id: {extensionsMenuButton: {}},
  accessibleName: '',
  tooltip: '',
  isVisible: false,
  forceVisible: false,
  reorderable: false,
  icon: {handleId: 0n},
  isPinnedByDefaultIphAnchor: false,
  isContextMenuVisible: false,
  text: '',
  flatEdge: FlatEdge.kNone,
};

// Help bubble anchor for the "extension pinned by default" IPH. Registered in
// addition to the primary element ID, only while the browser requests it.
const PINNED_BY_DEFAULT_IPH_ELEMENT_ID = 'kExtensionsPinnedByDefaultElementId';

const ExtensionElementBase = OverflowableToolbarActionMixin(
    ToolbarActionMixin(CrLitElement, initialState));

export interface ExtensionElement {
  $: {
    button: ToolbarChipButtonElement,
  };
}

export class ExtensionElement extends ExtensionElementBase {
  static get is() {
    return 'webui-toolbar-extension';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  private browserProxy_ = BrowserProxyImpl.getInstance();
  // TrackedElementManager tracks a single identifier per element, and the host
  // is already tracked as kToolbarActionViewElementId, so anchor the
  // pinned-by-default IPH to the inner button instead.
  private pinnedByDefaultIphTracker_ = new HelpBubbleRegistrationTracker(this, {
    getAnchor: () => this.$.button,
    getOptions:
        () => {
          return {
            secondaryId: this.getSecondaryElementId(),
            onHelpBubbleShown: () => {
              this.hasHelpBubble = true;
            },
            // Another anchor registered on `this` (ToolbarActionMixin) may
            // still have an open help bubble.
            onHelpBubbleHidden: () => {
              this.hasHelpBubble = this.isHelpBubbleShowing();
            },
          };
        },
    onReset:
        () => {
          this.hasHelpBubble = this.isHelpBubbleShowing();
          this.classList.toggle('help-anchor-highlight', this.hasHelpBubble);
        },
  });

  // Tracks whether this action's context menu is showing.
  contextMenuTracker: HighlightTracker = new HighlightTracker(BUTTON_RIGHT);

  // Tracks whether a pointer press is in progress on this button, so that
  // pointer-induced `focusin` does not show the hover card even when
  // `:focus-visible` matches due to the always-show-focus accessibility
  // setting.
  private isPointerDown_: boolean = false;

  private clearPointerDown_ = () => {
    this.isPointerDown_ = false;
    window.removeEventListener('pointerup', this.clearPointerDown_);
    window.removeEventListener('pointercancel', this.clearPointerDown_);
  };

  // Watches the request access button for moves. Null for other actions.
  private moveObserver_: ElementMoveObserver|null = null;

  override connectedCallback() {
    super.connectedCallback();
    // Re-sync the pinned-by-default IPH anchor on reconnect or after rendering
    // while detached (no-op on initial connect if updated() already
    // registered).
    this.updatePinnedByDefaultIphAnchorRegistration_();
    this.updateMoveObserver_();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.clearPointerDown_();
    this.pinnedByDefaultIphTracker_.onDisconnected();
    this.updateMoveObserver_();
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    if (changedProperties.has('state')) {
      this.contextMenuTracker.onHighlightChanged(
          this.state.isContextMenuVisible);
    }

    if (changedProperties.has('state') ||
        changedProperties.has('trackedHighlighted')) {
      // Actions the browser forces to be visible (see
      // ExtensionActionInfo::force_visible), e.g., the extensions menu button,
      // popped out actions, the pinned-by-default IPH anchor, and actions with
      // open context menus or anchored bubbles, must not be hidden due to
      // overflow, since the browser may be waiting for them to be shown so it
      // can anchor something to them. Highlighted actions (e.g., for an IPH
      // anchored to the button itself) also shouldn't be hidden.
      this.preventOverflow = this.state.forceVisible || this.trackedHighlighted;
    }
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    if (changedProperties.has('state')) {
      this.updatePinnedByDefaultIphAnchorRegistration_();
      this.updateMoveObserver_();
    }
    if (changedProperties.has('hasHelpBubble')) {
      // The pulsing highlight in help_bubble_anchor.css is keyed off of the
      // host having the help-anchor-highlight class. HelpBubbleController only
      // adds that class to the anchor element, which for the pinned-by-default
      // IPH is the inner button, so mirror it onto the host.
      this.classList.toggle('help-anchor-highlight', this.hasHelpBubble);
    }
  }

  private updatePinnedByDefaultIphAnchorRegistration_() {
    this.pinnedByDefaultIphTracker_.sync(
        this.state.isPinnedByDefaultIphAnchor ?
            PINNED_BY_DEFAULT_IPH_ELEMENT_ID :
            null);
  }

  // Watches the request access button for moves, so that clicks right after
  // one can be ignored.
  private updateMoveObserver_() {
    if (!this.isConnected || !isRequestAccessButton(this.state.id)) {
      this.moveObserver_?.disconnect();
      this.moveObserver_ = null;
      return;
    }
    if (!this.moveObserver_) {
      this.moveObserver_ = new ElementMoveObserver(this);
    }
    this.moveObserver_.refresh();
  }

  // Extensions are hidden on overflow, but not added to the overflow menu.
  override getOverflowMenuItem(): OverflowMenuItem|null {
    return null;
  }

  override getElementId(state: ExtensionActionInfo): string {
    if (isExtensionsMenuButton(state.id)) {
      return 'kExtensionsMenuButtonElementId';
    }
    if (isRequestAccessButton(state.id)) {
      return 'kExtensionsRequestAccessButtonElementId';
    }
    return 'kToolbarActionViewElementId';
  }

  override getSecondaryElementId(): string {
    return 'ext:' + getExtensionActionKey(this.state.id);
  }

  protected onPointerdown_(e: PointerEvent) {
    this.highlightTracker.onPointerdown(e);
    this.contextMenuTracker.onPointerdown(e);
    if (isExtensionAction(this.state.id)) {
      this.isPointerDown_ = true;
      window.addEventListener('pointerup', this.clearPointerDown_);
      window.addEventListener('pointercancel', this.clearPointerDown_);
      this.browserProxy_.toolbarUIHandler.updateExtensionHoverCard(
          null, ExtensionHoverCardUpdateType.kEvent);
    }
  }

  protected onMouseenter_() {
    if (!isExtensionAction(this.state.id)) {
      return;
    }
    this.browserProxy_.toolbarUIHandler.updateExtensionHoverCard(
        this.state.id.extensionId!, ExtensionHoverCardUpdateType.kHover);
  }

  protected onMouseleave_() {
    if (!isExtensionAction(this.state.id)) {
      return;
    }
    this.browserProxy_.toolbarUIHandler.updateExtensionHoverCard(
        null, ExtensionHoverCardUpdateType.kHover);
  }

  protected onFocusin_() {
    if (!isExtensionAction(this.state.id)) {
      return;
    }
    const isPointerFocus = this.isPointerDown_;
    this.clearPointerDown_();
    // Only show the hover card for keyboard focus, not mouse/pointer clicks
    // (which also focus the button in HTML, and still match :focus-visible
    // when the always-show-focus accessibility setting is enabled). Clear
    // focus state in case focus moved from another keyboard-focused extension
    // button.
    if (isPointerFocus || !this.$.button.$.button.matches(':focus-visible')) {
      this.browserProxy_.toolbarUIHandler.updateExtensionHoverCard(
          null, ExtensionHoverCardUpdateType.kFocus);
      return;
    }
    this.browserProxy_.toolbarUIHandler.updateExtensionHoverCard(
        this.state.id.extensionId!, ExtensionHoverCardUpdateType.kFocus);
  }

  protected onFocusout_(e: FocusEvent) {
    if (!isExtensionAction(this.state.id)) {
      return;
    }
    this.clearPointerDown_();
    // If focus is moving to another extension action button, let that button's
    // focusin update the hover card directly so it can transition without
    // closing.
    if (e.relatedTarget instanceof ExtensionElement &&
        isExtensionAction(e.relatedTarget.state.id)) {
      return;
    }
    this.browserProxy_.toolbarUIHandler.updateExtensionHoverCard(
        null, ExtensionHoverCardUpdateType.kFocus);
  }

  protected onClick_(e: PointerEvent) {
    if (this.highlightTracker.shouldSkipClick(e) ||
        this.moveObserver_?.shouldSkipClick(e)) {
      return;
    }
    this.activate_();
  }

  private activate_() {
    TrackedElementManager.getInstance().notifyElementActivated(this);
    this.browserProxy_.toolbarUIHandler.executeExtensionAction(this.state.id);
  }

  override onKeydown(e: KeyboardEvent) {
    if (e.key === 'ArrowDown' || e.key === 'ArrowUp') {
      if (isExtensionAction(this.state.id)) {
        // Matches Views' ToolbarActionView::OnKeyPressed and
        // MenuButtonController::OnKeyPressed: Down opens the extension's
        // context menu, and Up activates the extension action.
        e.preventDefault();
        if (e.key === 'ArrowDown') {
          this.browserProxy_.toolbarUIHandler.showExtensionContextMenu(
              this.state.id, MenuSourceType.kKeyboard);
        } else {
          this.activate_();
        }
        return;
      }
      if (isExtensionsMenuButton(this.state.id)) {
        // Matches Views' MenuButtonController::OnKeyPressed: Up and Down open
        // the extensions menu on keydown.
        e.preventDefault();
        this.activate_();
        return;
      }
    }
    super.onKeydown(e);
  }

  protected onContextmenu_(e: PointerEvent) {
    e.preventDefault();
    if (this.contextMenuTracker.shouldSkipClick(e)) {
      return;
    }
    if (!isExtensionAction(this.state.id)) {
      return;
    }
    this.browserProxy_.toolbarUIHandler.showExtensionContextMenu(
        this.state.id, getContextMenuSourceType(e));
  }

  override getMimeType() {
    return 'application/x-webui-extension-action';
  }

  override getItemId() {
    return getExtensionActionKey(this.state.id);
  }

  override isDraggable() {
    return isExtensionAction(this.state.id) && this.state.reorderable;
  }

  protected getFlatEdge_(): 'start'|'end'|null {
    switch (this.state.flatEdge) {
      case FlatEdge.kStart:
        return 'start';
      case FlatEdge.kEnd:
        return 'end';
      case FlatEdge.kNone:
        return null;
      default:
        assertNotReachedCase(this.state.flatEdge);
    }
  }

  override moveItemBy(delta: number) {
    if (!isExtensionAction(this.state.id)) {
      return;
    }
    this.browserProxy_.toolbarUIHandler.moveExtensionActionBy(
        this.state.id.extensionId!, delta);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'webui-toolbar-extension': ExtensionElement;
  }
}

customElements.define(ExtensionElement.is, ExtensionElement);
