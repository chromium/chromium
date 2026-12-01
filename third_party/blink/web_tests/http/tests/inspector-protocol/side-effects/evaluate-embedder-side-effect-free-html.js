(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp, session} = await testRunner.startBlank(
      'Tests that evaluating V8-embedder callbacks allows side-effect-free ' +
      'HTML, custom element, and collection methods.');

  await session.evaluate(`
    var otherDiv = document.createElement('div');
    otherDiv.setAttribute('name', 'div-name');
    document.body.appendChild(otherDiv);

    var form = document.createElement('form');
    form.innerHTML =
        '<input name="field"><select><option id="opt">a</option></select>';
    document.body.appendChild(form);
    var selectEl = form.querySelector('select');

    customElements.define('x-test', class extends HTMLElement {});
    var htmlCollection = document.getElementsByTagName('div');
  `);

  // CustomElementRegistry.
  await checkHasNoSideEffect(`customElements.get('x-test')`);
  await checkHasNoSideEffect(
      `customElements.getName(customElements.get('x-test'))`);

  // HTMLCollection / HTMLFormControlsCollection / HTMLSelectElement.
  await checkHasNoSideEffect(`htmlCollection.namedItem('div-name')`);
  await checkHasNoSideEffect(`form.elements.namedItem('field')`);
  await checkHasNoSideEffect('selectEl.item(0)');
  await checkHasNoSideEffect(`selectEl.namedItem('opt')`);
  await checkHasSideEffect('selectEl.checkValidity()');

  testRunner.completeTest();

  async function checkHasSideEffect(expression) {
    return checkExpression(expression, true);
  }

  async function checkHasNoSideEffect(expression) {
    return checkExpression(expression, false);
  }

  // V8 appends a stack trace to exception.description, so match the prefix.
  // Any non-side-effect EvalError exception fails the test explicitly.
  async function checkExpression(expression, expectSideEffect) {
    const {result: {exceptionDetails}} =
        await dp.Runtime.evaluate({expression, throwOnSideEffect: true});
    let hasSideEffect = false;
    if (exceptionDetails) {
      const description =
          exceptionDetails.exception?.description ?? exceptionDetails.text;
      if (!description.startsWith(
              'EvalError: Possible side-effect in debug-evaluate')) {
        testRunner.log(`FAIL: Unexpected exception for \`${expression}\`: ` +
            description);
        return;
      }
      hasSideEffect = true;
    }
    const failed = hasSideEffect !== expectSideEffect;
    testRunner.log(`${failed ? 'FAIL: ' : ''}Expression \`${expression}\`\n` +
        `has side effect: ${hasSideEffect}, expected: ${expectSideEffect}`);
  }
});
