/**
 * @file MacIMEKitC.c
 *
 * The reliable-selection implementation is deliberately written in C so the
 * MacIMEKitC product can be linked by C callers without libc++ or Swift. The
 * transaction resolves its private dependencies lazily, identifies the
 * key-focus process, sends HIToolbox message 7 synchronously, verifies focus,
 * and finally compares TIS's reported source with the requested source.
 */

#include "MacIMEKitC.h"

#include <ApplicationServices/ApplicationServices.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stddef.h>
#include <string.h>
#include <time.h>

enum { kMacIMEInputSourceSelectedMessage = 7 };

typedef CGError (*MacIMECPSGetKeyFocusProcessFunction)(
    ProcessSerialNumber *, Boolean *);
typedef CFMessagePortRef (*MacIMECreatePerProcessRemoteFunction)(
    CFAllocatorRef, CFStringRef, pid_t);
typedef Boolean (*MacIMECreateFlattenedInputSourceFunction)(
    TISInputSourceRef, CFTypeRef *);

typedef struct MacIMEPrivateAPI {
    MacIMECPSGetKeyFocusProcessFunction getKeyFocusProcess;
    MacIMECreatePerProcessRemoteFunction createPerProcessRemote;
    MacIMECreateFlattenedInputSourceFunction createFlattenedInputSource;
} MacIMEPrivateAPI;

typedef struct MacIMESendResult {
    OSStatus status;
    MacIMESelectionStage stage;
    SInt32 transportStatus;
    SInt32 tsmStatus;
} MacIMESendResult;

static MacIMEPrivateAPI gPrivateAPI;
static pthread_once_t gPrivateAPIOnce = PTHREAD_ONCE_INIT;

/*
 * Hidden, process-global injection seam used only by the deterministic C test
 * executable. It is intentionally absent from the public module header.
 */
typedef struct MacIMETestState {
    bool enabled;
    bool privateAPIAvailable;
    OSStatus activationStatus;
    SInt32 transportStatus;
    SInt32 tsmStatus;
    pid_t focusPIDs[32];
    uint32_t focusPIDCount;
    uint32_t focusPIDIndex;
    uint32_t activationCount;
} MacIMETestState;

static MacIMETestState gTestState;

__attribute__((visibility("hidden")))
void _MacIMEKitCTestConfigure(bool privateAPIAvailable,
                              OSStatus activationStatus,
                              SInt32 transportStatus,
                              SInt32 tsmStatus,
                              const pid_t *focusPIDs,
                              uint32_t focusPIDCount) {
    memset(&gTestState, 0, sizeof(gTestState));
    gTestState.enabled = true;
    gTestState.privateAPIAvailable = privateAPIAvailable;
    gTestState.activationStatus = activationStatus;
    gTestState.transportStatus = transportStatus;
    gTestState.tsmStatus = tsmStatus;
    gTestState.focusPIDCount = focusPIDCount < 32 ? focusPIDCount : 32;
    if (focusPIDs != NULL && gTestState.focusPIDCount > 0) {
        memcpy(gTestState.focusPIDs, focusPIDs,
               gTestState.focusPIDCount * sizeof(pid_t));
    }
}

__attribute__((visibility("hidden")))
uint32_t _MacIMEKitCTestActivationCount(void) {
    return gTestState.activationCount;
}

__attribute__((visibility("hidden")))
void _MacIMEKitCTestReset(void) {
    memset(&gTestState, 0, sizeof(gTestState));
}

static void MacIMELoadPrivateAPIOnce(void) {
    gPrivateAPI.getKeyFocusProcess =
        (MacIMECPSGetKeyFocusProcessFunction)dlsym(
            RTLD_DEFAULT, "CPSGetKeyFocusProcess");
    gPrivateAPI.createPerProcessRemote =
        (MacIMECreatePerProcessRemoteFunction)dlsym(
            RTLD_DEFAULT, "CFMessagePortCreatePerProcessRemote");
    gPrivateAPI.createFlattenedInputSource =
        (MacIMECreateFlattenedInputSourceFunction)dlsym(
            RTLD_DEFAULT, "_CreateFlattenedInputSource");
}

