// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import * as fillConstants from '//components/autofill/ios/form_util/resources/fill_constants.js';
import * as inferenceUtil from '//components/autofill/ios/form_util/resources/fill_element_inference_util.js';
import {findChildText, hasTagName, isFormControlElement, isSelectElement} from '//components/autofill/ios/form_util/resources/fill_element_inference_util.js';
import {setUniqueIDIfNeeded} from '//components/autofill/ios/form_util/resources/renderer_id.js';
import {gCrWeb} from '//ios/web/public/js_messaging/resources/gcrweb.js';
import {generateRandomId, isTextField, removeQueryAndReferenceFromURL, trim} from '//ios/web/public/js_messaging/resources/utils.js';

const parentElementGetter =
    Object.getOwnPropertyDescriptor(Node.prototype, 'parentElement')?.get;
const isContentEditableGetter =
    Object.getOwnPropertyDescriptor(HTMLElement.prototype, 'isContentEditable')
        ?.get;

/**
 * Helper to check if an autofill form feature is enabled.
 */
function isFeatureEnabled(featureName: string): boolean {
  if (!gCrWeb.hasRegisteredApi('autofill_form_features')) {
    return false;
  }
  return gCrWeb.getRegisteredApi('autofill_form_features')
      .getFunction(featureName)();
}

/**
 * Returns true if autofill optimization form search is enabled.
 */
// TODO(crbug.com/520101866): Use call arguments to avoid placeholder
// replacement in java_script_feature.mm.
export function isAutofillOptimizationFormSearchEnabled(): boolean {
  return (window as any).gCrWebPlaceholderAutofillOptimizationFormSearch;
}

/**
 * Base class for objects that are intended to be JSON stringified.
 * This class ensures that any `toJSON` method on the prototype is nulled out
 * to prevent unexpected behavior from site-defined `toJSON` overrides.
 */
class JsonSafeObject {
  static {
    (this.prototype as any).toJSON = null;
  }
}

// TODO(crbug.com/469457516): Update the variables in the classes to follow the
// naming convention.
/* eslint-disable @typescript-eslint/naming-convention */

export class AutofillFormFieldData extends JsonSafeObject {
  name: string = '';
  value: string = '';
  renderer_id: string = '';
  form_control_type: string = '';
  autocomplete_attribute?: string;
  max_length?: number;
  is_autofilled?: boolean;
  is_focusable: boolean = false;
  should_autocomplete: boolean = false;
  role?: number;
  placeholder_attribute: string = '';
  aria_label: string = '';
  aria_description: string = '';
  option_texts?: string[];
  option_values?: string[];
  label?: string;
  identifier?: string;
  name_attribute?: string;
  id_attribute?: string;
  pattern_attribute?: string;
  challenge?: string;
  should_insert_at_cursor?: boolean;
}

export class AutofillFormData extends JsonSafeObject {
  name: string = '';
  renderer_id?: string;
  origin: string = '';
  action: string = '';
  fields: AutofillFormFieldData[] = [];
  host_frame: string = '';
  child_frames?: FrameTokenWithPredecessor[];
  name_attribute?: string;
  id_attribute?: string;
}
/* eslint-enable @typescript-eslint/naming-convention */

export declare interface FrameTokenWithPredecessor {
  token: string;
  predecessor: number;
}

/*
 Name of the html attribute used for storing the remote frame token assigned to
 the current html document.
 */
const REMOTE_FRAME_TOKEN_ATTRIBUTE = '__gCrRemoteFrameToken';

/**
 * Acquires the specified DOM `attribute` from the DOM `element` and returns
 * its lower-case value, or null if not present.
 *
 * @param element A DOM element.
 * @param attribute An attribute name.
 * @return Lowercase value of DOM element or null if not present.
 */
function getLowerCaseAttribute(
    element: Element | null, attribute: string): string | null {
  if (!element) {
    return null;
  }
  const value = element.getAttribute(attribute);
  if (value) {
    return value.toLowerCase();
  }
  return null;
}

/**
 * Returns true if an element can be autocompleted.
 *
 * This method aims to provide the same logic as method
 *     bool autoComplete() const
 * in chromium/src/third_party/WebKit/Source/WebKit/chromium/src/
 * WebFormElement.cpp.
 *
 * @param element An element to check if it can be autocompleted.
 * @return true if element can be autocompleted.
 */
