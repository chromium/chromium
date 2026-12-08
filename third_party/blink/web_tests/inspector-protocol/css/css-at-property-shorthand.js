(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {page, dp} = await testRunner.startBlank(
      'Test custom property name ranges and invalid initial values in @property statements');
  await dp.DOM.enable();
  await dp.CSS.enable();
  await dp.Audits.enable();

  const issueReasons = [];
  dp.Audits.onIssueAdded(({params: {issue}}) => {
    if (issue.code === 'PropertyRuleIssue') {
      issueReasons.push(
          issue.details.propertyRuleIssueDetails.propertyRuleIssueReason);
    }
  });
  await page.loadHTML(`<style>@property --before <number>: 1;
@property --invalid <length>: red;
@property --size <length>: 10px;</style><div></div>`);

  const {result: {root}} = await dp.DOM.getDocument();
  const {result: {nodeId}} =
      await dp.DOM.querySelector({nodeId: root.nodeId, selector: 'div'});
  const {result: {cssPropertyRules}} =
      await dp.CSS.getMatchedStylesForNode({nodeId});
  testRunner.log(`PropertyRuleIssue reasons: ${issueReasons.join(', ')}`);
  const propertyNames = cssPropertyRules.map(rule => rule.propertyName.text);
  testRunner.log(`CSSPropertyRule names: ${propertyNames.sort().join(', ')}`);

  const {styleSheetId, propertyName: {range: propertyNameRange}} =
      cssPropertyRules.find(rule => rule.propertyName.text === '--size');
  await dp.CSS.setPropertyRulePropertyName(
      {styleSheetId, range: propertyNameRange, propertyName: '--renamed'});
  const {result: {text: styleSheetText}} =
      await dp.CSS.getStyleSheetText({styleSheetId});
  testRunner.log(styleSheetText);
  testRunner.completeTest();
});
