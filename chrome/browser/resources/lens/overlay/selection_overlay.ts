// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './object_layer.js';
import './simplified_text_layer.js';
import './region_selection.js';
import './post_selection_renderer.js';
import './overlay_border_glow.js';
import './overlay_shimmer_canvas.js';
import '/strings.m.js';
import '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import '//resources/lit/v3_0/lit.rollup.js';

import type {CrIconButtonElement} from '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import {assert, assertNotReachedCase} from '//resources/js/assert.js';
import {loadTimeData} from '//resources/js/load_time_data.js';

import {BrowserProxyImpl} from './browser_proxy.js';
import {CursorTooltipType} from './cursor_tooltip.js';
import type {CenterRotatedBox} from './geometry.mojom-webui.js';
import type {BrowserProxy} from './lens.mojom-webui.js';
import {UserAction} from './lens.mojom-webui.js';
import {INVOCATION_SOURCE} from './lens_overlay_app.js';
import {ContextMenuOption, recordContextMenuOptionShown, recordLensOverlayInteraction, recordLensOverlaySelectionCloseButtonShown, recordLensOverlaySelectionCloseButtonUsed} from './metrics_utils.js';
import type {ObjectLayerElement} from './object_layer.js';
import type {OverlayBorderGlowElement} from './overlay_border_glow.js';
import type {OverlayShimmerCanvasElement} from './overlay_shimmer_canvas.js';
import type {PostSelectionRendererElement} from './post_selection_renderer.js';
import type {RegionSelectionElement} from './region_selection.js';
import {getCss} from './selection_overlay.css.js';
import {getHtml} from './selection_overlay.html.js';
import {SelectionOverlayBaseLitElement} from './selection_overlay_base_lit.js';
import {DragFeature, GestureState} from './selection_utils.js';
import type {SimplifiedTextLayerElement} from './simplified_text_layer.js';
import {toPercent} from './values_converter.js';

// Returns true if the event is a keystroke that should not activate a control.
function shouldIgnoreKeyboardEvent(event: Event|undefined): boolean {
  return event instanceof KeyboardEvent &&
      !(event.key === 'Enter' || event.key === ' ');
}

export interface SelectedTextContextMenuData {
  // The text selection that the context menu commands will act on.
  text: string;
  // Dominant content language of the text. Language code is CLDR/BCP-47.
  contentLanguage: string;
  // The left-most position of the selected text.
  left: number;
  // The right-most position of the selected text.
  right: number;
  // The highest position of the selected text.
  top: number;
  // The lowest position of the selected text.
  bottom: number;
  // The selection start index of the text.
  selectionStartIndex: number;
  // The end selection index of the text.
  selectionEndIndex: number;
}

export interface SelectedRegionContextMenuData {
  // The bounds of the selected region.
  box: CenterRotatedBox;
  // The selection start index of the detected text, or -1 if none.
  selectionStartIndex: number;
  // The end selection index of the detected text, or -1 if none.
  selectionEndIndex: number;
  // The text selection that the context menu commands will act on.
  text?: string;
}

export interface SelectionOverlayElement {
  $: {
    backgroundImageCanvas: HTMLCanvasElement,
    closeButton: CrIconButtonElement,
    cursor: HTMLElement,
    initialFlashScrim: HTMLElement,
    objectSelectionLayer: ObjectLayerElement,
    overlayShimmerCanvas: OverlayShimmerCanvasElement,
    postSelectionRenderer: PostSelectionRendererElement,
    regionSelectionLayer: RegionSelectionElement,
    selectedRegionContextMenu: HTMLElement,
    selectionOverlay: HTMLElement,
    textLayer: SimplifiedTextLayerElement,
  };
}

/*
 * Element responsible for coordinating selections between the various selection
 * features. This includes:
 *   - Storing state needed to coordinate selections across features
 *   - Listening to mouse/tap events and delegating them to the correct features
 *   - Coordinating animations between the different features
 */