export function shouldAutocomplete(
    element: fillConstants.FormControlElement|null): boolean {
  if (!element) {
    return false;
  }
  if (getLowerCaseAttribute(element, 'autocomplete') === 'off') {
    return false;
  }
  if (getLowerCaseAttribute(element.form, 'autocomplete') === 'off') {
    return false;
  }
  return true;
}

/**
 * Sets the value of a data-bound input using AngularJS.
 *
 * The method first set the value using the val() method. Then, if input is
 * bound to a model value, it sets the model value.
 * Documentation of relevant modules of AngularJS can be found at
 * https://docs.angularjs.org/guide/databinding
 * https://docs.angularjs.org/api/auto/service/$injector
 * https://docs.angularjs.org/api/ng/service/$parse
 *
 * @param value The value the input element will be set.
 * @param input The input element of which the value is set.
 */
function setInputElementAngularValue(
    value: string, input: Element | null): void {
  if (!input || !window['angular']) {
    return;
  }
  const angularElement =
      window['angular'].element && window['angular'].element(input);
  if (!angularElement) {
    return;
  }
  angularElement.val(value);
  const angularModel = angularElement.data && angularElement.data('ngModel');
  const angularScope = angularElement.scope();
  if (!angularModel || !angularScope) {
    return;
  }
  angularElement.injector().invoke([
    '$parse',
    function(parse: Function) {
      const setter = parse(angularModel);
      setter.assign(angularScope, value);
    },
  ]);
}

/**
 * Sets the value of an input, dispatches the events on the changed element and
 * call `callback` if it is defined.
 *
 * It is based on the logic in
 *
 *     void setValue(const WebString&, bool sendChangeEvent = false)
 *
 * in chromium/src/third_party/WebKit/Source/WebKit/chromium/src/
 * WebInputElement.cpp, which calls
 *    void setValue(const String& value, TextFieldEventBehavior eventBehavior)
 * or
 *    void setChecked(bool nowChecked, TextFieldEventBehavior eventBehavior)
 * in chromium/src/third_party/WebKit/Source/core/html/HTMLInputElement.cpp.
 *
 * @param value The value the input element will be set.
 * @param input The input element of which the value is set.
 * @param callback Callback function called after the input
 *     element's value is changed.
 * @return Whether the value has been set successfully.
 */
export function setInputElementValue(
    value: string, input: HTMLInputElement|null,
    callback: Function|undefined = undefined): boolean {
  if (!input) {
    return false;
  }

  const activeElement = document.activeElement;
  if (input !== activeElement) {
    createAndDispatchHTMLEvent(activeElement, 'blur', true, false);
    createAndDispatchHTMLEvent(input, 'focus', true, false);
  }

  const filled = setInputElementValueInternal(value, input);
  if (callback) {
    callback();
  }

  if (input !== activeElement) {
    createAndDispatchHTMLEvent(input, 'blur', true, false);
    createAndDispatchHTMLEvent(activeElement, 'focus', true, false);
  }
  return filled;
}

/**
 * Replaces the selected text (or inserts at the current cursor position) in an
 * input element without overwriting the entire field.
 *
 * @param value The value to replace or insert.
 * @param input The input element where selection is replaced.
 * @return Whether the value has been set successfully.
 */
export function insertInputElementValueAtCursor(
    value: string, input: HTMLInputElement): boolean {
  const activeElement = document.activeElement;
  if (input !== activeElement) {
    // Dispatch synthetic blur and focus events to simulate the user lifecycle.
    createAndDispatchHTMLEvent(activeElement, 'blur', true, false);
    createAndDispatchHTMLEvent(input, 'focus', true, false);
  }

  const currentVal = input.value ?? '';
  const endOfVal = currentVal.length;
  // Some input types may return null for selectionStart
  // and selectionEnd. Fall back to the end of the value in those cases.
  const selStart = (typeof input.selectionStart === 'number') ?
      input.selectionStart :
      endOfVal;
  const selEnd =
      (typeof input.selectionEnd === 'number') ? input.selectionEnd : endOfVal;

  const newVal =
      currentVal.slice(0, selStart) + value + currentVal.slice(selEnd);

  const filled = setInputElementValueInternal(newVal, input);

  const newCursorPos = selStart + value.length;
  // Set the cursor position to the end of the inserted value.
  input.setSelectionRange(newCursorPos, newCursorPos);

  if (input !== activeElement) {
    // Dispatch synthetic blur and focus events to simulate the user lifecycle.
    createAndDispatchHTMLEvent(input, 'blur', true, false);
    createAndDispatchHTMLEvent(activeElement, 'focus', true, false);
  }
  return filled;
}