/** Returns the cached private function table after one-time symbol lookup. */
static const MacIMEPrivateAPI *MacIMEPrivateAPIPointer(void) {
    (void)pthread_once(&gPrivateAPIOnce, MacIMELoadPrivateAPIOnce);
    return &gPrivateAPI;
}

static bool MacIMEPrivateAPIIsComplete(const MacIMEPrivateAPI *api) {
    if (gTestState.enabled) {
        return gTestState.privateAPIAvailable;
    }
    return api != NULL && api->getKeyFocusProcess != NULL &&
           api->createPerProcessRemote != NULL &&
           api->createFlattenedInputSource != NULL;
}

static void MacIMESleepMilliseconds(uint32_t milliseconds) {
    struct timespec request = {
        .tv_sec = (time_t)(milliseconds / 1000U),
        .tv_nsec = (long)(milliseconds % 1000U) * 1000000L,
    };
    /* Only EINTR leaves a meaningful remaining interval to resume. */
    while (nanosleep(&request, &request) != 0 && errno == EINTR) {}
}

/** Creates a result with sentinel values for transport stages not yet reached. */
static MacIMESelectionResult MacIMEEmptyResult(void) {
    MacIMESelectionResult result;
    memset(&result, 0, sizeof(result));
    result.structSize = (uint32_t)sizeof(result);
    result.status = kMacIMEErrorInternal;
    result.stage = kMacIMESelectionStageNone;
    result.transportStatus = INT32_MIN;
    result.tsmStatus = INT32_MIN;
    return result;
}

MacIMESelectionOptions MacIMEDefaultSelectionOptions(void) {
    return (MacIMESelectionOptions){
        .structSize = (uint32_t)sizeof(MacIMESelectionOptions),
        .attempts = 6,
        .retryDelayMilliseconds = 50,
        .cycleDelayMilliseconds = 100,
        .sendTimeoutMilliseconds = 500,
        .replyTimeoutMilliseconds = 1500,
        .forceCycle = false,
    };
}

static bool MacIMEResolveOptions(const MacIMESelectionOptions *input,
                                 MacIMESelectionOptions *output) {
    *output = MacIMEDefaultSelectionOptions();
    if (input == NULL) {
        return true;
    }
    if (input->structSize < offsetof(MacIMESelectionOptions, forceCycle) +
                                sizeof(input->forceCycle)) {
        return false;
    }
    const size_t copySize = input->structSize < sizeof(*output)
                                ? input->structSize
                                : sizeof(*output);
    memcpy(output, input, copySize);
    output->structSize = (uint32_t)sizeof(*output);
    return output->attempts > 0;
}

/* Typed Carbon property helpers. All values remain owned by the source. */
static const void *MacIMESourceProperty(TISInputSourceRef source,
                                        CFStringRef key,
                                        CFTypeID expectedType) {
    if (source == NULL) {
        return NULL;
    }
    const void *value = TISGetInputSourceProperty(source, key);
    if (value == NULL || CFGetTypeID(value) != expectedType) {
        return NULL;
    }
    return value;
}

static CFStringRef MacIMESourceStringProperty(TISInputSourceRef source,
                                              CFStringRef key) {
    return (CFStringRef)MacIMESourceProperty(
        source, key, CFStringGetTypeID());
}

static bool MacIMESourceBooleanProperty(TISInputSourceRef source,
                                        CFStringRef key,
                                        bool fallback) {
    CFBooleanRef value = (CFBooleanRef)MacIMESourceProperty(
        source, key, CFBooleanGetTypeID());
    return value == NULL ? fallback : CFBooleanGetValue(value);
}

static bool MacIMESourcesHaveSameID(TISInputSourceRef left,
                                    TISInputSourceRef right) {
    CFStringRef leftID = MacIMESourceStringProperty(
        left, kTISPropertyInputSourceID);
    CFStringRef rightID = MacIMESourceStringProperty(
        right, kTISPropertyInputSourceID);
    return leftID != NULL && rightID != NULL && CFEqual(leftID, rightID);
}

