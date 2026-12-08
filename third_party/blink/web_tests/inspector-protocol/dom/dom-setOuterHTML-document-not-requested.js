(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp, session} = await testRunner.startHTML(
      '<!DOCTYPE html><div id="target">original</div>',
      'Tests that DOM.setOuterHTML with nodeId 0 fails gracefully when the DOM agent has no document.');

  testRunner.log('setOuterHTML before DOM.enable:');
  let response = await dp.DOM.setOuterHTML({nodeId: 0, outerHTML: 'x'});
  testRunner.log(response.error ? response.error.message : 'success');

  await dp.DOM.enable();
  await dp.DOM.disable();
  testRunner.log('setOuterHTML after DOM.disable:');
  response = await dp.DOM.setOuterHTML({nodeId: 0, outerHTML: 'x'});
  testRunner.log(response.error ? response.error.message : 'success');

  const text =
      await session.evaluate('document.getElementById("target").textContent');
  testRunner.log('Target text: ' + text);
  testRunner.completeTest();
});