/**
 * Returns true if autofill support contenteditable is enabled.
 */
export function isAutofillSupportContentEditableEnabled(): boolean {
  return isFeatureEnabled('isAutofillSupportContentEditableEnabled');
}

/**
 * Checks if an element is contenteditable. Reads `isContentEditable` via the
 * `HTMLElement` prototype getter to protect against DOM clobbering (e.g.
 * `<form><input name="isContentEditable">`).
 *
 * @param element The element to check.
 * @return True if the element is contenteditable.
 */
export function isContentEditable(element: Element|null|undefined): boolean {
  if (!isAutofillSupportContentEditableEnabled() || !element) {
    return false;
  }
  try {
    return Boolean(
        isContentEditableGetter ? isContentEditableGetter.call(element) :
                                  (element as HTMLElement).isContentEditable);
  } catch {
    return false;
  }
}

/**
 * Returns the outermost `contenteditable` ancestor of `element` (stopping at
 * `document.body`), or `null` if `element` is not `contenteditable`. Reads
 * `parentElement` via the `Node` prototype getter to protect against
 * `HTMLFormElement` DOM clobbering.
 */
export function getRootEditableElement(element: Element|null|undefined):
    Element|null {
  if (!isContentEditable(element)) {
    return null;
  }
  let root = element!;
  let parent: Element|null =
      parentElementGetter ? parentElementGetter.call(root) : root.parentElement;
  while (root !== document.body && parent && isContentEditable(parent)) {
    root = parent;
    parent = parentElementGetter ? parentElementGetter.call(root) :
                                   root.parentElement;
  }
  return root;
}

/**
 * Sets or inserts a value into a contenteditable element.
 *
 * @param value The value to fill or insert.
 * @param element The contenteditable element.
 * @param insertAtCursor Whether to insert at current cursor/selection or
 *     replace content.
 * @return Whether the value was successfully filled.
 */
export function setContentEditableValue(
    value: string, element: HTMLElement,
    insertAtCursor: boolean = true): boolean {
  let filled = false;
  if (insertAtCursor) {
    // `document.execCommand('insertText')` is used intentionally (despite
    // standards deprecation) to preserve browser undo/redo history and trigger
    // native input events for contenteditable elements in WebKit.
    // Avoid calling `.focus` for now and simply fail the filling when
    // `element` and `document.activeElement` don't share the same root editing
    // host.
    try {
      const activeRoot = getRootEditableElement(document.activeElement);
      if (activeRoot && activeRoot === getRootEditableElement(element)) {
        filled = document.execCommand('insertText', false, value);
      }
    } catch (e) {
      filled = false;
    }
  } else {
    // Direct replacement fallback when inserting at cursor is disabled.
    element.textContent = value;
    filled = true;
  }

  if (filled) {
    notifyElementValueChanged(element);
  }
  return filled;
}

declare interface PropertyDescriptor {
    get(): string;
    set?(): void;
    configurable: boolean;
}

/**
 * Internal function to set the element value.
 *
 * @param value The value the input element will be set.
 * @param input The input element of which the value is set.
 * @return Whether the value has been set successfully.
 */
