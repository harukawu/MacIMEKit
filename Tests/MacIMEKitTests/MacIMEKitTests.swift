import CxxStdlib
import MacIMEKit
import Testing

@Suite("MacIMEKit C++ API")
struct MacIMEKitTests {
  @Test("Singleton diagnostics preserve C capability detail")
  func diagnostics() {
    let value = macime.IMEManager.shared().runtimeDiagnostics()
    #expect(
      value.reliableSelectionAvailable
        == (value.hasKeyFocusProcessAPI && value.hasPerProcessMessagePortAPI
          && value.hasFlattenInputSourceAPI)
    )
    #expect(!String(value.message).isEmpty)
  }

  @Test("Enabled source enumeration returns owned records")
  func listSources() {
    var query = macime.InputSourceQuery()
    query.enabled = .enabled
    let sources = macime.IMEManager.shared().inputSources(query)
    var count = 0
    sources.forEach { source in
      #expect(!String(source.id).isEmpty)
      #expect(source.enabled)
      count += 1
    }
    #expect(count > 0)
  }

  @Test("Current source can be looked up by its stable identifier")
  func currentRoundTrip() {
    let current: macime.InputSource? = Optional(
      fromCxx: macime.IMEManager.shared().currentInputSource())
    guard let current else {
      Issue.record("macOS did not report a current keyboard source")
      return
    }
    let found: macime.InputSource? = Optional(
      fromCxx: macime.IMEManager.shared().inputSource(current.id))
    #expect(found != nil)
    #expect(String(found!.id) == String(current.id))
  }

  @Test("A short notification wait times out without changing input state")
  func waitTimeout() {
    let result = macime.IMEManager.shared().waitForChange(5)
    #expect(result.outcome == .timedOut || result.outcome == .changed)
  }
}
