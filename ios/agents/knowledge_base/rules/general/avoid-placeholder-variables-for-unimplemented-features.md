---
name: ios/avoid-placeholder-variables-for-unimplemented-features
description: Omit placeholder code for unimplemented features, such as hardcoded guard variables, empty TODO-only branches, and objects built from dummy values
rubric: readability
severity: should_fix
citations:
  - path: ios/best_practices.md
    heading: Ordering Stacked CLs
    quote: '**Never submit dead code.** When splitting a feature across a chain of CLs, start from the integration point in existing code and build inward.'
  - path: docs/cl_tips.md
    heading: Encapsulate complexity, but don’t over-abstract
    quote: However, do not over-design abstractions for an unknown future. Allowing for extensibility when it’s not necessary, creating abstractions where something concrete would suffice, or reaching for a design pattern when something simpler would work equally well adds unnecessary complexity to the codebase. The codebase is inherently mutable and additional abstractions can be added _if and when_ they are needed.
---

**Rule.** Omit placeholder code for unimplemented features, such as hardcoded
guard variables (a `BOOL showBadge = NO;` that nothing reassigns), empty
`TODO`-only branches, and objects built from dummy values. Add the code in the
CL that implements the feature, and until then mark its place with at most a
`TODO(crbug.com/<id>)` comment. Implemented code behind a `base::Feature` and a
new coordinator wired into its parent as the first CL of a stack are not
placeholder code.

**Why.** Each CL should land live behavior that reviewers can evaluate and tests
can cover. Code that lands with its feature is reviewed with the real condition
and values in place, and the UI never shows a dummy value in the meantime.
Stacked CLs keep every CL live by starting from the integration point and
building inward. See `ios/best_practices.md#ordering-stacked-cls`.

## Examples

Bad:

```cpp
// Variant 1: Hardcoded guard variable for an unimplemented feature.
- (void)updateHeaderForTitle:(NSString*)title {
  // Placeholder until badge eligibility is implemented.
  BOOL showBadge = NO;
  if (showBadge) {
    _headerView.badgeHidden = NO;
  }
  _headerView.title = title;
}

// Variant 2: Object built from a dummy value.
- (FooCardConfig*)buildCardConfigForTitle:(NSString*)title {
  FooCardConfig* config = [[FooCardConfig alloc] init];
  config.title = title;
  // Placeholder until the footer is implemented.
  config.footerItem = [[FooFooterItem alloc] initWithText:@""];
  return config;
}

// Variant 3: Empty branch containing only a TODO comment.
- (void)webState:(web::WebState*)webState
    didFinishNavigation:(web::NavigationContext*)navigationContext {
  if (webState->IsVisible()) {
    // TODO(crbug.com/123456): Record snapshot once the preview UI lands.
  }
  [self updateToolbarForWebState:webState];
}
```

Good:

```cpp
// Variant 1: Omit the guard variable and dead branch; leave a TODO.
- (void)updateHeaderForTitle:(NSString*)title {
  // TODO(crbug.com/123456): Show the badge once eligibility lands.
  _headerView.title = title;
}

// Variant 2: Omit the dummy object; leave a TODO.
- (FooCardConfig*)buildCardConfigForTitle:(NSString*)title {
  FooCardConfig* config = [[FooCardConfig alloc] init];
  config.title = title;
  // TODO(crbug.com/123456): Add the footer item once the footer UI lands.
  return config;
}

// Variant 3: Omit the empty branch and keep the TODO in the enclosing scope.
- (void)webState:(web::WebState*)webState
    didFinishNavigation:(web::NavigationContext*)navigationContext {
  // TODO(crbug.com/123456): Record snapshot once the preview UI lands.
  [self updateToolbarForWebState:webState];
}
```