static OSStatus MacIMEValidateInputSource(TISInputSourceRef source) {
    if (source == NULL ||
        CFGetTypeID(source) != TISInputSourceGetTypeID()) {
        return kMacIMEErrorInvalidInputSource;
    }
    CFStringRef category = MacIMESourceStringProperty(
        source, kTISPropertyInputSourceCategory);
    if (category == NULL ||
        !CFEqual(category, kTISCategoryKeyboardInputSource) ||
        !MacIMESourceBooleanProperty(
            source, kTISPropertyInputSourceIsSelectCapable, false)) {
        return kMacIMEErrorInvalidInputSource;
    }
    if (!MacIMESourceBooleanProperty(
            source, kTISPropertyInputSourceIsEnabled, false)) {
        return kMacIMEErrorInputSourceDisabled;
    }
    return noErr;
}

static TISInputSourceRef MacIMECopyDistinctCycleSource(
    TISInputSourceRef target) {
    if (gTestState.enabled) {
        /*
         * The injected transport never serializes or sends this reference.
         * Retaining the validated target provides a deterministic sentinel on
         * hosts that have no second enabled keyboard source.
         */
        CFRetain(target);
        return target;
    }
    TISInputSourceRef currentASCII =
        TISCopyCurrentASCIICapableKeyboardInputSource();
    if (currentASCII != NULL &&
        !MacIMESourcesHaveSameID(currentASCII, target) &&
        MacIMEValidateInputSource(currentASCII) == noErr) {
        return currentASCII;
    }
    if (currentASCII != NULL) {
        CFRelease(currentASCII);
    }

    CFArrayRef sources = TISCreateASCIICapableInputSourceList();
    if (sources == NULL) {
        return NULL;
    }
    TISInputSourceRef result = NULL;
    const CFIndex count = CFArrayGetCount(sources);
    for (CFIndex index = 0; index < count; ++index) {
        TISInputSourceRef candidate = (TISInputSourceRef)
            CFArrayGetValueAtIndex(sources, index);
        if (candidate != NULL &&
            !MacIMESourcesHaveSameID(candidate, target) &&
            MacIMEValidateInputSource(candidate) == noErr) {
            result = candidate;
            CFRetain(result);
            break;
        }
    }
    CFRelease(sources);
    return result;
}

/** Resolves the process that owns keyboard focus rather than merely the front app. */
static OSStatus MacIMECopyKeyFocusPID(const MacIMEPrivateAPI *api,
                                      pid_t *pid) {
    if (gTestState.enabled) {
        if (!gTestState.privateAPIAvailable ||
            gTestState.focusPIDCount == 0) {
            return kMacIMEErrorNoKeyFocusProcess;
        }
        uint32_t index = gTestState.focusPIDIndex;
        if (index + 1 < gTestState.focusPIDCount) {
            ++gTestState.focusPIDIndex;
        } else {
            index = gTestState.focusPIDCount - 1;
        }
        const pid_t value = gTestState.focusPIDs[index];
        if (value <= 0) {
            return kMacIMEErrorNoKeyFocusProcess;
        }
        *pid = value;
        return noErr;
    }
    ProcessSerialNumber process = {0, kNoProcess};
    Boolean ignored = false;
    if (api->getKeyFocusProcess(&process, &ignored) != kCGErrorSuccess) {
        return kMacIMEErrorNoKeyFocusProcess;
    }

    pid_t value = 0;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    const OSStatus status = GetProcessPID(&process, &value);
#pragma clang diagnostic pop
    if (status != noErr || value <= 0) {
        return kMacIMEErrorNoKeyFocusProcess;
    }
    *pid = value;
    return noErr;
}

static MacIMESendResult MacIMEParseActivationReply(CFDataRef data) {
    MacIMESendResult result = {
        .status = kMacIMEErrorInvalidReply,
        .stage = kMacIMESelectionStageDecodeReply,
        .transportStatus = kCFMessagePortSuccess,
        .tsmStatus = INT32_MIN,
    };
    if (data == NULL) {
        return result;
    }

    CFPropertyListRef propertyList = CFPropertyListCreateWithData(
        kCFAllocatorDefault, data, kCFPropertyListImmutable, NULL, NULL);
    if (propertyList == NULL) {
        return result;
    }
    if (CFGetTypeID(propertyList) == CFDictionaryGetTypeID()) {
        CFTypeRef value = CFDictionaryGetValue(
            (CFDictionaryRef)propertyList,
            CFSTR("tsmInputModeReplyToServerErrorKey"));
        if (value != NULL && CFGetTypeID(value) == CFNumberGetTypeID()) {
            SInt32 status = INT32_MIN;
            if (CFNumberGetValue((CFNumberRef)value,
                                 kCFNumberSInt32Type, &status)) {
                result.tsmStatus = status;
                result.stage = kMacIMESelectionStageTSMActivation;
                result.status = status == noErr
                                    ? noErr
                                    : kMacIMEErrorTSMRejected;
            }
        }
    }
    CFRelease(propertyList);
    return result;
}

