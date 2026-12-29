// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

declare const suite: ((name: string, fn: () => void) => void)&{
  skip(name: string, fn: () => void): void,
};
declare function setup(fn: () => void): void;
declare function suiteSetup(fn: () => void): void;
declare function test(name: string, fn: () => void): void;

function initDom() {
  document.body.replaceChildren();
  document.body.appendChild(document.createElement('div'));
}

// Violation: assigning trustedTypes.emptyHTML in setup().
suite('EmptyHtmlViolation', () => {
  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    document.body.appendChild(document.createElement('div'));
  });

  test('case', () => {
    // Violation: assigning trustedTypes.emptyHTML inside test().
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
  });
});

// Violation: clearing DOM only in suiteSetup() without a setup() hook.
suite('SuiteSetupOnlyViolation', () => {
  suiteSetup(() => {
    document.body.replaceChildren();
  });

  test('case', () => {
    document.body.appendChild(document.createElement('div'));
  });
});

// Violation: setup() exists but does not clear document.body.
suite('SetupWithoutClearViolation', () => {
  setup(() => {
    document.body.appendChild(document.createElement('div'));
  });

  test('case', () => {});
});

// Violation: setup() delegates DOM clearing to a helper instead of clearing
// directly in setup().
suite('HelperInSetupViolation', () => {
  setup(() => {
    initDom();
  });

  test('case', () => {
    document.body.appendChild(document.createElement('div'));
  });
});

// Violation: no setup() hook in a DOM-interacting suite.
suite('NoSetupSuiteViolation', () => {
  test('case', () => {
    document.body.appendChild(document.createElement('div'));
  });
});

// Violation: no setup() hook even in a suite that does not touch the DOM.
suite('NonDomSuiteWithoutSetupViolation', () => {
  test('pure logic', () => {
    const x = 1 + 1;
    void x;
  });
});

// Violation: parameterized top-level suite in for-of loop missing setup().
for (const mode of ['x', 'y']) {
  suite(`ParameterizedViolation_${mode}`, () => {
    test('case', () => {
      document.body.appendChild(document.createElement('div'));
    });
  });
}

// Violation: outer grouping suite with no direct tests, containing a nested
// suite that is missing setup().
suite('OuterGroupingWithViolatingNestedSuite', () => {
  suite('NestedMissingSetupViolation', () => {
    test('case', () => {
      document.body.appendChild(document.createElement('div'));
    });
  });
});

// Violation: outer suite has both a direct test() and a nested suite() without
// clearing document.body in its own setup().
suite('OuterWithDirectTestAndNestedSuiteViolation', () => {
  test('direct case', () => {
    document.body.appendChild(document.createElement('div'));
  });

  suite('NestedWithOwnSetup', () => {
    setup(() => {
      document.body.replaceChildren();
    });

    test('nested case', () => {});
  });
});

// Violation: conditional suite callee `(cond ? suite.skip : suite)(...)`
// missing setup().
const shouldSkip = false;
(shouldSkip ? suite.skip : suite)('ConditionalSuiteViolation', () => {
  test('case', () => {
    document.body.appendChild(document.createElement('div'));
  });
});