function setInputElementValueInternal(
    value: string, input: HTMLInputElement): boolean {
  const propertyName = (input.type === 'checkbox' || input.type === 'radio') ?
      'checked' :
      'value';
  if (input.type !== 'select-one' && input.type !== 'checkbox' &&
      input.type !== 'radio') {
    // In HTMLInputElement.cpp there is a check on canSetValue(value), which
    // returns false only for file input. As file input is not relevant for
    // autofill and this method is only used for autofill for now, there is no
    // such check in this implementation.
    value = sanitizeValueForInputElement(value, input);
  }

  // Return early if the value hasn't changed.
  if (input[propertyName] === value) {
    return false;
  }

  // When the user inputs a value in an HTMLInput field, the property setter is
  // not called. The different frameworks often call it explicitly when
  // receiving the input event.
  // This is probably due to the sync between the HTML object and the DOM
  // object.
  // The sequence of event is: User input -> input event -> setter.
  // When the property is set programmatically (input.value = 'foo'), the setter
  // is called immediately (then probably called again on the input event)
  // JS input -> setter.
  // The only way to emulate the user behavior is to override the property
  // The getter will return the new value to emulate the fact the the HTML
  // value was updated without calling the setter.
  // The setter simply forwards the set to the older property descriptor.
  // Once the setter has been called, just forward get and set calls.

  const oldPropertyDescriptor =
      Object.getOwnPropertyDescriptor(input, propertyName);
  const overrideProperty =
      oldPropertyDescriptor && oldPropertyDescriptor.configurable;
  let setterCalled = false;

  if (overrideProperty) {
    const newProperty: PropertyDescriptor = {
      get() {
        if (setterCalled && oldPropertyDescriptor.get) {
          return oldPropertyDescriptor.get.call(input);
        }
        // Simulate the fact that the HTML value has been set but not yet the
        // property.
        return value + '';
      },
      configurable: true,
    };
    if (oldPropertyDescriptor.set) {
      newProperty.set = function() {
        setterCalled = true;
        oldPropertyDescriptor.set!.call(input, value);
      };
    }
    Object.defineProperty(input, propertyName, newProperty);
  } else {
    setterCalled = true;
    (input[propertyName] as boolean|string) = value;
  }

  if (window['angular']) {
    // The page uses the AngularJS framework. Update the angular value before
    // sending events.
    setInputElementAngularValue(value, input);
  }
  notifyElementValueChanged(input);

  if (overrideProperty) {
    Object.defineProperty(input, propertyName, oldPropertyDescriptor);
    if (!setterCalled) {
      // The setter was never called. This may be intentional (the framework
      // ignored the input event) or not (the event did not conform to what
      // framework expected). The whole function will likely fail, but try to
      // set the value directly as a last try.
      (input[propertyName] as boolean|string) = value;
    }
  }
  return true;
}

/**
 * Returns a sanitized value of proposedValue for a given input element type.
 *
 * @param proposedValue The proposed value.
 * @param element The element for which the proposedValue is to be
 *     sanitized.
 * @return The sanitized value.
 */
export function sanitizeValueForInputElement(
    proposedValue: string|null, element: Element): string {
  if (!proposedValue) {
    return '';
  }

  if (isTextField(element)) {
    return sanitizeValueForTextFieldInputType(
        proposedValue, element as HTMLInputElement);
  }
  if (inferenceUtil.isDateField(element) &&
      isFeatureEnabled('isAutofillSupportDateInputEnabled')) {
    return sanitizeValueForDateInputType(proposedValue);
  }
  return proposedValue;
}

/**
 * Returns a sanitized value for a date input field.
 *
 * @param proposedValue The proposed value.
 * @return The sanitized value.
 */
function sanitizeValueForDateInputType(proposedValue: string): string {
  // Date picker HTML elements accept only dates in the format YYYY-MM-DD
  // (ISO 8601) by spec.
  const dateRegex = /^\d{4}-\d{2}-\d{2}$/;
  if (!dateRegex.test(proposedValue)) {
    return '';
  }
  return proposedValue;
}

/**
 * Returns a sanitized value for a text field.
 *
 * The logic is based on `String sanitizeValue(const String&)`
 * in chromium/src/third_party/WebKit/Source/core/html/TextFieldInputType.h
 * Note this method is overridden in EmailInputType and NumberInputType.
 *
 * @param proposedValue The proposed value.
 * @param element The element for which the proposedValue is to be
 *     sanitized.
 * @return The sanitized value.
 */