/**
 * Encodes and sends the private TSM request to one already-resolved process.
 * Focus stability and retry policy are handled by the caller.
 */
static MacIMESendResult MacIMESendActivationMessage(
    const MacIMEPrivateAPI *api,
    TISInputSourceRef source,
    pid_t pid,
    const MacIMESelectionOptions *options) {
    if (gTestState.enabled) {
        ++gTestState.activationCount;
        MacIMESelectionStage stage = kMacIMESelectionStageTSMActivation;
        if (gTestState.activationStatus == kMacIMEErrorNoTSMPort) {
            stage = kMacIMESelectionStageConnectTSMPort;
        } else if (gTestState.activationStatus == kMacIMEErrorTransport) {
            stage = kMacIMESelectionStageSendRequest;
        } else if (gTestState.activationStatus == kMacIMEErrorInvalidReply) {
            stage = kMacIMESelectionStageDecodeReply;
        }
        return (MacIMESendResult){
            .status = gTestState.activationStatus,
            .stage = stage,
            .transportStatus = gTestState.transportStatus,
            .tsmStatus = gTestState.tsmStatus,
        };
    }
    MacIMESendResult result = {
        .status = kMacIMEErrorInternal,
        .stage = kMacIMESelectionStageFlattenSource,
        .transportStatus = INT32_MIN,
        .tsmStatus = INT32_MIN,
    };
    CFTypeRef flattened = NULL;
    CFMutableDictionaryRef request = NULL;
    CFDataRef requestData = NULL;
    CFMessagePortRef port = NULL;
    CFDataRef reply = NULL;

    if (!api->createFlattenedInputSource(source, &flattened) ||
        flattened == NULL) {
        result.status = kMacIMEErrorSerialization;
        goto cleanup;
    }

    result.stage = kMacIMESelectionStageSerializeRequest;
    request = CFDictionaryCreateMutable(
        kCFAllocatorDefault, 1, &kCFTypeDictionaryKeyCallBacks,
        &kCFTypeDictionaryValueCallBacks);
    if (request == NULL) {
        result.status = kMacIMEErrorSerialization;
        goto cleanup;
    }
    CFDictionaryAddValue(request,
                         CFSTR("tsmInputSourceSelectedInpSrcKey"),
                         flattened);
    requestData = CFPropertyListCreateData(
        kCFAllocatorDefault, request, kCFPropertyListXMLFormat_v1_0,
        0, NULL);
    if (requestData == NULL) {
        result.status = kMacIMEErrorSerialization;
        goto cleanup;
    }

    result.stage = kMacIMESelectionStageConnectTSMPort;
    port = api->createPerProcessRemote(
        kCFAllocatorDefault, CFSTR("com.apple.tsm.portname"), pid);
    if (port == NULL) {
        result.status = kMacIMEErrorNoTSMPort;
        goto cleanup;
    }

    result.stage = kMacIMESelectionStageSendRequest;
    result.transportStatus = CFMessagePortSendRequest(
        port, kMacIMEInputSourceSelectedMessage, requestData,
        options->sendTimeoutMilliseconds / 1000.0,
        options->replyTimeoutMilliseconds / 1000.0,
        kCFRunLoopDefaultMode, &reply);
    if (result.transportStatus != kCFMessagePortSuccess) {
        result.status = kMacIMEErrorTransport;
        goto cleanup;
    }

    result = MacIMEParseActivationReply(reply);

cleanup:
    if (reply != NULL) CFRelease(reply);
    if (port != NULL) CFRelease(port);
    if (requestData != NULL) CFRelease(requestData);
    if (request != NULL) CFRelease(request);
    if (flattened != NULL) CFRelease(flattened);
    return result;
}

