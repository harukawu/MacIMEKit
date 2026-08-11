import CxxStdlib
import MacIMEKit
import Testing
@testable import macime

@Suite("macime presentation and exit contracts")
struct MacIMECLITests {
  @Test("Input-source DTO owns all C++ values")
  func sourceRecord() {
    var source = macime.InputSource()
    source.id = std.string("example.input")
    source.localizedName = std.string("Example")
    source.kind = .inputMethod
    source.enabled = true
    source.selectCapable = true

    let record = InputSourceRecord(source)
    #expect(record.id == "example.input")
    #expect(record.localizedName == "Example")
    #expect(record.kind == "input-method")
    #expect(record.enabled)
    #expect(record.selectCapable)
  }

  @Test("Error classes have stable process exit codes")
  func exitCodes() {
    #expect(cliExitCode(forErrorName: "private-api-unavailable").rawValue == 3)
    #expect(cliExitCode(forErrorName: "source-not-found").rawValue == 4)
    #expect(cliExitCode(forErrorName: "transport-failure").rawValue == 5)
    #expect(cliExitCode(forErrorName: "timed-out").rawValue == 7)
  }

  @Test("Enum names form stable JSON strings")
  func enumNames() {
    #expect(sourceKindName(.keyboardLayout) == "keyboard-layout")
    #expect(errorName(.focusChanged) == "focus-changed")
    #expect(stageName(.verifyReportedSource) == "verify-reported-source")
    #expect(changeKindName(.enabledInputSources) == "enabled-input-sources")
  }

  @Test("Argument Parser imports nested option groups correctly")
  func commandParsing() throws {
    let list = try ListCommand.parse([
      "--all", "--disabled", "--language", "ja", "--type", "mode",
    ])
    #expect(list.allInstalled)
    #expect(list.disabled)
    #expect(list.language == "ja")
    #expect(list.type == .mode)

    let select = try SelectCommand.parse([
      "example.target", "--attempts", "8", "--force-cycle",
      "--from", "example.source", "--json",
    ])
    #expect(select.id == "example.target")
    #expect(select.selection.attempts == 8)
    #expect(select.selection.forceCycle)
    #expect(select.fromID == "example.source")
    #expect(select.output.json)
  }

  @Test("JSON and table renderers remain deterministic")
  func rendering() throws {
    let json = try encodedJSON(
      ["url": "file:///tmp/example"], prettyPrinted: false)
    #expect(json == #"{"url":"file:///tmp/example"}"#)

    var source = macime.InputSource()
    source.id = std.string("example.input")
    source.localizedName = std.string("Example")
    source.kind = .keyboardLayout
    source.enabled = true
    let table = sourceTable([InputSourceRecord(source)])
    #expect(table.hasPrefix("STATE\tKIND\tNAME\tID\n"))
    #expect(table.contains("enabled\tkeyboard-layout\tExample\texample.input"))
    #expect(sourceTable([]) == "No matching input sources.")
  }
}