function sanitizeValueForTextFieldInputType(
    proposedValue: string, element: HTMLInputElement): string {
  const textFieldElementType = element.type;
  if (textFieldElementType === 'email') {
    return sanitizeValueForEmailInputType(proposedValue, element);
  } else if (textFieldElementType === 'number') {
    return sanitizeValueForNumberInputType(proposedValue);
  }
  const valueWithLineBreakRemoved = proposedValue.replace(/(\r\n|\n|\r)/gm, '');
  // TODO(chenyu): Should we also implement numCharactersInGraphemeClusters()
  // in chromium/src/third_party/WebKit/Source/core/platform/text/
  // TextBreakIterator.cpp and call it here when computing newLength?
  // Different from the implementation in TextFieldInputType.h, where a limit
  // on the text length is considered due to
  // https://bugs.webkit.org/show_bug.cgi?id=14536, no such limit is
  // considered here for now.
  let newLength = valueWithLineBreakRemoved.length;
  // This logic is from method String limitLength() in TextFieldInputType.h
  for (let i = 0; i < newLength; ++i) {
    const current = valueWithLineBreakRemoved[i]!;
    if (current < ' ' && current !== '\t') {
      newLength = i;
      break;
    }
  }
  return valueWithLineBreakRemoved.substring(0, newLength);
}

/**
 * Returns the sanitized value for an email input.
 *
 * The logic is based on
 *
 *     String EmailInputType::sanitizeValue(const String& proposedValue) const
 *
 * in chromium/src/third_party/WebKit/Source/core/html/EmailInputType.cpp
 *
 * @param proposedValue The proposed value.
 * @param element The element for which the proposedValue is to be
 *     sanitized.
 * @return The sanitized value.
 */
function sanitizeValueForEmailInputType(
    proposedValue: string, element: HTMLInputElement): string {
  const valueWithLineBreakRemoved = proposedValue.replace(/(\r\n|\n\r)/gm, '');

  if (!element.multiple) {
    return trim(proposedValue);
  }
  const addresses = valueWithLineBreakRemoved.split(',');
  for (let i = 0; i < addresses.length; ++i) {
    addresses[i] = trim(addresses[i]!);
  }
  return addresses.join(',');
}


/**
 * Returns the sanitized value of a proposed value for a number input.
 *
 * The logic is based on
 *
 *     String NumberInputType::sanitizeValue(const String& proposedValue)
 *         const
 *
 * in chromium/src/third_party/WebKit/Source/core/html/NumberInputType.cpp
 *
 * Note in this implementation method Number() is used in the place of method
 * parseToDoubleForNumberType() called in NumberInputType.cpp.
 *
 * @param proposedValue The proposed value.
 * @return The sanitized value.
 */
function sanitizeValueForNumberInputType(proposedValue: string): string {
  const sanitizedValue = Number(proposedValue);
  if (isNaN(sanitizedValue)) {
    return '';
  }
  return sanitizedValue.toString();
}

/**
 * Creates and sends notification that element has changed.
 *
 * Send events that 'mimic' the user typing in a field.
 * 'input' event is often use in case of a text field, and 'change'event is
 * more often used in case of selects.
 *
 * @param {Element} element The element that changed.
 */
function notifyElementValueChanged(element: Element): void {
  createAndDispatchHTMLEvent(element, 'keydown', true, false);
  createAndDispatchHTMLEvent(element, 'keypress', true, false);
  createAndDispatchHTMLEvent(element, 'input', true, false);
  createAndDispatchHTMLEvent(element, 'keyup', true, false);
  createAndDispatchHTMLEvent(element, 'change', true, false);
}

/**
 * Creates and dispatches an HTML event.
 *
 * @param {Element} element The element for which an event is created.
 * @param {string} type The type of the event.
 * @param {boolean} bubbles A boolean indicating whether the event should
 *     bubble up through the event chain or not.
 * @param {boolean} cancelable A boolean indicating whether the event can be
 *     canceled.
 */
function createAndDispatchHTMLEvent(
    element: Element | null, type: string, bubbles: boolean,
    cancelable: boolean): void {
  const event =
      new Event(type, {bubbles: bubbles, cancelable: cancelable});
  element?.dispatchEvent(event);
}

/**
 * Converts a relative URL into an absolute URL.
 */
function absoluteURL(doc: Document, relativeURL: string): string {
  // In the case of data: URL-based pages, relativeURL === absoluteURL.
  if (doc.location.protocol === 'data:') {
    return doc.location.href;
  }
  let urlNormalizer = doc['__gCrWebURLNormalizer'];
  if (!urlNormalizer) {
    urlNormalizer = doc.createElement('a');
    doc['__gCrWebURLNormalizer'] = urlNormalizer;
  }

  // Use the magical quality of the <a> element. It automatically converts
  // relative URLs into absolute ones.
  urlNormalizer.href = relativeURL;
  return urlNormalizer.href;
}