/** Retries a single activation leg until both the TSM reply and focus agree. */
static MacIMESelectionResult MacIMEActivateInKeyFocusProcess(
    TISInputSourceRef source,
    const MacIMESelectionOptions *options,
    MacIMESelectionStage transactionStage) {
    MacIMESelectionResult result = MacIMEEmptyResult();
    const MacIMEPrivateAPI *api = MacIMEPrivateAPIPointer();
    result.stage = kMacIMESelectionStageResolvePrivateAPI;
    if (!MacIMEPrivateAPIIsComplete(api)) {
        result.status = kMacIMEErrorPrivateAPIUnavailable;
        return result;
    }

    for (uint32_t attempt = 1; attempt <= options->attempts; ++attempt) {
        pid_t pidBefore = 0;
        result.attemptsUsed = attempt;
        result.stage = kMacIMESelectionStageResolveFocus;
        result.status = MacIMECopyKeyFocusPID(api, &pidBefore);
        if (result.status != noErr) {
            if (attempt != options->attempts) {
                MacIMESleepMilliseconds(options->retryDelayMilliseconds);
                continue;
            }
            return result;
        }
        result.focusPIDBefore = pidBefore;

        MacIMESendResult send = MacIMESendActivationMessage(
            api, source, pidBefore, options);
        result.status = send.status;
        result.stage = send.stage;
        result.transportStatus = send.transportStatus;
        result.tsmStatus = send.tsmStatus;

        pid_t pidAfter = 0;
        const OSStatus focusStatus = MacIMECopyKeyFocusPID(api, &pidAfter);
        result.focusPIDAfter = pidAfter;
        if (focusStatus != noErr) {
            result.status = focusStatus;
            result.stage = kMacIMESelectionStageVerifyFocus;
        } else if (pidAfter != pidBefore) {
            result.status = kMacIMEErrorFocusChanged;
            result.stage = kMacIMESelectionStageVerifyFocus;
        } else if (result.status == noErr) {
            result.stage = transactionStage;
            return result;
        }

        if (attempt != options->attempts) {
            MacIMESleepMilliseconds(options->retryDelayMilliseconds);
        }
    }
    return result;
}

/**
 * Shared state machine for normal selection and forced repair.
 *
 * Ordinary selection sends only the requested target. The higher-latency
 * ASCII/target cycle is reserved for explicit repair or forceCycle so a healthy
 * already-selected input source remains a low-latency no-op.
 */
static MacIMESelectionResult MacIMESelectInternal(
    TISInputSourceRef inputSource,
    const MacIMESelectionOptions *inputOptions,
    bool repair) {
    MacIMESelectionResult result = MacIMEEmptyResult();
    MacIMESelectionOptions options;
    result.stage = kMacIMESelectionStageValidate;
    if (!MacIMEResolveOptions(inputOptions, &options)) {
        result.status = kMacIMEErrorInvalidOptions;
        return result;
    }

    result.status = MacIMEValidateInputSource(inputSource);
    if (result.status != noErr) {
        return result;
    }
    if (!MacIMEPrivateAPIIsComplete(MacIMEPrivateAPIPointer())) {
        result.status = kMacIMEErrorPrivateAPIUnavailable;
        result.stage = kMacIMESelectionStageResolvePrivateAPI;
        return result;
    }

    const bool needsCycle = repair || options.forceCycle;

    if (needsCycle) {
        result.stage = kMacIMESelectionStageFindCycleSource;
        TISInputSourceRef cycle =
            MacIMECopyDistinctCycleSource(inputSource);
        if (cycle == NULL) {
            result.status = kMacIMEErrorNoCycleSource;
            return result;
        }
        result = MacIMEActivateInKeyFocusProcess(
            cycle, &options, kMacIMESelectionStageCycle);
        CFRelease(cycle);
        result.usedCycle = true;
        if (result.status != noErr) {
            result.stage = kMacIMESelectionStageCycle;
            return result;
        }
        MacIMESleepMilliseconds(options.cycleDelayMilliseconds);
    }

    const bool usedCycle = needsCycle;
    result = MacIMEActivateInKeyFocusProcess(
        inputSource, &options, kMacIMESelectionStageTSMActivation);
    result.usedCycle = usedCycle;
    if (result.status != noErr) {
        return result;
    }

    result.stage = kMacIMESelectionStageVerifyReportedSource;
    TISInputSourceRef reported = TISCopyCurrentKeyboardInputSource();
    result.reportedSourceMatches =
        MacIMESourcesHaveSameID(reported, inputSource);
    if (reported != NULL) {
        CFRelease(reported);
    }
    if (!result.reportedSourceMatches) {
        result.status = kMacIMEErrorReportedSourceMismatch;
        return result;
    }

    result.status = noErr;
    result.stage = kMacIMESelectionStageComplete;
    return result;
}

