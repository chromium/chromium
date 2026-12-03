// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/model/gemini_actuation_data_types.h"

#import "components/optimization_guide/proto/features/actions_data.pb.h"

@implementation GeminiYieldAction

- (instancetype)initWithReason:(GeminiYieldReason)reason {
  self = [super init];
  if (self) {
    _reason = reason;
  }
  return self;
}

@end

@implementation GeminiCreateTaskRequest

- (instancetype)initWithTitle:(NSString*)title
               conversationID:(NSString*)conversationID {
  self = [super init];
  if (self) {
    _title = [title copy];
    _conversationID = conversationID.length > 0 ? [conversationID copy] : nil;
  }
  return self;
}

@end

@implementation GeminiCreateTaskResponse

- (instancetype)initWithSuccess:(BOOL)success {
  self = [super init];
  if (self) {
    _success = success;
  }
  return self;
}

@end

@implementation GeminiActuationRequest

- (instancetype)initWithActionProtos:(NSArray<NSData*>*)actionProtos
                          taskUpdate:(NSString*)taskUpdate
                         yieldAction:(GeminiYieldAction*)yieldAction
                      conversationID:(NSString*)conversationID {
  self = [super init];
  if (self) {
    _actionProtos = [actionProtos copy];
    _taskUpdate = [taskUpdate copy];
    _yieldAction = yieldAction;
    _conversationID = conversationID.length > 0 ? [conversationID copy] : nil;
  }
  return self;
}

// TODO(crbug.com/567036810): Remove.
- (instancetype)initWithActionProtos:(NSArray<NSData*>*)actionProtos
                          taskUpdate:(NSString*)taskUpdate
                         yieldAction:(GeminiYieldAction*)yieldAction {
  return [self initWithActionProtos:actionProtos
                         taskUpdate:taskUpdate
                        yieldAction:yieldAction
                     conversationID:nil];
}

@end

@implementation GeminiActuationResponse

- (instancetype)initWithResultCode:(actor::mojom::ActionResultCode)resultCode
                      userResponse:(NSString*)userResponse
           serializedActionsResult:(NSData*)serializedActionsResult {
  self = [super init];
  if (self) {
    _resultCode = resultCode;
    _userResponse = [userResponse copy];
    _serializedActionsResult = [serializedActionsResult copy];
  }
  return self;
}

- (instancetype)initWithResultCode:(actor::mojom::ActionResultCode)resultCode
                      errorMessage:(const std::string&)errorMessage {
  optimization_guide::proto::ActionsResult actionsResult;
  actionsResult.set_action_result(static_cast<int32_t>(resultCode));
  actionsResult.set_error_message(errorMessage);
  NSData* failureData = SerializeProtoToNSData(actionsResult);
  return [self initWithResultCode:resultCode
                     userResponse:nil
          serializedActionsResult:failureData];
}

@end