/**
 * Returns a canonical action for `formElement`. It works the same as upstream
 * function GetCanonicalActionForForm.
 * @return Canonical action.
 */
export function getCanonicalActionForForm(formElement: HTMLFormElement):
    string {
  const rawAction = formElement.getAttribute('action') || '';
  const absoluteUrl = absoluteURL(formElement.ownerDocument, rawAction);
  return removeQueryAndReferenceFromURL(absoluteUrl);
}

declare interface OptionFieldStrings {
  option_values?: string[]&{toJSON?: string | null};
  option_texts?: string[]&{toJSON?: string | null};
}

/**
 * Fills `field` data with the values of the <option> elements present in
 * `selectElement`.
 *
 * It is based on the logic in
 *     void GetOptionStringsFromElement(const WebSelectElement& select_element,
 *                                      std::vector<string16>* option_values,
 *                                      std::vector<string16>* option_texts)
 * in chromium/src/components/autofill/content/renderer/form_autofill_util.cc.
 *
 * @param selectElement A select element from which option data are
 *     extracted.
 * @param field A field that will contain the extracted option
 *     information.
 */
export function getOptionStringsFromElement(
    selectElement: HTMLSelectElement, field: OptionFieldStrings): void {
  field.option_values = [];
  // Protect against custom implementation of Array.toJSON in host pages.
  field.option_values.toJSON = null;
  field.option_texts = [];
  field.option_texts.toJSON = null;
  const options = selectElement.options;
  for (let i = 0; i < options.length; ++i) {
    const option = options[i]!;
    field.option_values.push(
        option.value.substring(0, fillConstants.MAX_STRING_LENGTH));
    field.option_texts.push(
        option.text.substring(0, fillConstants.MAX_STRING_LENGTH));
  }
}

/**
 * Returns the value in a way similar to the C++ version of node.value,
 * used in src/components/autofill/content/renderer/form_autofill_util.h.
 * Newlines and tabs are stripped.
 *
 * Note: this method tries to match the behavior of Blink for the select
 * element. On Blink, a select element with a first option that is disabled and
 * not explicitly selected will automatically select the second element.
 * On WebKit, the disabled element is enabled until user interacts with it.
 * As the result of this method will be used by code written for Blink, match
 * the behavior on it.
 *
 * @param element An element to examine.
 * @return The value for `element`.
 */
export function valueForElement(
    element: fillConstants.FormControlElement|HTMLOptionElement): string {
  let value = element.value;
  if (isSelectElement(element)) {
    const selectElement = element as HTMLSelectElement;
    if (selectElement.options.length > 0 && selectElement.selectedIndex === 0 &&
        selectElement.options[0]!.disabled &&
        !selectElement.options[0]!.hasAttribute('selected')) {
      for (const option of selectElement.options) {
        if (!option.disabled || option.hasAttribute('selected')) {
          value = option.value;
          break;
        }
      }
    }
  }
  return (value || '').replace(/[\n\t]/gm, '');
}

/**
 * Returns the coalesced child text of the elements who's ids are found in
 * the `attribute` of `element`.
 *
 * For example, given this document...
 *
 *      <div id="billing">Billing</div>
 *      <div>
 *        <div id="name">Name</div>
 *        <input id="field1" type="text" aria-labelledby="billing name"/>
 *     </div>
 *     <div>
 *       <div id="address">Address</div>
 *       <input id="field2" type="text" aria-labelledby="billing address"/>
 *     </div>
 *
 * The coalesced text by the id_list found in the aria-labelledby attribute
 * of the field1 input element would be "Billing Name" and for field2 it would
 * be "Billing Address".
 */
function coalesceTextByIdList(
    element: Element|null, attribute: string): string {
  if (isAutofillOptimizationFormSearchEnabled()) {
    if (!element) {
      return '';
    }

    const idsAttr = element.getAttribute(attribute);
    if (!idsAttr) {
      return '';
    }

    const ids = idsAttr.trim().split(/\s+/);
    const resultStrings: string[] = [];
    for (const id of ids) {
      if (!id) {
        continue;
      }
      const el = document.getElementById(id);
      if (el) {
        const text = findChildText(el);
        if (text.length > 0) {
          resultStrings.push(text);
        }
      }
    }
    return resultStrings.join(' ');
  } else {
    if (!element) {
      return '';
    }

    const ids = element.getAttribute(attribute);
    if (!ids) {
      return '';
    }

    return ids.trim()
        .split(/\s+/)
        .map(function(i) {
          return document.getElementById(i);
        })
        .filter(function(e) {
          return e !== null;
        })
        .map(function(n) {
          return findChildText(n!);
        })
        .filter(function(s) {
          return s.length > 0;
        })
        .join(' ')
        .trim();
  }
}

