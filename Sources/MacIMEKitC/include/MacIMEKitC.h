#ifndef MAC_IME_KIT_C_H
#define MAC_IME_KIT_C_H

/**
 * @file MacIMEKitC.h
 * @brief Reliable foreground input-source selection for macOS.
 *
 * MacIMEKitC complements Carbon's Text Input Source APIs. Callers continue to
 * use functions such as TISCreateInputSourceList and TISGetInputSourceProperty
 * to discover input sources, then pass a borrowed TISInputSourceRef to
 * MacIMESelectInputSource.
 *
 * The library uses a private HIToolbox protocol and therefore performs a
 * runtime capability check. It never falls back silently to the known-racy
 * TISSelectInputSource implementation.
 */

#include <Carbon/Carbon.h>
#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(__GNUC__)
#define MACIME_EXPORT __attribute__((visibility("default")))
#else
#define MACIME_EXPORT
#endif

/** MacIMEKit-specific OSStatus values returned by package operations. */
enum {
    /** One or more private entry points required by the protocol are absent. */
    kMacIMEErrorPrivateAPIUnavailable = -77600,
    /** The options structure is too small or contains an invalid attempt count. */
    kMacIMEErrorInvalidOptions = -77601,
    /** The reference is null, is not a keyboard source, or is not selectable. */
    kMacIMEErrorInvalidInputSource = -77602,
    /** The requested input source is installed but disabled. */
    kMacIMEErrorInputSourceDisabled = -77603,
    /** The process that owns key focus could not be resolved. */
    kMacIMEErrorNoKeyFocusProcess = -77604,
    /** The focused process has not created its per-process TSM port. */
    kMacIMEErrorNoTSMPort = -77605,
    /** Flattening or property-list serialization failed. */
    kMacIMEErrorSerialization = -77606,
    /** The foreground process returned missing or malformed reply data. */
    kMacIMEErrorInvalidReply = -77607,
    /** CFMessagePort could not send the request or receive its reply. */
    kMacIMEErrorTransport = -77608,
    /** The foreground Text Services Manager returned a nonzero status. */
    kMacIMEErrorTSMRejected = -77609,
    /** Key focus moved to another process during an activation attempt. */
    kMacIMEErrorFocusChanged = -77610,
    /** No distinct enabled ASCII-capable source exists for a repair cycle. */
    kMacIMEErrorNoCycleSource = -77611,
    /** TIS did not report the target after foreground activation completed. */
    kMacIMEErrorReportedSourceMismatch = -77612,
    /** An unexpected internal failure occurred. */
    kMacIMEErrorInternal = -77613,
    /** A blocking high-level operation reached its deadline. */
    kMacIMEErrorTimedOut = -77614,
};

/** The last transaction stage reached by a selection operation. */
typedef enum MacIMESelectionStage {
    /** No work has begun. */
    kMacIMESelectionStageNone = 0,
    /** Options and input-source properties are being validated. */
    kMacIMESelectionStageValidate = 1,
    /** Private HIToolbox/CoreGraphics functions are being resolved. */
    kMacIMESelectionStageResolvePrivateAPI = 2,
    /** A distinct ASCII-capable source is being found for a forced cycle. */
    kMacIMESelectionStageFindCycleSource = 3,
    /** The intermediate cycle-source activation is in progress or failed. */
    kMacIMESelectionStageCycle = 4,
    /** The process that currently owns keyboard focus is being resolved. */
    kMacIMESelectionStageResolveFocus = 5,
    /** The TIS input-source object is being flattened for transport. */
    kMacIMESelectionStageFlattenSource = 6,
    /** The private TSM property-list request is being encoded. */
    kMacIMESelectionStageSerializeRequest = 7,
    /** The per-process Text Services Manager port is being opened. */
    kMacIMESelectionStageConnectTSMPort = 8,
    /** The activation request is being sent or awaited. */
    kMacIMESelectionStageSendRequest = 9,
    /** The foreground TSM reply is being decoded. */
    kMacIMESelectionStageDecodeReply = 10,
    /** The foreground TSM activation result is being evaluated. */
    kMacIMESelectionStageTSMActivation = 11,
    /** The library is checking that key focus remained in the same process. */
    kMacIMESelectionStageVerifyFocus = 12,
    /** The globally reported source is being compared with the target. */
    kMacIMESelectionStageVerifyReportedSource = 13,
    /** Every observable part of the transaction completed successfully. */
    kMacIMESelectionStageComplete = 14,
} MacIMESelectionStage;