OSStatus MacIMESelectInputSource(TISInputSourceRef inputSource) {
    return MacIMESelectInputSourceWithOptions(inputSource, NULL).status;
}

MacIMESelectionResult MacIMESelectInputSourceWithOptions(
    TISInputSourceRef inputSource,
    const MacIMESelectionOptions *options) {
    return MacIMESelectInternal(inputSource, options, false);
}

MacIMESelectionResult MacIMERepairCurrentInputSourceWithOptions(
    const MacIMESelectionOptions *options) {
    MacIMESelectionResult result = MacIMEEmptyResult();
    TISInputSourceRef source = TISCopyCurrentKeyboardInputSource();
    if (source == NULL) {
        result.status = kMacIMEErrorInvalidInputSource;
        result.stage = kMacIMESelectionStageValidate;
        return result;
    }
    result = MacIMESelectInternal(source, options, true);
    CFRelease(source);
    return result;
}

MacIMERuntimeCapabilities MacIMEGetRuntimeCapabilities(void) {
    const MacIMEPrivateAPI *api = MacIMEPrivateAPIPointer();
    return (MacIMERuntimeCapabilities){
        .structSize = (uint32_t)sizeof(MacIMERuntimeCapabilities),
        .reliableSelectionAvailable = MacIMEPrivateAPIIsComplete(api),
        .hasKeyFocusProcessAPI = api->getKeyFocusProcess != NULL,
        .hasPerProcessMessagePortAPI = api->createPerProcessRemote != NULL,
        .hasFlattenInputSourceAPI = api->createFlattenedInputSource != NULL,
    };
}

OSStatus MacIMEGetKeyFocusProcessID(pid_t *processID) {
    if (processID == NULL) {
        return paramErr;
    }
    *processID = 0;
    const MacIMEPrivateAPI *api = MacIMEPrivateAPIPointer();
    if (api->getKeyFocusProcess == NULL) {
        return kMacIMEErrorPrivateAPIUnavailable;
    }
    return MacIMECopyKeyFocusPID(api, processID);
}

const char *MacIMEStatusString(OSStatus status) {
    switch (status) {
        case noErr: return "success";
        case paramErr: return "invalid Carbon parameter";
        case kMacIMEErrorPrivateAPIUnavailable:
            return "required private API is unavailable";
        case kMacIMEErrorInvalidOptions: return "invalid selection options";
        case kMacIMEErrorInvalidInputSource:
            return "input source is missing or not selectable";
        case kMacIMEErrorInputSourceDisabled: return "input source is disabled";
        case kMacIMEErrorNoKeyFocusProcess:
            return "could not resolve the key-focus process";
        case kMacIMEErrorNoTSMPort:
            return "the focused process has no Text Services Manager port";
        case kMacIMEErrorSerialization:
            return "could not encode the Text Services Manager request";
        case kMacIMEErrorInvalidReply:
            return "the Text Services Manager returned an invalid reply";
        case kMacIMEErrorTransport:
            return "Text Services Manager message transport failed";
        case kMacIMEErrorTSMRejected:
            return "Text Services Manager rejected the activation";
        case kMacIMEErrorFocusChanged:
            return "key focus changed during activation";
        case kMacIMEErrorNoCycleSource:
            return "no distinct ASCII-capable cycle source is available";
        case kMacIMEErrorReportedSourceMismatch:
            return "TIS does not report the requested source after activation";
        case kMacIMEErrorInternal: return "internal MacIMEKit error";
        case kMacIMEErrorTimedOut: return "operation timed out";
        default: return "unknown OSStatus";
    }
}