/**
 * Returns the coalesced text referenced by the aria-labelledby attribute
 * or the value of the aria-label attribute, with priority given to the
 * aria-labelledby text.
 */
export function getAriaLabel(element: Element): string {
  let label = coalesceTextByIdList(element, 'aria-labelledby');
  if (!label) {
    label = element.getAttribute('aria-label') || '';
  }
  return label.trim();
}

/**
 * Returns the coalesced text referenced by the aria-describedby attribute.
 */
export function getAriaDescription(element: Element): string {
  return coalesceTextByIdList(element, 'aria-describedby');
}

/**
 * Searches an element's ancestors to see if the element is inside a <form> or
 * <fieldset>.
 *
 * It is based on the logic in
 *     bool (const WebElement& element)
 * in chromium/src/components/autofill/content/renderer/form_cache.cc
 *
 * @param element An element to examine.
 * @return Whether the element is inside a <form> or <fieldset>.
 */
export function isElementInsideFormOrFieldSet(element: Element): boolean {
  let parentNode = element.parentNode;
  while (parentNode) {
    if ((parentNode.nodeType === Node.ELEMENT_NODE) &&
        (hasTagName(parentNode as Element, 'form') ||
         hasTagName(parentNode as Element, 'fieldset'))) {
      return true;
    }
    parentNode = parentNode.parentNode;
  }
  return false;
}

/**
 * Check if the node is visible.
 *
 * @param node The node to be processed.
 * @return Whether the node is visible or not.
 */
export function isVisibleNode(node: Node): boolean {
  if (!node) {
    return false;
  }

  if (node.nodeType === Node.ELEMENT_NODE) {
    const style = window.getComputedStyle(node as Element);
    if (style.visibility === 'hidden' || style.display === 'none') {
      return false;
    }
  }

  // Verify all ancestors are focusable.
  return !node.parentNode || isVisibleNode(node.parentNode);
}

/**
 * @param element Form or form input element.
 * @return Unique stable ID converted to string..
 */
export function getUniqueID(element: any): string {
  // `setUniqueIDIfNeeded` is only available in the isolated content world,
  // so we check for the autofill API to confirm the context before invoking.
  if (gCrWeb.hasRegisteredApi('autofill')) {
    setUniqueIDIfNeeded(element);
  }

  try {
    const uniqueIDSymbol = fillConstants.ID_SYMBOL;
    if (typeof element[uniqueIDSymbol] !== 'undefined' &&
        !isNaN(element[uniqueIDSymbol]!)) {
      return element[uniqueIDSymbol].toString();
    } else {
      // Use the fallback value stored in the DOM. This will happen when the
      // script is running in the page content world. JavaScript properties are
      // not shared across content worlds. This means that `element[uniqueID]`
      // will not have value in the page content world because it was set in the
      // isolated content world.
      const valueInDOM =
          element.getAttribute(fillConstants.UNIQUE_ID_ATTRIBUTE);

      // Check that there is a valid integer ID stored in the DOM. If not,
      // return the fallback value.
      return isNaN(parseInt(valueInDOM)) ? fillConstants.RENDERER_ID_NOT_SET :
                                           valueInDOM;
    }
  } catch (e) {
    return fillConstants.RENDERER_ID_NOT_SET;
  }
}

export function setRemoteFrameToken(token: string) {
  document.documentElement.setAttribute(REMOTE_FRAME_TOKEN_ATTRIBUTE, token);
}

export function getRemoteFrameToken(): string|null {
  return document.documentElement.getAttribute(REMOTE_FRAME_TOKEN_ATTRIBUTE);
}

