// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/ai_prototyping/ui/ai_prototyping_stream_transport_view_controller.h"

#import "ios/chrome/browser/ai_prototyping/ui/ai_prototyping_mutator.h"
#import "ios/chrome/browser/ai_prototyping/utils/ai_prototyping_constants.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"

@implementation AIPrototypingStreamTransportViewController {
  UIButton* _testTransportButton;
  UIButton* _copyButton;
  UITextView* _responseContainer;
}

// Synthesized from `AIPrototypingViewControllerProtocol`.
@synthesize mutator = _mutator;
@synthesize feature = _feature;

- (instancetype)initForFeature:(AIPrototypingFeature)feature {
  self = [super init];
  if (self) {
    _feature = feature;
  }
  return self;
}

- (void)viewDidLoad {
  [super viewDidLoad];

  self.sheetPresentationController.detents = @[
    [UISheetPresentationControllerDetent mediumDetent],
    [UISheetPresentationControllerDetent largeDetent],
  ];

  UIColor* primaryColor = [UIColor colorNamed:kTextPrimaryColor];

  UILabel* label = [[UILabel alloc] init];
  label.translatesAutoresizingMaskIntoConstraints = NO;
  label.font = [UIFont preferredFontForTextStyle:UIFontTextStyleTitle2];
  label.text = @"Stream Transport";

  _testTransportButton = [UIButton buttonWithType:UIButtonTypeSystem];
  _testTransportButton.backgroundColor = [UIColor colorNamed:kBlueColor];
  _testTransportButton.layer.cornerRadius = kCornerRadius;
  [_testTransportButton setTitle:@"Test Transport"
                        forState:UIControlStateNormal];
  [_testTransportButton setTitleColor:[UIColor colorNamed:kSolidButtonTextColor]
                             forState:UIControlStateNormal];
  [_testTransportButton addTarget:self
                           action:@selector(testTransportButtonPressed:)
                 forControlEvents:UIControlEventTouchUpInside];

  _copyButton = [UIButton buttonWithType:UIButtonTypeSystem];
  _copyButton.layer.cornerRadius = kCornerRadius;
  _copyButton.layer.borderColor = [primaryColor CGColor];
  _copyButton.layer.borderWidth = kBorderWidth;
  [_copyButton setTitle:@"Copy Result" forState:UIControlStateNormal];
  [_copyButton setTitleColor:primaryColor forState:UIControlStateNormal];
  [_copyButton addTarget:self
                  action:@selector(copyButtonPressed:)
        forControlEvents:UIControlEventTouchUpInside];

  UIStackView* buttonsContainer = [[UIStackView alloc]
      initWithArrangedSubviews:@[ _testTransportButton, _copyButton ]];
  buttonsContainer.translatesAutoresizingMaskIntoConstraints = NO;
  buttonsContainer.axis = UILayoutConstraintAxisHorizontal;
  buttonsContainer.spacing = kButtonStackViewSpacing;
  buttonsContainer.distribution = UIStackViewDistributionFillEqually;

  _responseContainer = [UITextView textViewUsingTextLayoutManager:NO];
  _responseContainer.translatesAutoresizingMaskIntoConstraints = NO;
  _responseContainer.editable = NO;
  _responseContainer.layer.cornerRadius = kCornerRadius;
  _responseContainer.layer.masksToBounds = YES;
  _responseContainer.layer.borderColor = [primaryColor CGColor];
  _responseContainer.layer.borderWidth = kBorderWidth;
  _responseContainer.textContainer.lineBreakMode = NSLineBreakByWordWrapping;
  _responseContainer.text = @"Tap 'Test Transport' to start a probe session.";

  UIStackView* stackView = [[UIStackView alloc] initWithArrangedSubviews:@[
    label, buttonsContainer, _responseContainer
  ]];
  stackView.translatesAutoresizingMaskIntoConstraints = NO;
  stackView.axis = UILayoutConstraintAxisVertical;
  stackView.spacing = kMainStackViewSpacing;
  [self.view addSubview:stackView];

  [NSLayoutConstraint activateConstraints:@[
    [stackView.topAnchor constraintEqualToAnchor:self.view.topAnchor
                                        constant:kMainStackTopInset],
    [stackView.leadingAnchor constraintEqualToAnchor:self.view.leadingAnchor
                                            constant:kHorizontalInset],
    [stackView.trailingAnchor constraintEqualToAnchor:self.view.trailingAnchor
                                             constant:-kHorizontalInset],
    [_responseContainer.heightAnchor
        constraintGreaterThanOrEqualToAnchor:self.view.heightAnchor
                                  multiplier:
                                      kResponseContainerHeightMultiplier],
  ]];
}

- (void)testTransportButtonPressed:(UIButton*)button {
  _testTransportButton.enabled = NO;
  _testTransportButton.backgroundColor =
      [UIColor colorNamed:kDisabledTintColor];
  _responseContainer.text = @"Testing stream transport...";
  [self.mutator testStreamTransportConnection];
}

- (void)copyButtonPressed:(UIButton*)button {
  [UIPasteboard generalPasteboard].string = _responseContainer.text;
}

#pragma mark - AIPrototypingViewControllerProtocol

- (void)updateResponseField:(NSString*)response {
  _responseContainer.text = response;
}

- (void)enableSubmitButtons {
  _testTransportButton.enabled = YES;
  _testTransportButton.backgroundColor = [UIColor colorNamed:kBlueColor];
}

@end