/** Retry, timeout, and repair behavior for a foreground selection. */
typedef struct MacIMESelectionOptions {
    /** Size of this structure in bytes; initialize it with the default factory. */
    uint32_t structSize;
    /** Maximum number of focus/transport attempts; must be at least one. */
    uint32_t attempts;
    /** Delay between failed attempts. */
    uint32_t retryDelayMilliseconds;
    /** Delay between the ASCII cycle source and final target. */
    uint32_t cycleDelayMilliseconds;
    /** Maximum time allowed to send one CFMessagePort request. */
    uint32_t sendTimeoutMilliseconds;
    /** Maximum time allowed to receive the foreground TSM reply. */
    uint32_t replyTimeoutMilliseconds;
    /**
     * Whether to opt in to an ASCII/target cycle before selection.
     *
     * Ordinary selection never cycles automatically, including when TIS
     * already reports the target. Use this option or the repair API when the
     * current source's focused-app controller may be stale.
     */
    bool forceCycle;
} MacIMESelectionOptions;

/** Detailed outcome of a reliable selection or repair transaction. */
typedef struct MacIMESelectionResult {
    /** Size of this structure in bytes. */
    uint32_t structSize;
    /** noErr on success, otherwise an OSStatus or kMacIMEError value. */
    OSStatus status;
    /** Last transaction stage reached. */
    MacIMESelectionStage stage;
    /** Raw CFMessagePort status, or INT32_MIN if no request was sent. */
    SInt32 transportStatus;
    /** Raw TSM reply status, or INT32_MIN if no valid reply was received. */
    SInt32 tsmStatus;
    /** Key-focus PID immediately before the final attempted request. */
    pid_t focusPIDBefore;
    /** Key-focus PID immediately after the final attempted request. */
    pid_t focusPIDAfter;
    /** Number of attempts used by the last activation leg. */
    uint32_t attemptsUsed;
    /** Whether an intermediate source was activated before the target. */
    bool usedCycle;
    /** Whether TIS reported the target at the end of the transaction. */
    bool reportedSourceMatches;
} MacIMESelectionResult;

/** Availability of each runtime-resolved private API dependency. */
typedef struct MacIMERuntimeCapabilities {
    /** Size of this structure in bytes. */
    uint32_t structSize;
    /** True only when all three required entry points are available. */
    bool reliableSelectionAvailable;
    /** Availability of CPSGetKeyFocusProcess. */
    bool hasKeyFocusProcessAPI;
    /** Availability of CFMessagePortCreatePerProcessRemote. */
    bool hasPerProcessMessagePortAPI;
    /** Availability of _CreateFlattenedInputSource. */
    bool hasFlattenInputSourceAPI;
} MacIMERuntimeCapabilities;

/**
 * Returns the verified retry and timeout defaults.
 *
 * @return A fully initialized, versioned options structure.
 */
MACIME_EXPORT MacIMESelectionOptions MacIMEDefaultSelectionOptions(void);

/**
 * A synchronous, Carbon-compatible replacement for TISSelectInputSource.
 * The input source is borrowed for the duration of the call.
 *
 * @param inputSource An enabled and selectable keyboard input source.
 * @return noErr on success, otherwise an OSStatus or kMacIMEError value.
 */
MACIME_EXPORT OSStatus
MacIMESelectInputSource(TISInputSourceRef inputSource);

/**
 * Performs reliable foreground selection and returns transaction diagnostics.
 * Passing NULL for options uses MacIMEDefaultSelectionOptions().
 *
 * @param inputSource An enabled and selectable borrowed input source.
 * @param options Optional transaction options; NULL selects the defaults.
 * @return A structured result containing focus, transport, and TSM details.
 */
MACIME_EXPORT MacIMESelectionResult MacIMESelectInputSourceWithOptions(
    TISInputSourceRef inputSource,
    const MacIMESelectionOptions *options);

/**
 * Repairs a stale foreground controller by cycling away from and back to the
 * input source currently reported by TIS.
 *
 * @param options Optional transaction options; NULL selects the defaults.
 * @return A structured result for the cycle and final target activation.
 */
MACIME_EXPORT MacIMESelectionResult
MacIMERepairCurrentInputSourceWithOptions(
    const MacIMESelectionOptions *options);

/**
 * Reports whether every private entry point required by the workaround exists.
 *
 * @return Per-symbol availability without sending an activation message.
 */
MACIME_EXPORT MacIMERuntimeCapabilities MacIMEGetRuntimeCapabilities(void);

/**
 * Copies the PID of the process that currently owns key focus.
 *
 * @param processID Receives the PID on success and zero on failure.
 * @return noErr, kMacIMEErrorNoKeyFocusProcess, or paramErr.
 */
MACIME_EXPORT OSStatus MacIMEGetKeyFocusProcessID(pid_t *processID);

/**
 * Returns a process-lifetime UTF-8 description for a status value.
 *
 * @param status The status to describe.
 * @return A non-null static string that the caller must not free.
 */
MACIME_EXPORT const char *MacIMEStatusString(OSStatus status);

#ifdef __cplusplus
}
#endif

#endif