export function getOrCreateRemoteFrameToken(): string {
  const remoteFrameToken = getRemoteFrameToken();
  if (remoteFrameToken) {
    return remoteFrameToken;
  }

  const newRemoteFrameToken = generateRandomId();
  // Store the remote token in the DOM. Page content world scripts will be able
  // to read it and send it in the payload of their messages to the browser. The
  // browser layer uses remote tokens to map page content world frames to their
  // isolated world counter parts, which is where the rest of Autofill lives.
  setRemoteFrameToken(newRemoteFrameToken);
  return newRemoteFrameToken;
}

/**
 * Get all form control elements from document that are not part of a form.
 * Also append the fieldsets encountered that are not part of a form to
 * |fieldsets|.
 *
 * It is based on the logic in:
 *     std::vector<WebFormControlElement>
 *     GetUnownedAutofillableFormFieldElements(
 *         const WebElementCollection& elements,
 *         std::vector<WebElement>* fieldsets);
 * in chromium/src/components/autofill/content/renderer/form_autofill_util.cc.
 *
 * In the C++ version, |fieldsets| can be NULL, in which case we do not try to
 * append to it.
 *
 * @param fieldsets out param for unowned fieldsets.
 * @return The elements that are not part of a form.
 */
export function getUnownedAutofillableFormFieldElements(
    fieldsets: Element[]): fillConstants.FormControlElement[] {
  const elements = isAutofillOptimizationFormSearchEnabled() ?
      document.querySelectorAll('input, select, textarea, fieldset') :
      document.all;
  const unownedFieldsetChildren: fillConstants.FormControlElement[] = [];
  for (const element of elements) {
    if (isFormControlElement(element)) {
      const formControlElement = element as fillConstants.FormControlElement;
      if (!formControlElement.form) {
        unownedFieldsetChildren.push(formControlElement);
      }
    }

    if (inferenceUtil.hasTagName(element, 'fieldset') &&
        !isElementInsideFormOrFieldSet(element)) {
      fieldsets.push(element);
    }
  }
  return extractAutofillableElementsFromSet(unownedFieldsetChildren);
}

/**
 * Returns the auto-fillable form control elements in |formElement|.
 *
 * It is based on the logic in:
 *     std::vector<blink::WebFormControlElement>
 *     ExtractAutofillableElementsFromSet(
 *         const WebVector<WebFormControlElement>& control_elements);
 * in chromium/src/components/autofill/content/renderer/form_autofill_util.h.
 *
 * @param controlElements Set of control elements.
 * @return The array of autofillable elements.
 */
function extractAutofillableElementsFromSet(
    controlElements: fillConstants.FormControlElement[]):
    fillConstants.FormControlElement[] {
  const autofillableElements: fillConstants.FormControlElement[] = [];
  for (const element of controlElements) {
    if (!inferenceUtil.isAutofillableElement(element)) {
      continue;
    }
    autofillableElements.push(element);
  }
  return autofillableElements;
}

/**
 * Stores a reference to the original JSON.stringify function.
 * This is done to prevent websites from overriding JSON.stringify and
 * potentially breaking autofill functionalities that rely on it.
 */
const JSONStringify = JSON.stringify;

/**
 * Returns a string that is formatted according to the JSON syntax rules.
 * This is equivalent to the built-in JSON.stringify() function, but is
 * less likely to be overridden by the website itself.
 * @param value The value to convert to JSON.
 * @return The JSON representation of value.
 */
export function stringify(value: any): string {
  if (value === null) {
    return 'null';
  }
  if (value === undefined) {
    return 'undefined';
  }

  const prototype = Object.getPrototypeOf(value);
  const objectPrototypeToJSON = prototype ? prototype.toJSON : undefined;

  let valueToJSON: unknown;
  let JSONStringifyResult: string;
  if (value && typeof value.toJSON === 'function') {
    valueToJSON = value.toJSON;
  }

  try {
    // Temporarily delete toJSON from Object.prototype to
    // avoid being affected by site-specific overrides.
    if (objectPrototypeToJSON) {
      delete prototype.toJSON;
    }
    if (valueToJSON) {
      value.toJSON = undefined;
    }
    JSONStringifyResult = JSONStringify(value);
  } finally {
    // Restore toJSON to Object.prototype if it was
    // originally present.
    if (objectPrototypeToJSON) {
      prototype.toJSON = objectPrototypeToJSON;
    }
    if (valueToJSON) {
      value.toJSON = valueToJSON;
    }
  }
  return JSONStringifyResult;
}
