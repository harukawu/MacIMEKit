#include <MacIMEKitC.h>

#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Hidden test seam implemented by MacIMEKitC.c, not part of its public API. */
void _MacIMEKitCTestConfigure(bool privateAPIAvailable,
                              OSStatus activationStatus,
                              SInt32 transportStatus,
                              SInt32 tsmStatus,
                              const pid_t *focusPIDs,
                              uint32_t focusPIDCount);
uint32_t _MacIMEKitCTestActivationCount(void);
void _MacIMEKitCTestReset(void);

static MacIMESelectionOptions fastOptions(void) {
    MacIMESelectionOptions options = MacIMEDefaultSelectionOptions();
    options.retryDelayMilliseconds = 0;
    options.cycleDelayMilliseconds = 0;
    return options;
}

int main(void) {
    TISInputSourceRef current = TISCopyCurrentKeyboardInputSource();
    assert(current != NULL);

    const pid_t stableFocus[] = {1234};
    MacIMESelectionOptions options = fastOptions();

    MacIMESelectionResult nullSource =
        MacIMESelectInputSourceWithOptions(NULL, &options);
    assert(nullSource.status == kMacIMEErrorInvalidInputSource);
    assert(nullSource.stage == kMacIMESelectionStageValidate);

    MacIMESelectionOptions invalidOptions = options;
    invalidOptions.attempts = 0;
    MacIMESelectionResult invalid =
        MacIMESelectInputSourceWithOptions(current, &invalidOptions);
    assert(invalid.status == kMacIMEErrorInvalidOptions);
    assert(invalid.stage == kMacIMESelectionStageValidate);

    _MacIMEKitCTestConfigure(false, noErr, 0, 0, stableFocus, 1);
    MacIMESelectionResult missing =
        MacIMESelectInputSourceWithOptions(current, &options);
    assert(missing.status == kMacIMEErrorPrivateAPIUnavailable);
    assert(_MacIMEKitCTestActivationCount() == 0);

    _MacIMEKitCTestConfigure(true, noErr, 0, 0, stableFocus, 1);
    MacIMESelectionResult direct =
        MacIMESelectInputSourceWithOptions(current, &options);
    assert(direct.status == noErr);
    assert(!direct.usedCycle);
    assert(direct.reportedSourceMatches);
    assert(_MacIMEKitCTestActivationCount() == 1);

    options.forceCycle = true;
    _MacIMEKitCTestConfigure(true, noErr, 0, 0, stableFocus, 1);
    MacIMESelectionResult forced =
        MacIMESelectInputSourceWithOptions(current, &options);
    assert(forced.status == noErr);
    assert(forced.usedCycle);
    assert(forced.reportedSourceMatches);
    assert(_MacIMEKitCTestActivationCount() == 2);

    options.forceCycle = false;
    _MacIMEKitCTestConfigure(true, noErr, 0, 0, stableFocus, 1);
    MacIMESelectionResult repaired =
        MacIMERepairCurrentInputSourceWithOptions(&options);
    assert(repaired.status == noErr);
    assert(repaired.usedCycle);
    assert(_MacIMEKitCTestActivationCount() == 2);

    options.attempts = 3;
    _MacIMEKitCTestConfigure(true, kMacIMEErrorTransport, -2, INT32_MIN,
                             stableFocus, 1);
    MacIMESelectionResult transport =
        MacIMESelectInputSourceWithOptions(current, &options);
    assert(transport.status == kMacIMEErrorTransport);
    assert(transport.attemptsUsed == 3);
    assert(_MacIMEKitCTestActivationCount() == 3);

    options.attempts = 2;
    _MacIMEKitCTestConfigure(true, kMacIMEErrorNoTSMPort, INT32_MIN,
                             INT32_MIN, stableFocus, 1);
    MacIMESelectionResult missingPort =
        MacIMESelectInputSourceWithOptions(current, &options);
    assert(missingPort.status == kMacIMEErrorNoTSMPort);
    assert(missingPort.stage == kMacIMESelectionStageConnectTSMPort);
    assert(_MacIMEKitCTestActivationCount() == 2);

    _MacIMEKitCTestConfigure(true, kMacIMEErrorInvalidReply, 0, INT32_MIN,
                             stableFocus, 1);
    MacIMESelectionResult invalidReply =
        MacIMESelectInputSourceWithOptions(current, &options);
    assert(invalidReply.status == kMacIMEErrorInvalidReply);
    assert(invalidReply.stage == kMacIMESelectionStageDecodeReply);
    assert(_MacIMEKitCTestActivationCount() == 2);

    options.attempts = 3;
    const pid_t movingFocus[] = {100, 101, 200, 200};
    _MacIMEKitCTestConfigure(true, noErr, 0, 0, movingFocus, 4);
    MacIMESelectionResult moved =
        MacIMESelectInputSourceWithOptions(current, &options);
    assert(moved.status == noErr);
    assert(_MacIMEKitCTestActivationCount() == 2);

    _MacIMEKitCTestConfigure(true, kMacIMEErrorTSMRejected, 0, -50,
                             stableFocus, 1);
    MacIMESelectionResult rejected =
        MacIMESelectInputSourceWithOptions(current, &options);
    assert(rejected.status == kMacIMEErrorTSMRejected);
    assert(rejected.tsmStatus == -50);

    assert(strcmp(MacIMEStatusString(kMacIMEErrorFocusChanged),
                  "key focus changed during activation") == 0);

    _MacIMEKitCTestReset();
    CFRelease(current);
    puts("MacIMEKitC deterministic injected-transport tests passed");
    return 0;
}