export class SelectionOverlayElement extends SelectionOverlayBaseLitElement {
  static get is() {
    return 'lens-selection-overlay';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      showSelectedTextContextMenu: {
        type: Boolean,
        reflect: true,
      },
      showSelectedRegionContextMenu: {
        type: Boolean,
        reflect: true,
      },
      showDetectedTextContextMenuOptions: {
        type: Boolean,
        reflect: true,
      },
      suppressCopyAsImage: {
        type: Boolean,
        reflect: true,
      },
      isSearchboxFocused: {type: Boolean},
    };
  }

  // Whether the users focus is currently in the overlay searchbox. Passed in
  // from parent.
  accessor isSearchboxFocused: boolean = false;
  private accessor showSelectedTextContextMenu: boolean = false;
  private accessor showSelectedRegionContextMenu: boolean = false;
  private accessor showDetectedTextContextMenuOptions: boolean = false;
  private accessor suppressCopyAsImage: boolean =
      loadTimeData.getString('invocationSource') ===
      'ContentAreaContextMenuImage';

  // The selected region on which the context menu is being displayed. Used as
  // argument for copy as image calls.
  private selectedRegionContextMenuBox: CenterRotatedBox|null = null;
  private highlightedText: string = '';
  private contentLanguage: string = '';
  private textSelectionStartIndex: number = -1;
  private textSelectionEndIndex: number = -1;
  private detectedTextStartIndex: number = -1;
  private detectedTextEndIndex: number = -1;
  private isPointerInsideButton = false;

  private browserProxy: BrowserProxy = BrowserProxyImpl.getInstance();

  // Whether the close button used metric was recorded in this session.
  private closeButtonUsedRecorded = false;

  // Whether the region context menu was shown for the current selection.
  private menuWasShownForCurrentSelection = false;

  private readonly isCoBrowsePanelWithLensOverlayEnabled: boolean =
      loadTimeData.getBoolean('isCoBrowsePanelWithLensOverlayEnabled');
  private overlayBorderGlow: OverlayBorderGlowElement|null = null;

  override get selectionElements() {
    return this.$;
  }

  override getOverlayBorderGlow(): OverlayBorderGlowElement {
    if (!this.overlayBorderGlow) {
      this.overlayBorderGlow =
          this.shadowRoot.querySelector('overlay-border-glow')!;
    }
    return this.overlayBorderGlow;
  }

  protected override shouldAnimateToResizedBounds(): boolean {
    return this.isCoBrowsePanelWithLensOverlayEnabled;
  }

  protected override shouldStartGestureOnTap(): boolean {
    return false;
  }

  override connectedCallback() {
    super.connectedCallback();
    this.listenerIds = [
      ...this.listenerIds,
      this.browserProxy.callbackRouter.onCopyCommand.addListener(
          this.onCopyCommand.bind(this)),
      this.browserProxy.callbackRouter.notifyResultsPanelOpened.addListener(
          this.onNotifyResultsPanelOpened.bind(this)),
    ];
    this.eventTracker_.add(
        document, 'show-selected-text-context-menu',
        (e: CustomEvent<SelectedTextContextMenuData>) => {
          this.highlightedText = e.detail.text;
          this.contentLanguage = e.detail.contentLanguage;
          this.textSelectionStartIndex = e.detail.selectionStartIndex;
          this.textSelectionEndIndex = e.detail.selectionEndIndex;
          this.setShowSelectedTextContextMenu(true);
        });
    this.eventTracker_.add(
        document, 'restore-selected-text-context-menu', () => {
          // show-selected-text-context-menu or
          // update-selected-text-context-menu must be triggered first so that
          // instance variables are set.
          this.setShowSelectedTextContextMenu(true);
        });
    this.eventTracker_.add(
        document, 'update-selected-text-context-menu',
        (e: CustomEvent<SelectedTextContextMenuData>) => {
          this.highlightedText = e.detail.text;
          this.contentLanguage = e.detail.contentLanguage;
          this.textSelectionStartIndex = e.detail.selectionStartIndex;
          this.textSelectionEndIndex = e.detail.selectionEndIndex;
        });
    this.eventTracker_.add(document, 'hide-selected-text-context-menu', () => {
      this.setShowSelectedTextContextMenu(false);
      this.textSelectionStartIndex = -1;
      this.textSelectionEndIndex = -1;
    });
    this.eventTracker_.add(
        document, 'update-selected-region-context-menu',
        (e: CustomEvent<SelectedRegionContextMenuData>) => {
          this.updateSelectedRegionContextMenu(e.detail);

          if (!this.menuWasShownForCurrentSelection &&
              this.showDetectedTextContextMenuOptions) {
            this.setShowSelectedRegionContextMenu(true);
            this.menuWasShownForCurrentSelection = true;
          }
          void this.positionSelectedRegionContextMenu();
        });
    this.eventTracker_.add(
        document, 'show-selected-region-context-menu',
        (e: CustomEvent<SelectedRegionContextMenuData>) => {
          this.updateSelectedRegionContextMenu(e.detail);
          const shouldShow = !this.suppressCopyAsImage ||
              this.showDetectedTextContextMenuOptions;
          this.setShowSelectedRegionContextMenu(shouldShow);
          if (shouldShow) {
            this.menuWasShownForCurrentSelection = true;
          }
          void this.positionSelectedRegionContextMenu();

          // Send an event to the post selection renderer to darken the scrim if
          // text is found within the region so that text gleams are visible.
          if (this.showDetectedTextContextMenuOptions) {
            this.fire('text-found-in-region');
          }
        });
    this.eventTracker_.add(
        document, 'restore-selected-region-context-menu', () => {
          // show-selected-region-context-menu may not have been called yet if
          // we are still waiting for the text layer to receive text. Check for
          // this condition by checking if the box has been set.
          if (this.selectedRegionContextMenuBox !== null) {
            this.setShowSelectedRegionContextMenu(
                !this.suppressCopyAsImage ||
                this.showDetectedTextContextMenuOptions);
            void this.positionSelectedRegionContextMenu();
          }
        });
    this.eventTracker_.add(
        document, 'hide-selected-region-context-menu', () => {
          this.setShowSelectedRegionContextMenu(false);
          this.detectedTextStartIndex = -1;
          this.detectedTextEndIndex = -1;
        });
    this.eventTracker_.add(
        document, 'post-selection-updated',
        (e: CustomEvent<{centerRotatedBox: CenterRotatedBox}>) => {
          this.selectedRegionContextMenuBox = e.detail.centerRotatedBox;
        });
  }

  protected override shouldIgnoreEvent(event: PointerEvent) {
    if (super.shouldIgnoreEvent(event)) {
      return true;
    }
    const elementsAtPoint =
        this.shadowRoot.elementsFromPoint(event.clientX, event.clientY);
    // Do not intercept events that should go to the following elements.
    if (elementsAtPoint.includes(this.$.selectedRegionContextMenu) ||
        elementsAtPoint.includes(this.$.closeButton)) {
      return true;
    }
    return false;
  }

  protected override onPointerenter(event: PointerEvent) {
    super.onPointerenter(event);
    if (!this.isPointerInsideButton) {
      this.fire('set-cursor-tooltip', {
        tooltipType: CursorTooltipType.REGION_SEARCH,
      });
    }
  }

  protected override handleRightClick(event: PointerEvent) {
    if (this.$.textLayer.handleRightClick(event)) {
      return;
    }
    super.handleRightClick(event);
  }

  protected override pointerDownHandled() {
    // If searchbox is stealing focus, we only want to respond to drag gestures,
    // so wait to send gesture started until a drag has happened.
    if (!this.isSearchboxFocused) {
      // If searchbox isn't stealing focus, start the gesture ASAP.
      this.handleGestureStart();
    }
  }

  protected override handleGestureStart() {
    this.suppressCopyAsImage = false;
    super.handleGestureStart();

    // The context menu should have text reset whenever a new selection is
    // started.
    this.detectedTextStartIndex = -1;
    this.detectedTextEndIndex = -1;
    this.showDetectedTextContextMenuOptions = false;
    this.menuWasShownForCurrentSelection = false;

    this.$.textLayer.onSelectionStart();

    if (this.$.postSelectionRenderer.handleGestureStart(this.currentGesture)) {
      this.draggingRespondent = DragFeature.POST_SELECTION;
    } else if (this.$.textLayer.handleGestureStart(this.currentGesture)) {
      // Text is responding to this sequence of gestures.
      this.draggingRespondent = DragFeature.TEXT;
      this.$.postSelectionRenderer.clearSelection();
    }
  }

  protected override handleGestureDrag(event: PointerEvent) {
    assert(this.currentGesture.state === GestureState.DRAGGING);
    // Capture pointer events so gestures still work if the users pointer
    // leaves the selection overlay div. Pointer capture is implicitly
    // released after pointerup or pointercancel events.
    this.setPointerCapture(event.pointerId);

    if (this.draggingRespondent === DragFeature.TEXT) {
      this.setCursorToText();
      this.$.textLayer.handleGestureDrag(this.currentGesture);
    } else if (this.draggingRespondent === DragFeature.POST_SELECTION) {
      this.$.postSelectionRenderer.handleGestureDrag(this.currentGesture);
    } else {
      // Let the features respond to the current drag if no other feature
      // responded first.
      this.setCursorToCrosshair();
      this.draggingRespondent = DragFeature.MANUAL_REGION;
      this.$.postSelectionRenderer.clearSelection();

      // TODO(crbug.com/421002691): follow the convention where the layer
      // should return true if its handling the gesture, and draggingRespondent
      // should be updated. Currently used to trigger the fade in of the
      // darkened scrim.
      this.$.regionSelectionLayer.handleGestureStart(this.currentGesture);
      this.$.regionSelectionLayer.handleGestureDrag(this.currentGesture);
    }
  }

  protected override handleGestureEnd() {
    // Call onSelectionFinish before gesture is handled so the simplified text
    // layer can reset the context menu.
    this.$.textLayer.onSelectionFinish();

    // Allow proper feature to respond to the tap/drag event.
    switch (this.currentGesture.state) {
      case GestureState.DRAGGING:

        // Drag has finished. Let the features respond to the end of a drag.
        if (this.draggingRespondent === DragFeature.MANUAL_REGION) {
          this.$.regionSelectionLayer.handleGestureEnd(this.currentGesture);
        } else if (this.draggingRespondent === DragFeature.TEXT) {
          this.$.textLayer.handleGestureEnd();
        } else if (this.draggingRespondent === DragFeature.POST_SELECTION) {
          this.$.postSelectionRenderer.handleGestureEnd();
          // Fade out scrim which is currently being managed by region selection
          // TODO(crbug.com/420998632): move scrim out to its own component
          this.$.regionSelectionLayer.handlePostSelectionDragGestureEnd();
        }
        break;
      case GestureState.STARTING:
        // This gesture was a tap. Let the features respond to a tap.
        if (this.draggingRespondent === DragFeature.TEXT) {
          this.$.textLayer.handleGestureEnd();
          break;
        }
        if (this.draggingRespondent === DragFeature.NONE &&
            this.$.postSelectionRenderer.handleTapGesture(
                this.currentGesture)) {
          break;
        }
        if (this.$.objectSelectionLayer.handleGestureEnd(this.currentGesture)) {
          break;
        }
        this.$.regionSelectionLayer.handleGestureEnd(this.currentGesture);
        break;
      case GestureState.NOT_STARTED:
      case GestureState.FINISHED:
        // Other states are invalid and ignored.
        break;
      default:
        assertNotReachedCase(this.currentGesture.state);
    }

    this.resetCursor();
    this.fire('selection-finished');
  }

  protected override handleGestureCancel() {
    this.$.textLayer.cancelGesture();
    super.handleGestureCancel();
  }

  protected override resizeSelectionCanvases(
      newWidth: number, newHeight: number) {
    this.$.objectSelectionLayer.setCanvasSizeTo(newWidth, newHeight);
    super.resizeSelectionCanvases(newWidth, newHeight);
    void this.positionSelectedRegionContextMenu();
  }

  // Repositions the context menu to keep it inside the viewport.
  private async positionSelectedRegionContextMenu() {
    await this.updateComplete;
    if (!this.isConnected || !this.selectedRegionContextMenuBox) {
      return;
    }

    const left = this.selectedRegionContextMenuBox.box.x -
        this.selectedRegionContextMenuBox.box.width / 2;
    const top = this.selectedRegionContextMenuBox.box.y -
        this.selectedRegionContextMenuBox.box.height / 2;
    const bottom = this.selectedRegionContextMenuBox.box.y +
        this.selectedRegionContextMenuBox.box.height / 2;

    const menu = this.$.selectedRegionContextMenu;
    // First try to left-align to region.
    menu.style.left = toPercent(left);
    menu.style.right = '';
    if (menu.offsetLeft + menu.offsetWidth > this.canvasWidth) {
      // If menu overflows right, right-align to region.
      menu.style.left = '';
      menu.style.right = '0';
      if (menu.offsetLeft < 0) {
        // If menu overflows left, allow constraining on both sides.
        menu.style.right = '';
      }
    }

    // First try to position below region.
    menu.style.top = `calc(${toPercent(bottom)} + 12px)`;
    menu.style.bottom = '';
    if (this.$.selectionOverlay.offsetTop + menu.offsetTop + menu.offsetHeight >
        window.innerHeight) {
      // If menu overflows bottom, position above region.
      menu.style.top = '';
      menu.style.bottom = `calc(${toPercent(1 - top)} + 12px)`;
      if (this.$.selectionOverlay.offsetTop + menu.offsetTop < 0) {
        // If menu overflows top, position at top of viewport, overlapping the
        // region.
        menu.style.bottom = `calc(${toPercent(1 - top)} + 12px + ${
            this.$.selectionOverlay.offsetTop + menu.offsetTop}px)`;
      }
    }
  }

  // This handles the copying of currently selected text on the overlay. This
  // differs from handleCopyDetectedText() since text must be selected in order
  // to copy.
  private handleCopy(event?: Event) {
    if (shouldIgnoreKeyboardEvent(event)) {
      return;
    }
    this.copyText(
        this.textSelectionStartIndex, this.textSelectionEndIndex,
        this.highlightedText);
  }

  protected onCopyDetectedTextPointerup(event: Event) {
    this.handleCopyDetectedText(event);
  }

  protected onCopyDetectedTextKeyup(event: Event) {
    this.handleCopyDetectedText(event);
  }

  // This handles the copying of detected text on the overlay within a selected
  // region. This differs from handleCopy() since text does not need to be
  // selected to support this copy.
  private handleCopyDetectedText(event?: Event) {
    if (shouldIgnoreKeyboardEvent(event)) {
      return;
    }
    this.setShowSelectedRegionContextMenu(false);

    this.$.textLayer.onCopyDetectedText(
        this.detectedTextStartIndex, this.detectedTextEndIndex,
        this.copyText.bind(this));
  }

  private copyText(textStartIndex: number, textEndIndex: number, text: string) {
    if (textStartIndex < 0 || textEndIndex < 0) {
      return;
    }
    this.browserProxy.handler.copyText(text);
    recordLensOverlayInteraction(INVOCATION_SOURCE, UserAction.kCopyText);
    this.fire('text-copied');
    this.setShowSelectedTextContextMenu(false);
    this.setShowSelectedRegionContextMenu(false);
  }

  private handleSelectText(event?: Event) {
    if (shouldIgnoreKeyboardEvent(event)) {
      return;
    }
    this.$.textLayer.selectAndSendWords(
        this.detectedTextStartIndex, this.detectedTextEndIndex);
    this.$.postSelectionRenderer.clearSelection();
  }

  protected onTranslateDetectedTextPointerup(event: Event) {
    this.handleTranslateDetectedText(event);
  }

  protected onTranslateDetectedTextKeyup(event: Event) {
    this.handleTranslateDetectedText(event);
  }

  private handleTranslateDetectedText(event?: Event) {
    if (shouldIgnoreKeyboardEvent(event)) {
      return;
    }
    this.$.textLayer.selectAndTranslateWords(
        this.detectedTextStartIndex, this.detectedTextEndIndex);

    // Do not clear the post selection renderer. Instead, just hide the region
    // context menu manually.
    this.setShowSelectedRegionContextMenu(false);
  }

  private handleTranslate(event?: Event) {
    if (shouldIgnoreKeyboardEvent(event)) {
      return;
    }
    BrowserProxyImpl.getInstance().handler.issueTranslateSelectionRequest(
        this.highlightedText.replaceAll('\r\n', ' '), this.contentLanguage,
        this.textSelectionStartIndex, this.textSelectionEndIndex);
    this.setShowSelectedTextContextMenu(false);
    recordLensOverlayInteraction(INVOCATION_SOURCE, UserAction.kTranslateText);
  }

  protected onCopyAsImagePointerup(event: Event) {
    this.handleCopyAsImage(event);
  }

  protected onCopyAsImageKeyup(event: Event) {
    this.handleCopyAsImage(event);
  }

  private handleCopyAsImage(event?: Event) {
    if (shouldIgnoreKeyboardEvent(event)) {
      return;
    }
    assert(this.selectedRegionContextMenuBox);
    BrowserProxyImpl.getInstance().handler.copyImage(
        this.selectedRegionContextMenuBox);
    this.setShowSelectedRegionContextMenu(false);
    recordLensOverlayInteraction(INVOCATION_SOURCE, UserAction.kCopyAsImage);
    this.fire('copied-as-image');
  }

  // Make the cursor disappear when entering selectable buttons, as if leaving
  // the overlay.
  protected onButtonPointerenter() {
    this.isPointerInside = false;
    this.isPointerInsideButton = true;
    // Hide the cursor tooltip.
    this.fire('set-cursor-tooltip', {tooltipType: CursorTooltipType.NONE});
  }

  protected onButtonPointerleave() {
    this.isPointerInside = true;
    this.isPointerInsideButton = false;
    // Reshow the cursor tooltip.
    this.fire('set-cursor-tooltip', {
      tooltipType: CursorTooltipType.REGION_SEARCH,
    });
  }

  // Sets the text context menu to be visible or not, and logs the shown
  // context menu options.
  private setShowSelectedTextContextMenu(shouldShow: boolean) {
    if (shouldShow && !this.showSelectedTextContextMenu) {
      // If the context menu was not being shown earlier, but will be now, log
      // the shown context menu options.
      recordContextMenuOptionShown(
          INVOCATION_SOURCE, ContextMenuOption.COPY_TEXT);
      recordContextMenuOptionShown(
          INVOCATION_SOURCE, ContextMenuOption.TRANSLATE_TEXT);
    }
    this.showSelectedTextContextMenu = shouldShow;
  }

  // Sets the region context menu to be visible or not, and logs the shown
  // context menu options.
  private setShowSelectedRegionContextMenu(shouldShow: boolean) {
    if (shouldShow && !this.showSelectedRegionContextMenu) {
      // If the context menu was not being shown earlier, but will be now, log
      // the shown context menu options.
      if (this.showDetectedTextContextMenuOptions) {
        // A copy text in region context menu option is shown.
        recordContextMenuOptionShown(
            INVOCATION_SOURCE, ContextMenuOption.COPY_TEXT_IN_REGION);
        recordContextMenuOptionShown(
            INVOCATION_SOURCE, ContextMenuOption.TRANSLATE_TEXT_IN_REGION);
      }
      if (!this.suppressCopyAsImage) {
        recordContextMenuOptionShown(
            INVOCATION_SOURCE, ContextMenuOption.COPY_AS_IMAGE);
      }
    }
    this.showSelectedRegionContextMenu = shouldShow;
  }

  private onCopyCommand() {
    this.$.textLayer.onCopyDetectedText(
        this.detectedTextStartIndex, this.detectedTextEndIndex,
        this.copyText.bind(this));
  }

  private updateSelectedRegionContextMenu(data: SelectedRegionContextMenuData) {
    this.selectedRegionContextMenuBox = data.box;
    this.detectedTextStartIndex = data.selectionStartIndex;
    this.detectedTextEndIndex = data.selectionEndIndex;
    this.showDetectedTextContextMenuOptions =
        this.detectedTextStartIndex !== -1 && this.detectedTextEndIndex !== -1;
    this.highlightedText = data.text ?? this.highlightedText;
  }

  private onNotifyResultsPanelOpened() {
    // No-op if the side panel was already opened.
    if (this.sidePanelOpened) {
      return;
    }
    // The close button should be showing on the selection overlay. Record this
    // as a close button impression if the side panel was not already opened.
    recordLensOverlaySelectionCloseButtonShown(INVOCATION_SOURCE);
    this.sidePanelOpened = true;
  }

  protected onCloseButtonClick() {
    // If the user manages to click the close button multiple times, only
    // record the first click. This is to avoid overcounting the number of
    // times the close button is used.
    if (!this.closeButtonUsedRecorded) {
      recordLensOverlaySelectionCloseButtonUsed(INVOCATION_SOURCE);
      this.closeButtonUsedRecorded = true;
    }
    this.browserProxy.handler.closeRequestedByOverlayCloseButton();
  }

  protected override onFinishReshowOverlay() {
    recordLensOverlaySelectionCloseButtonShown(INVOCATION_SOURCE);
    super.onFinishReshowOverlay();
  }

  getShowSelectedRegionContextMenuForTesting() {
    return this.showSelectedRegionContextMenu;
  }

  getShowSelectedTextContextMenuForTesting() {
    return this.showSelectedTextContextMenu;
  }

  getShowDetectedTextContextMenuOptionsForTesting() {
    return this.showDetectedTextContextMenuOptions;
  }

  getSuppressCopyAsImageForTesting() {
    return this.suppressCopyAsImage;
  }

  handleSelectTextForTesting() {
    this.handleSelectText();
  }

  handleTranslateDetectedTextForTesting() {
    this.handleTranslateDetectedText();
  }

  handleCopyForTesting() {
    this.handleCopy();
  }

  handleCopyDetectedTextForTesting() {
    this.handleCopyDetectedText();
  }

  handleTranslateForTesting() {
    this.handleTranslate();
  }

  handleCopyAsImageForTesting() {
    this.handleCopyAsImage();
  }

  setSearchboxFocusForTesting(isFocused: boolean) {
    this.isSearchboxFocused = isFocused;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'lens-selection-overlay': SelectionOverlayElement;
  }
}

customElements.define(SelectionOverlayElement.is, SelectionOverlayElement);
