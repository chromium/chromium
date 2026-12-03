// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_ACTUATION_DATA_TYPES_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_ACTUATION_DATA_TYPES_H_

#import <Foundation/Foundation.h>

#import <string>

#import "components/actor/public/mojom/actor_types.mojom.h"

// Serializes a Protobuf message to `NSData`.
template <typename ProtoMessage>
NSData* SerializeProtoToNSData(const ProtoMessage& message) {
  std::string serialized;
  message.SerializeToString(&serialized);
  return [NSData dataWithBytes:serialized.data() length:serialized.size()];
}

// Reasons why Gemini yields control back to the user.
enum class GeminiYieldReason {
  // Unknown or unrecognized reason.
  kUnknownReason = 0,
  // Waiting for user confirmation.
  kConfirmation = 1,
  // Waiting for user clarification.
  kClarification = 2,
  // Waiting for user takeover.
  kUserTakeover = 3,
  // Task is complete.
  kTaskComplete = 4,
  // User provided irrelevant input.
  kIrrelevantUserInput = 5,
};

// Encapsulates a yield instruction, directing Chrome to yield control to the
// user.
@interface GeminiYieldAction : NSObject

// The reason why Gemini is yielding to the user.
@property(nonatomic, readonly, assign) GeminiYieldReason reason;

// Optional prompt or explanatory message to display to the user.
@property(nonatomic, copy) NSString* messageToUser;

// Optional suggested responses to display to the user during an intervention.
@property(nonatomic, copy) NSArray<NSString*>* suggestedResponses;

// Initializes with the yield reason.
- (instancetype)initWithReason:(GeminiYieldReason)reason
    NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

@end

// Represents a request to create a browser actuation task in Chrome.
@interface GeminiCreateTaskRequest : NSObject

// Title of the task to create.
@property(nonatomic, readonly, copy) NSString* title;

// Conversation ID associated with the task. Empty strings normalize to nil.
@property(nonatomic, readonly, copy) NSString* conversationID;

// Initializes a task creation request with `title` and `conversationID`,
// which `GeminiActuationHandler` requires to create a task.
- (instancetype)initWithTitle:(NSString*)title
               conversationID:(NSString*)conversationID
    NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

@end

// Encapsulates the response to a `GeminiCreateTaskRequest`. Fields added after
// the initial set must be `readwrite` properties with a nil/NO default.
@interface GeminiCreateTaskResponse : NSObject

// Whether task creation succeeded.
@property(nonatomic, readonly, assign) BOOL success;

// Initializes a task creation response with `success`.
- (instancetype)initWithSuccess:(BOOL)success NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

@end

// Represents an incoming actuation request dispatched from Gemini, containing
// either actions to execute or a yield instruction.
@interface GeminiActuationRequest : NSObject

// Serialized action protobufs to execute on the task's controlled WebStates,
// or nil if this request is a yield instruction.
@property(nonatomic, readonly, copy) NSArray<NSData*>* actionProtos;

// Optional progress status message for the action execution.
@property(nonatomic, readonly, copy) NSString* taskUpdate;

// Yield instruction, or nil if this request is for executing actions.
@property(nonatomic, readonly, strong) GeminiYieldAction* yieldAction;

// Optional origins pre-approved by the server for main-frame navigation during
// this turn (`SecurityMetadata.added_writable_mainframe_origins`), or nil if
// none.
@property(nonatomic, copy) NSArray<NSString*>* addedWritableMainframeOrigins;

// Conversation ID associated with the request. Empty strings normalize to nil.
@property(nonatomic, readonly, copy) NSString* conversationID;

// Initializes an actuation request with action protos, task update, yield
// action, and `conversationID`, which `GeminiActuationHandler` requires to
// route the request.
// `actionProtos` and `yieldAction` are mutually exclusive; this is
// enforced in `GeminiActuationHandler`.
- (instancetype)initWithActionProtos:(NSArray<NSData*>*)actionProtos
                          taskUpdate:(NSString*)taskUpdate
                         yieldAction:(GeminiYieldAction*)yieldAction
                      conversationID:(NSString*)conversationID
    NS_DESIGNATED_INITIALIZER;

// Deprecated: Use
// `-initWithActionProtos:taskUpdate:yieldAction:conversationID:` instead.
// TODO(crbug.com/567036810): Remove.
- (instancetype)initWithActionProtos:(NSArray<NSData*>*)actionProtos
                          taskUpdate:(NSString*)taskUpdate
                         yieldAction:(GeminiYieldAction*)yieldAction;

- (instancetype)init NS_UNAVAILABLE;

@end

// Encapsulates the response to a `GeminiActuationRequest`.
@interface GeminiActuationResponse : NSObject

// Serialized `ActionsResult` protobuf returned by Chrome's Actor Service.
@property(nonatomic, readonly, copy) NSData* serializedActionsResult;

// Execution status code.
@property(nonatomic, readonly, assign)
    actor::mojom::ActionResultCode resultCode;

// Optional user response text (e.g. confirmation or clarification).
@property(nonatomic, readonly, copy) NSString* userResponse;

// Initializes an actuation response with result code, optional user response,
// and optional serialized actions result.
- (instancetype)initWithResultCode:(actor::mojom::ActionResultCode)resultCode
                      userResponse:(NSString*)userResponse
           serializedActionsResult:(NSData*)serializedActionsResult
    NS_DESIGNATED_INITIALIZER;

// Initializes an actuation response representing a failure with the given
// `resultCode` and `errorMessage`.
- (instancetype)initWithResultCode:(actor::mojom::ActionResultCode)resultCode
                      errorMessage:(const std::string&)errorMessage;

- (instancetype)init NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_ACTUATION_DATA_TYPES_H_
