import Carbon
import MacIMEKitC
import Testing

@Suite("MacIMEKit C API")
struct MacIMEKitCTests {
  @Test("Default options preserve the verified transaction timings")
  func defaultOptions() {
    let options = MacIMEDefaultSelectionOptions()
    #expect(options.structSize == MemoryLayout<MacIMESelectionOptions>.size)
    #expect(options.attempts == 6)
    #expect(options.retryDelayMilliseconds == 50)
    #expect(options.cycleDelayMilliseconds == 100)
    #expect(options.sendTimeoutMilliseconds == 500)
    #expect(options.replyTimeoutMilliseconds == 1500)
    #expect(!options.forceCycle)
  }

  @Test("Status descriptions are stable")
  func statusDescriptions() {
    #expect(String(cString: MacIMEStatusString(noErr)) == "success")
    #expect(
      String(cString: MacIMEStatusString(OSStatus(kMacIMEErrorNoTSMPort)))
        == "the focused process has no Text Services Manager port"
    )
    #expect(
      String(cString: MacIMEStatusString(OSStatus(kMacIMEErrorTimedOut)))
        == "operation timed out"
    )
  }

  @Test("Runtime capability reporting is internally consistent")
  func capabilities() {
    let value = MacIMEGetRuntimeCapabilities()
    #expect(value.structSize == MemoryLayout<MacIMERuntimeCapabilities>.size)
    #expect(
      value.reliableSelectionAvailable
        == (value.hasKeyFocusProcessAPI && value.hasPerProcessMessagePortAPI
          && value.hasFlattenInputSourceAPI)
    )
  }

  @Test("Key-focus lookup is read-only and returns a documented status")
  func focusLookup() {
    var pid: pid_t = 0
    let status = MacIMEGetKeyFocusProcessID(&pid)
    #expect(
      status == noErr || status == OSStatus(kMacIMEErrorNoKeyFocusProcess)
    )
    if status == noErr { #expect(pid > 0) }
  }
}
