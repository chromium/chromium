// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {assert} from '//resources/js/assert.js';
import type {CrLitElement, PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import type {MenuSourceType} from '//resources/mojo/ui/base/mojom/menu_source_type.mojom-webui.js';
import {getContextMenuPosition} from '/shared/toolbar_button.js';
import type {OverflowMenuItem} from '/shared/toolbar_ui_api.mojom-webui.js';
import type {ContextMenuType} from '/shared/toolbar_ui_api_data_model.mojom-webui.js';

import type {ToolbarAppElement} from './app.js';
import {BrowserProxyImpl} from './browser_proxy.js';
import type {ResponsiveControl} from './responsive_control.js';

/**
 * Common fields of the state object that the OverflowableButtonMixin makes use
 * of, if available.
 */
export interface OverflowableButtonState {
  /**
   * True if the button is pinned / should be shown if there's space for it, and
   * on the overflow menu if not. Only needed if button may be hidden, so
   * undefined is treated as true. Classes are responsible for hiding themselves
   * if false.
   */
  shouldBeShown?: boolean;

  /**
   * When present and true, the button will not be hidden due to overflow,
   * though if `shouldBeShown` is false, it's assumed to take priority.
   */
  isContextMenuVisible?: boolean;

  /**
   * When present and true, the button's action menu is visible and the button
   * will not be hidden due to overflow, though if `shouldBeShown` is false,
   * it's assumed to take priority.
   */
  isActionMenuVisible?: boolean;

  /**
   * When present and true, the button will never be hidden due to overflow.
   * If `shouldBeShown` is false, should be undefined or null.
   *
   * Distinct from `isContextMenuVisible`, as that also drives accessibility
   * state, though it is used when showing bubbles, under similar circumstances.
   */
  preventOverflow?: boolean|null;

  /**
   * Ignored if `isActionMenuVisible` is not present. If this field is present,
   * invoking OverflowableButtonMixin.showActionMenuAndPreventOverflow() will
   * cause the class to keep `state.isActionMenuVisible` set to true until the
   * browser process has echoed back the `menuOpenToken` value the
   * OverflowableButtonMixin most recently sent to the browser when its
   * showActionMenuAndPreventOverflow() method was invoked. The
   * OverflowableButtonMixin is expected to be the sole class to manage
   * `menuOpenToken` for a button that uses it.
   */
  menuOpenToken?: number;
}

type Constructor<T> = new (...args: any[]) => T;

export interface OverflowableButton extends ResponsiveControl {
  /**
   * The OverflowableButtonState. Every field in it is optional, so using
   * OverflowableButtonState directly throws an error here.
   */
  state: unknown;

  /**
   * True if the button is currently not allowed to overflow, either because
   * the browser has set `preventOverflow` or because its context menu is
   * showing.
   */
  shouldPreventOverflow(): boolean;

  /**
   * Called by subclasses when should show a left-click menu or bubble. Invokes
   * showContextMenu() on the BrowserProxy, but also adds a `menuOpenToken`, and
   * keeps the OverflowableButton visible until it has been echoed back in an
   * update of `state`.
   */
  showActionMenuAndPreventOverflow(
      menuType: ContextMenuType, sourceType: MenuSourceType): void;
}

/**
 * A mixin for buttons and controls that, when they do not fit on the toolbar,
 * should have the "overflow-display-none" class added, and should be added to
 * the overflow menu.
 *
 * Implements all methods of ResponsiveControl, so classes using the mixin only
 * need to provide a `state` field and call showActionMenuAndPreventOverflow()
 * when appropriate. See `OverflowableButtonState` above for more details.
 * Subclasses also need to bubble up a `request-layout` event to the app-toolbar
 * if their preferred or minimum size changes, except when `state.shouldBeShown`
 * changes, indicating they've been removed or added to the toolbar.
 *
 * This class is primarily designed to be used in combination with
 * toolbar-chip-buttons. It expects the CrLitElement to be the ancestor of an
 * element with the id "button". It's that element's disabled attribute that is
 * checked to determine if the button should be enabled on the overflow menu.
 */
export const OverflowableButtonMixin =
    <T extends Constructor<CrLitElement>>(superClass: T): T&
    Constructor<OverflowableButton> => {
      class OverflowableButtonMixin extends superClass implements
          OverflowableButton {
        static get properties() {
          return {
            state: {type: Object},
          };
        }

        accessor state: OverflowableButtonState = {};

        // Local count of context menu requests sent to the browser. Wraps
        // around at 2^32.
        private menuOpenToken_: number = 0;

        shouldBeShown(): boolean {
          return this.state.shouldBeShown ?? true;
        }

        shouldPreventOverflow(): boolean {
          // These use `=== true` because they can be undefined or bool, and
          // `preventOverflow` may also be null, when `shouldBeShown` is false.
          return this.state.preventOverflow === true ||
              this.state.isContextMenuVisible === true ||
              this.state.isActionMenuVisible === true;
        }

        setToMinWidth() {
          // The minimum width hides the button using `overflow-display-none`.

          // If overflow is currently prevented, leave at full width.
          if (this.shouldPreventOverflow()) {
            return;
          }
          this.classList.add('overflow-display-none');
        }

        expandUpToPreferredWidth() {
          // For a button, the preferred width has the button displayed, so
          // removes the "overflow-display-none" class, checks if the parent
          // element fits in the window, and if not, adds back the
          // "overflow-display-none" class. Expects only to be called after an
          // initial setToMinWidth() call, and only if shouldBeShown() returns
          // true.

          // If overflow is currently prevented, should already be at preferred
          // width, so do nothing.
          if (this.shouldPreventOverflow()) {
            return;
          }
          this.setToPreferredWidth();

          const shadowRoot = this.getRootNode() as ShadowRoot;
          const toolbarApp = shadowRoot.host as ToolbarAppElement;
          if (!toolbarApp.toolbarWidthFitsInWindow()) {
            this.setToMinWidth();
          }
        }

        setToPreferredWidth() {
          // Unconditionally sets width to preferred width without considering
          // window sizing or other control state. Note that this only sets the
          // button not to be hidden due to overflow; it does not affect
          // `shouldBeShown()`.
          this.classList.remove('overflow-display-none');
        }

        controlsToAddToOverflowMenu(): OverflowMenuItem[] {
          // If this element is hidden or has not overflowed, nothing to add to
          // the overflow menu.
          if (!this.shouldBeShown() ||
              !this.classList.contains('overflow-display-none')) {
            return [];
          }

          // Otherwise, return information about this button. Even disabled
          // buttons should be shown on the menu, if they've overflowed.
          //
          // The ID is looked up from the toolbar rather than the
          // TrackedElementManager, since this may be called before the button
          // is registered with the TrackedElementManager, particularly during
          // layout, just after a button has become visible.
          const shadowRoot = this.getRootNode() as ShadowRoot;
          const toolbarApp = shadowRoot.host as ToolbarAppElement;
          const id = toolbarApp.getElementIdentifier(this);
          assert(id, `No ElementIdentifier found for element ${this.id}`);
          const innerControl =
              this.shadowRoot.querySelector<HTMLElement>('#button')!;
          return [{
            id: {
              elementIdentifier: id,
            },
            isEnabled: !innerControl.hasAttribute('disabled'),
          }];
        }

        override willUpdate(changedProperties: PropertyValues<this>): void {
          super.willUpdate(changedProperties);
          if (changedProperties.has('state')) {
            const oldState = changedProperties.get('state');
            if (this.state.menuOpenToken !== undefined) {
              if (!oldState) {
                // Set `menuOpenToken_` to `state.menuOpenToken` if this is the
                // first state update - this is to prevent any issues restarting
                // the WebUI process after a crash. Doesn't matter if this is in
                // updated() or willUpdated(), just here because the else clause
                // needs to be here.
                this.menuOpenToken_ = this.state.menuOpenToken;
              } else if (this.state.menuOpenToken !== this.menuOpenToken_) {
                // If the browser hasn't caught up with `menuOpenToken_` yet,
                // keep `isActionMenuVisible` set to true. Since this modifies
                // `state`, needs to be in willUpdate() rather than updated().
                this.state.isActionMenuVisible = true;
              }
            }
          }
        }

        override updated(changedProperties: PropertyValues<this>) {
          super.updated(changedProperties);
          if (changedProperties.has('state')) {
            const oldState = changedProperties.get('state');

            // When overflow is prevented, this class should never hide the
            // control. Note that the child class may still be hiding the
            // control itself, based on `shouldBeShown`. This only un-hides
            // the control rather than calling setToPreferredWidth(), since
            // subclasses may override that to do more than un-hide the
            // control, and the `request-layout` below will take care of
            // resizing it, if needed.
            if (this.shouldPreventOverflow()) {
              this.classList.remove('overflow-display-none');
            }

            // Need to run a layout if this is the first state update, if the
            // visibility of `this` changed, or if the control's ability to
            // overflow changed. Technically we don't need to do a layout if the
            // control is no longer allowed to overflow but wasn't overflowed in
            // the first place, but that's a bit tricky to check.
            if (!oldState ||
                oldState.shouldBeShown !== this.state.shouldBeShown ||
                oldState.isContextMenuVisible !==
                    this.state.isContextMenuVisible ||
                oldState.isActionMenuVisible !==
                    this.state.isActionMenuVisible ||
                oldState.preventOverflow !== this.state.preventOverflow) {
              this.fire('request-layout');
            }
          }
        }

        /**
         * Shows the action menu with the provided parameters, and makes the
         * button not overflow until the browser process has echoed back the
         * updated `menuOpenToken_` value. May only be used when the button's
         * State has `menuOpenToken` and `isActionMenuVisible` fields.
         */
        showActionMenuAndPreventOverflow(
            menuType: ContextMenuType, sourceType: MenuSourceType) {
          // This is only supported if `state` has both `menuOpenToken` and
          // `isActionMenuVisible` fields.
          assert(this.state.menuOpenToken !== undefined);
          assert(this.state.isActionMenuVisible !== undefined);

          // `shouldBeShown` is currently handled entirely by subclasses. Since
          // we need a visible button to get the location when showing a context
          // menu, just give up if the button can't be shown. We could consider
          // making this class set `shouldBeShow` to true whenever it sets
          // `isActionMenuVisible` to true, to ensure buttons with menus are
          // always shown, as opposed to only preventing them from overflowing.
          if (!this.shouldBeShown()) {
            return;
          }

          // `>>> 0` is logically equivalent to casting to a uint32, which is
          // the type of the `menuOpenToken` field.
          this.menuOpenToken_ = (this.menuOpenToken_ + 1) >>> 0;
          this.state.isActionMenuVisible = true;
          // If this was overflowed, need to make visible and do a new layout
          // before getting the location to place the context menu.
          if (this.classList.contains('overflow-display-none')) {
            this.setToPreferredWidth();
            this.fire('layout-now');
          }

          BrowserProxyImpl.getInstance().toolbarUIHandler.showContextMenu(
              menuType, getContextMenuPosition(this), sourceType,
              this.menuOpenToken_);
        }
      }

      return OverflowableButtonMixin as T & Constructor<OverflowableButton>;
    };
