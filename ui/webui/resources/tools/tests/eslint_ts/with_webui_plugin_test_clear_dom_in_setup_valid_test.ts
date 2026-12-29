// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

declare const suite: ((name: string, fn: () => void) => void)&{
  skip(name: string, fn: () => void): void,
};
declare function setup(fn: () => void): void;
declare function suiteSetup(fn: () => void): void;
declare function test(name: string, fn: () => void): void;

function getTrustedHtml(s: string): TrustedHTML {
  return s as unknown as TrustedHTML;
}

// Valid: clears DOM with document.body.replaceChildren() in setup(), and
// nested suite inherits parent setup().
suite('ValidReplaceChildren', () => {
  setup(() => {
    document.body.replaceChildren();
  });

  test('case', () => {
    document.body.appendChild(document.createElement('div'));
  });

  suite('NestedInheritsSetup', () => {
    test('nested case', () => {
      document.body.appendChild(document.createElement('span'));
    });
  });
});

// Valid: clearing DOM in both suiteSetup() and setup() is allowed.
suite('ValidSuiteSetupAndSetup', () => {
  suiteSetup(() => {
    document.body.replaceChildren();
  });

  setup(() => {
    document.body.replaceChildren();
  });

  test('case', () => {
    document.body.appendChild(document.createElement('div'));
  });
});

// Valid: setup() replaces document.body children with new element(s).
suite('ValidReplaceChildrenWithArgs', () => {
  setup(() => {
    document.body.replaceChildren(document.createElement('div'));
  });

  test('case', () => {});
});

// Valid: setup() replaces document.body.innerHTML with non-empty markup.
suite('ValidInnerHtmlMarkupInSetup', () => {
  setup(() => {
    document.body.innerHTML = getTrustedHtml('<div></div>');
  });

  test('case', () => {});
});

// Valid: outer suite has no direct test() calls and its nested suites each
// clear the DOM in their own setup().
suite('OuterParameterizedSuites', () => {
  ['a', 'b'].forEach(mode => {
    suite(`Inner_${mode}`, () => {
      setup(() => {
        document.body.replaceChildren();
      });

      test('case', () => {
        document.body.appendChild(document.createElement('div'));
      });
    });
  });
});

// Valid: outer grouping suite whose nested suite uses a conditional callee
// like `(cond ? suite.skip : suite)(...)`.
suite('OuterWithConditionalNestedSuite', () => {
  const skip = false;
  (skip ? suite.skip : suite)('InnerConditionalSuite', () => {
    setup(() => {
      document.body.replaceChildren();
    });

    test('case', () => {
      document.body.appendChild(document.createElement('div'));
    });
  });
});
