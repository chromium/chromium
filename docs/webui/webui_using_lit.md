# Using Lit in Chromium WebUI Development

[TOC]

## Background

This documentation focuses on Chromium WebUI's Lit customizations and build
infrastructure (`CrLitElement`, file layout, `accessor`, and i18n markers).
For general Lit coding standards, lifecycle/template patterns, styles, and
testing guidance, see the [WebUI Lit Style Guide](webui_lit_style_guide.md).
For migrating remaining Polymer elements to Lit, see
[Polymer to Lit Migrations](polymer_to_lit_migration.md).

It assumes familiarity with the following:

*   Web Components: The basic foundation on which Lit is built. See
    [Introduction to Web Components from MDN](https://developer.mozilla.org/en-US/docs/Web/API/Web_components) and the related
    [MDN guide for custom elements](https://developer.mozilla.org/en-US/docs/Web/API/Web_components/Using_custom_elements).
*   Lit framework: see [official docs](https://lit.dev/docs/), and especially
    the [Reactive properties, Lifecycle](https://lit.dev/docs/components/lifecycle/)
    and [Expressions](https://lit.dev/docs/templates/expressions/) sections.

***promo
For developers unfamiliar with these, the external sources linked above are
recommended before continuing with this documentation.
***

## Chromium WebUI Infrastructure: CrLitElement base class
<code>[CrLitElement](https://source.chromium.org/chromium/chromium/src/+/main:third_party/lit/v3_0/cr_lit_element.ts;l=1?q=cr_lit_element&sq=&ss=chromium%2Fchromium%2Fsrc)</code> is provided as a base class for Chromium WebUI development. It contains code to

1. Reduce the amount of boilerplate code necessary for individual elements.
2. Provide Chromium WebUI conveniences (`this.$`, `this.fire()`, `notify: true`,
   and camelCase-to-kebab-case attribute mapping).

***promo
Lit custom elements in Chromium should inherit from the `CrLitElement` class.
***

Specific features of `CrLitElement` include:

1. Forces initial rendering to be synchronous when
    1. The element’s `connectedCallback` runs
    2. The element is focused before the `connectedCallback` has run
    3. Child elements are accessed with `this.$` before the `connectedCallback`
       has run

    This means that there is no need to call `await element.updateComplete`
    before accessing the element’s DOM immediately after attaching it.
    For more detail on this, see the inline documentation in `CrLitElement`.
2. “$” proxy to allow accessing static child elements by ID with `this.$.id`.
3. Implementation of `notify: true` for properties. Setting this causes
   `CrLitElement` to fire `foo-changed` events in the `updated()` lifecycle
   callback whenever a property `foo` with `notify: true` changes.
4. Changes Lit’s default property/attribute mapping so property `fooBar` maps
   to attribute `foo-bar`, rather than the Lit default of `foobar`.

## Handling `-changed` events with `CrLitElement`
As noted above, `CrLitElement` forces an initial synchronous render in
`connectedCallback()`. This means child elements may initialize properties
with `notify: true` and then fire `-changed` events for these properties in
`updated()` as soon as they are connected, which may occur before the parent
element has finished its first update.

One consequence of this is that `-changed` event handlers cannot assume that
the element has completed its first update when the `-changed` event is
received, and should not make any changes to the element's DOM until after
waiting for the element's `updateComplete` promise. This means such handlers
must either (1) be async and `await this.updateComplete;` before running any
code that updates the element's DOM, or (2) only update properties on the
parent in response to the child's property change, and perform resulting UI
updates in the `updated()` lifecycle method instead.

Note that if the parent property being updated is protected or private, a cast
will be necessary to check for changes to the property in `changedProperties`.
This is also demonstrated in the example below.

Suppose the Lit child has a property with `notify: true` as follows:
```ts
static override get properties() {
  return {
    foo: {
      type: Boolean,
      notify: true,
    },
 };
}
```

This property is also bound to a parent element that listens for the
`-changed` event as follows:
```html
<foo-child ?foo="${this.foo}" @foo-changed="${this.onFooChanged}">
</foo-child>
<demo-child id="demo"></demo-child>
```

The parent TypeScript code could look like this:
```ts
static override get properties() {
  return {
    foo: {type: Boolean},
 };
}

protected accessor foo: boolean = true;

protected onFooChanged(e: CustomEvent<{value: boolean}>) {
  // Updates the parent's property that is bound to the child.
  this.foo = e.detail.value;
}

override updated(changedProperties: PropertyValues<this>) {
  super.updated(changedProperties);

  // Cast necessary to check for changes to protected/private properties.
  const changedPrivateProperties =
      changedProperties as Map<PropertyKey, unknown>;

  // Updates the DOM when |foo| changes.
  if (changedPrivateProperties.has('foo')) {
    if (this.foo) {
      this.$.demo.show();
    } else {
      this.$.demo.hide();
    }
  }
}
```

## Anatomy of a Lit-based element
In Chromium WebUI, Lit based custom elements are defined using 3 files:
1. A `*.ts` file defining the element, which imports the template from the
   `*.html.js` file and the style from the `*.css.js` file.
2. A `*.css` file containing the element’s styling. This file is run through
   `css_to_wrapper` at build time to create a `*.css.js` file that the
   element’s `*.ts` file can import the styles from.
3. A `*.html.ts` file containing the element’s HTML template, checked directly
   into the repository.

Example `.ts` file:
```ts
// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
import '//resources/cr_elements/cr_input/cr_input.js';

import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import {getCss} from './my_example.css.js';
import {getHtml} from './my_example.html.js';

export interface MyExampleElement {
  $: {
    input: HTMLElement,
  };
}

export class MyExampleElement extends CrLitElement {
  static get is() {
    return 'my-example';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      disabled: {
        type: Boolean,
        reflect: true,
      },
      myValue: {type: String},
    };
  }

  accessor disabled: boolean = false;
  accessor myValue: string = 'hello world';

  // Referenced from the template, so must be protected (not private).
  protected onInputValueChanged(e: CustomEvent<string>) {
    this.myValue = e.detail.value;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'my-example': MyExampleElement;
  }
}

customElements.define(MyExampleElement.is, MyExampleElement);
```

Example CSS file:
```css
/* Copyright 2024 The Chromium Authors
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file. */

/* #css_wrapper_metadata_start
 * #type=style-lit
 * #import=//resources/cr_elements/cr_shared_vars.css.js
 * #scheme=relative
 * #css_wrapper_metadata_end */

#input {
  background-color: blue;
  --cr-input-error-display: none;
}

:host([disabled]) #input {
   background-color: gray;
}
```

***note
CSS files holding Lit element styles should begin with metadata comments,
between 2 lines marked with `#css_wrapper_metadata_start` and
`#css_wrapper_metadata_end`. These comments tell `css_to_wrapper()` how to
generate the wrapper `.css.ts` file.
*   `style-lit` indicates this is a Lit style file
*   imports are specified with `#import=//import/path/for/file`
*   includes (not used in this particular example) are specified with
    `#include="style-name-1 style-name-2"`
*   `scheme=relative` indicates imports should be scheme-relative
    (i.e. use “`//resources`”)
***

Example `.html.ts` file:
```ts
// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';
import type {MyExampleElement} from './my_example.js';

export function getHtml(this: MyExampleElement) {
 return html`
   <div>Input something</div>
   <cr-input id="input" .value="${this.myValue}"
       ?disabled="${this.disabled}"
       @value-changed="${this.onInputValueChanged}">
   </cr-input>`;
}
```

`BUILD.gn` file configuration:
```python
build_webui("build") {
  …
  # Use ts_files since the .html.ts file is checked in.
  ts_files = [
     "my_example.html.ts",
     "my_example.ts",
  ]
  # Non-shared CSS code resides in dedicated CSS files passed to css_to_wrapper.
  css_files = [
    "my_example.css",
  ]
  # Other TS Compiler related arguments…
  ts_deps = [
    "//ui/webui/resources/cr_elements:build_ts",
    "//third_party/lit/v3_0:build_ts",
  ]
}
```
***note
Both `.ts` and `.html.ts` files are passed as `ts_files`. This indicates to
`build_webui()` that they do not have a corresponding `.html` file that needs to
be passed to `html_to_wrapper()` (since `.html.ts` files are checked in
directly).
***

## Use of the `accessor` keyword
Lit reactive properties should be declared as class members using the `accessor`
keyword. Because `accessor` is not natively supported by Chromium yet, the TS
compiler polyfills it when `target: 'ES2024'` is set by generating a getter,
setter, and JS private property for every reactive property. `target: 'ES2024'`
is set by default for all WebUIs using `build_webui()` that depend on Lit.

Without `accessor` (or `declare`, which requires manually initializing every
property in `constructor()`), the TS compiler defines instance properties for
each reactive property. This breaks Lit's reactive properties by shadowing the
getters and setters defined by Lit on the class prototype at runtime, preventing
Lit from detecting any changes to the reactive properties. This happens because
of JavaScript's
[public class fields feature](https://developer.mozilla.org/en-US/docs/Web/JavaScript/Reference/Classes/Public_class_fields).
The `useDefineForClassFields: false` flag is deprecated and should not be used
for compiling any new targets.

## i18n replacements in checked-in `.html.ts` files
Because `.html.ts` files are checked in directly instead of autogenerated via
`html_to_wrapper()`, C++ side `$i18n{}` replacements require markers at the start
and end of the HTML template string in the `.html.ts` file. e.g.:

```ts
export function getHtml(this: MyExampleElement) {
 return html`<!--_html_template_start_-->
   <div>$i18n{inputLabel}</div>
   <cr-input id="input" .value="${this.myValue}"
       ?disabled="${this.disabled}"
       @value-changed="${this.onInputValueChanged}">
   </cr-input>
<!--_html_template_end_-->`;
}
```
