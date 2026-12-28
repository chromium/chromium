// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {assertNotReached} from '//resources/js/assert.js';
import {isMac} from '//resources/js/platform.js';
import {isRTL} from '//resources/js/util.js';
import type {CrLitElement, PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import {HelpBubbleRegistrationTracker} from '/shared/help_bubble_registration_tracker.js';
import type {HelpBubbleAnchor} from '/shared/toolbar_button.js';
import {HelpBubbleAnchorMixin, HighlightTracker} from '/shared/toolbar_button.js';
import type {HelpBubbleMixinInterface} from 'chrome://resources/cr_components/help_bubble/help_bubble_mixin_interface.js';

type Constructor<T> = new (...args: any[]) => T;

export interface ToolbarActionMixinInterface<T> extends
    HelpBubbleMixinInterface, HelpBubbleAnchor {
  state: T;
  // Set if the TrackedElementManager indicates the element should be
  // highlighted. A reactive mirror of `highlightTracker.highlighted`, for
  // rendering.
  trackedHighlighted: boolean;
  highlightTracker: HighlightTracker;
  getElementId(state: T): string|undefined;
  getSecondaryElementId(): string|undefined;
  getMimeType(): string;
  getItemId(): string;
  isDraggable(): boolean;
  moveItemBy(delta: number): void;
  onDragstart(e: DragEvent): void;
  onDragend(e: DragEvent): void;
  onKeydown(e: KeyboardEvent): void;
}

/**
 * A mixin for individual WebUI toolbar action buttons (such as pinned toolbar
 * actions and extensions).
 *
 * It manages help bubble registration and tracking, waiting for any entrance
 * or movement animations to finish before registering help bubbles so they
 * anchor at the button's final DOM location. It also handles cleanup on
 * disconnect and updating bubble registration when the element's identifier
 * changes.
 */
export const ToolbarActionMixin =
    <T, BaseClass extends Constructor<CrLitElement>>(
        superClass: BaseClass, initialState: T): BaseClass&
    Constructor<ToolbarActionMixinInterface<T>> => {
      const superClassBase = HelpBubbleAnchorMixin(superClass);

      class ToolbarActionMixin extends superClassBase implements
          ToolbarActionMixinInterface<T> {
        static get properties() {
          return {
            state: {type: Object},
            trackedHighlighted: {type: Boolean},
          };
        }

        accessor state: T = initialState;
        accessor trackedHighlighted: boolean = false;
        highlightTracker: HighlightTracker = new HighlightTracker();

        private registrationTracker_ = new HelpBubbleRegistrationTracker(this, {
          beforeRegister: (signal: AbortSignal): Promise<void>| void => {
            const animations = this.getAnimations().filter(animation => {
              const timing = animation.effect?.getTiming();
              if (!timing) {
                return true;
              }
              // Ignore infinite animations (e.g. pulsing for IPH).
              return timing.iterations !== Infinity &&
                  timing.duration !== Infinity;
            });

            // Ensure responsive toolbar controls have been laid out before
            // registering with TrackedElementManager, which synchronously reads
            // getBoundingClientRect().
            if (animations.length === 0) {
              this.fire('layout-now');
              return;
            }

            // Wait for any animations to complete, so button is in final
            // location.
            return Promise.all(animations.map(a => a.finished))
                .catch(
                    () => {
                        // Ignore animation cancellation.
                    })
                .then(() => {
                  if (!signal.aborted && this.isConnected) {
                    this.fire('layout-now');
                  }
                });
          },
          getOptions:
              () => {
                return {
                  secondaryId: this.getSecondaryElementId(),
                  onHighlightChanged: (highlighted: boolean) => {
                    this.highlightTracker.onHighlightChanged(highlighted);
                    this.trackedHighlighted = highlighted;
                  },
                  onHelpBubbleShown: () => {
                    this.hasHelpBubble = true;
                  },
                  // Another anchor registered on `this` (e.g.
                  // ExtensionElement's pinned-by-default IPH) may still have an
                  // open help bubble.
                  onHelpBubbleHidden: () => {
                    this.hasHelpBubble = this.isHelpBubbleShowing();
                  },
                };
              },
          onReset:
              () => {
                this.highlightTracker.onHighlightChanged(false);
                this.trackedHighlighted = false;
                this.hasHelpBubble = this.isHelpBubbleShowing();
              },
        });

        override connectedCallback() {
          super.connectedCallback();
          // Re-sync registration when re-attached after a disconnect or
          // connected after rendering while detached (no-op on initial connect
          // if updated() already started registration).
          this.updateHelpBubbleRegistration_();
        }

        override disconnectedCallback() {
          super.disconnectedCallback();
          this.registrationTracker_.onDisconnected();
        }

        override updated(changedProperties: PropertyValues<this>) {
          super.updated(changedProperties);
          if (changedProperties.has('state')) {
            this.updateHelpBubbleRegistration_();
          }
        }

        private updateHelpBubbleRegistration_() {
          this.registrationTracker_.sync(
              this.state ? (this.getElementId(this.state) ?? null) : null);
        }

        /**
         * Returns the primary ElementIdentifier for help bubbles, or null/empty
         * if this item does not support help bubbles.
         */
        getElementId(_state: T): string|undefined {
          return undefined;
        }

        /**
         * Optionally returns a secondary identifier for help bubbles (e.g.
         * 'ext:id').
         */
        getSecondaryElementId(): string|undefined {
          return undefined;
        }

        // Delegate focus to the internal button element. Custom elements do not
        // automatically delegate focus to their shadow DOM content unless
        // configured with delegatesFocus, which Lit doesn't do by default for
        // wrapper elements.
        override focus() {
          const button =
              this.shadowRoot?.querySelector(
                  'toolbar-chip-button, cr-icon-button, cr-button') as
              HTMLElement;
          if (button) {
            button.focus();
          }
        }

        getMimeType(): string {
          assertNotReached();
        }

        getItemId(): string {
          assertNotReached();
        }

        isDraggable(): boolean {
          return assertNotReached();
        }

        moveItemBy(_delta: number) {
          assertNotReached();
        }

        onDragstart(e: DragEvent) {
          if (!this.isDraggable() || !e.dataTransfer) {
            e.preventDefault();
            return;
          }
          const payload = JSON.stringify({
            itemId: this.getItemId(),
          });
          e.dataTransfer.setData(this.getMimeType(), payload);
          e.dataTransfer.effectAllowed = 'move';

          this.fire('toolbar-action-drag-start', {itemId: this.getItemId()});
        }

        onDragend(e: DragEvent) {
          this.fire('toolbar-action-drag-end', {
            itemId: this.getItemId(),
            dropEffect: e.dataTransfer?.dropEffect,
          });
        }

        onKeydown(e: KeyboardEvent) {
          let delta: number|null = null;
          if (isMac && e.shiftKey && (e.key === 'Home' || e.key === 'End')) {
            delta = e.key === 'Home' ? -1 : 1;
          } else {
            const hasReorderModifier = isMac ? e.metaKey : e.ctrlKey;
            if (hasReorderModifier &&
                (e.key === 'ArrowLeft' || e.key === 'ArrowRight')) {
              // Move the item visually in the direction of the arrow. In RTL
              // the container lays out items right to left, so ArrowLeft moves
              // the item toward the end of the model, matching the Views
              // toolbar.
              const towardEnd =
                  e.key === (isRTL() ? 'ArrowLeft' : 'ArrowRight');
              delta = towardEnd ? 1 : -1;
            }
          }

          if (delta === null) {
            return;
          }
          e.preventDefault();
          e.stopPropagation();

          // Items that can't be reordered (e.g. popped-out pinned actions)
          // ignore reorder keys, matching the Views toolbar. The event is
          // still consumed so it isn't treated as plain arrow key navigation.
          if (!this.isDraggable()) {
            return;
          }

          // Notify the parent container that a keyboard reorder is occurring.
          // The container will use this to lock and restore focus to this
          // action button after the DOM updates with the new order.
          this.fire(
              'toolbar-action-keyboard-reorder', {itemId: this.getItemId()});
          this.moveItemBy(delta);
        }
      }

      return ToolbarActionMixin;
    };
