import CxxStdlib
import Foundation
import MacIMEKit

/// Stable Codable representation of the C++ `InputSource` value.
///
/// Conversion eagerly copies every C++ string and language so JSON encoding
/// never depends on a C++ container's lifetime.
struct InputSourceRecord: Codable, Equatable {
  let id: String
  let bundleID: String
  let inputModeID: String
  let localizedName: String
  let category: String
  let type: String
  let kind: String
  let iconURL: String
  let languages: [String]
  let enabled: Bool
  let selected: Bool
  let asciiCapable: Bool
  let enableCapable: Bool
  let selectCapable: Bool

  init(_ source: macime.InputSource) {
    id = String(source.id)
    bundleID = String(source.bundleID)
    inputModeID = String(source.inputModeID)
    localizedName = String(source.localizedName)
    category = String(source.category)
    type = String(source.type)
    kind = sourceKindName(source.kind)
    iconURL = String(source.iconURL)
    var copiedLanguages: [String] = []
    source.languages.forEach { copiedLanguages.append(String($0)) }
    languages = copiedLanguages
    enabled = source.enabled
    selected = source.selected
    asciiCapable = source.asciiCapable
    enableCapable = source.enableCapable
    selectCapable = source.selectCapable
  }
}

/// Stable JSON and terminal representation of a reliable selection result.
struct SelectionRecord: Codable {
  let success: Bool
  let error: String
  let stage: String
  let status: Int32
  let transportStatus: Int32
  let tsmStatus: Int32
  let focusPIDBefore: Int32
  let focusPIDAfter: Int32
  let attemptsUsed: UInt32
  let usedCycle: Bool
  let reportedSourceMatches: Bool
  let message: String
  let sourceID: String

  init(_ result: macime.SelectionResult) {
    success = result.success
    error = errorName(result.error)
    stage = stageName(result.stage)
    status = result.status
    transportStatus = result.transportStatus
    tsmStatus = result.tsmStatus
    focusPIDBefore = result.focusPIDBefore
    focusPIDAfter = result.focusPIDAfter
    attemptsUsed = result.attemptsUsed
    usedCycle = result.usedCycle
    reportedSourceMatches = result.reportedSourceMatches
    message = String(result.message)
    sourceID = String(result.sourceID)
  }
}

/// Stable representation of a non-selection operation result.
struct OperationRecord: Codable {
  let success: Bool
  let error: String
  let status: Int32
  let message: String

  init(_ result: macime.OperationResult) {
    success = result.success
    error = errorName(result.error)
    status = result.status
    message = String(result.message)
  }
}

/// Machine-readable runtime capability and focus diagnostics.
struct DiagnosticsRecord: Codable {
  let reliableSelectionAvailable: Bool
  let hasKeyFocusProcessAPI: Bool
  let hasPerProcessMessagePortAPI: Bool
  let hasFlattenInputSourceAPI: Bool
  let keyFocusPID: Int32
  let focusStatus: Int32
  let message: String
  let currentInputSource: InputSourceRecord?

  init(
    _ diagnostics: macime.RuntimeDiagnostics,
    currentInputSource: InputSourceRecord? = nil
  ) {
    reliableSelectionAvailable = diagnostics.reliableSelectionAvailable
    hasKeyFocusProcessAPI = diagnostics.hasKeyFocusProcessAPI
    hasPerProcessMessagePortAPI =
      diagnostics.hasPerProcessMessagePortAPI
    hasFlattenInputSourceAPI = diagnostics.hasFlattenInputSourceAPI
    keyFocusPID = diagnostics.keyFocusPID
    focusStatus = diagnostics.focusStatus
    message = String(diagnostics.message)
    self.currentInputSource = currentInputSource
  }
}

/// One input-source notification emitted by the `watch` command.
struct ChangeRecord: Codable {
  let outcome: String
  let kind: String
  let currentInputSource: InputSourceRecord?
  let operation: OperationRecord

  init(_ change: macime.InputSourceChange) {
    outcome = waitOutcomeName(change.outcome)
    kind = changeKindName(change.kind)
    currentInputSource =
      change.hasCurrentInputSource
      ? InputSourceRecord(change.currentInputSource)
      : nil
    operation = OperationRecord(change.operation)
  }
}

func sourceKindName(_ kind: macime.InputSourceKind) -> String {
  switch kind {
  case .keyboardLayout: "keyboard-layout"
  case .inputMethod: "input-method"
  case .inputMethodMode: "input-method-mode"
  default: "unknown"
  }
}

func errorName(_ error: macime.ErrorCode) -> String {
  switch error {
  case .none: "none"
  case .sourceNotFound: "source-not-found"
  case .sourceInvalid: "source-invalid"
  case .sourceDisabled: "source-disabled"
  case .privateAPIUnavailable: "private-api-unavailable"
  case .focusUnavailable: "focus-unavailable"
  case .transportFailure: "transport-failure"
  case .tsmRejected: "tsm-rejected"
  case .focusChanged: "focus-changed"
  case .noCycleSource: "no-cycle-source"
  case .reportedSourceMismatch: "reported-source-mismatch"
  case .systemFailure: "system-failure"
  case .timedOut: "timed-out"
  default: "internal-failure"
  }
}

func stageName(_ stage: macime.SelectionStage) -> String {
  switch stage {
  case .none: "none"
  case .validate: "validate"
  case .resolvePrivateAPI: "resolve-private-api"
  case .findCycleSource: "find-cycle-source"
  case .cycle: "cycle"
  case .resolveFocus: "resolve-focus"
  case .flattenSource: "flatten-source"
  case .serializeRequest: "serialize-request"
  case .connectTSMPort: "connect-tsm-port"
  case .sendRequest: "send-request"
  case .decodeReply: "decode-reply"
  case .tsmActivation: "tsm-activation"
  case .verifyFocus: "verify-focus"
  case .verifyReportedSource: "verify-reported-source"
  default: "complete"
  }
}

func waitOutcomeName(_ outcome: macime.WaitOutcome) -> String {
  switch outcome {
  case .changed: "changed"
  case .timedOut: "timed-out"
  default: "failed"
  }
}

func changeKindName(_ kind: macime.ChangeKind) -> String {
  switch kind {
  case .selectedInputSource: "selected-input-source"
  case .enabledInputSources: "enabled-input-sources"
  default: "none"
  }
}

/// Writes a deterministic, human-readable JSON document to standard output.
func printJSON<T: Encodable>(_ value: T) throws {
  print(try encodedJSON(value, prettyPrinted: true))
}

/// Writes one compact JSON value for JSON Lines streaming output.
func printJSONLine<T: Encodable>(_ value: T) throws {
  print(try encodedJSON(value, prettyPrinted: false))
}

/// Encodes a value using the CLI's stable key ordering and slash policy.
func encodedJSON<T: Encodable>(
  _ value: T,
  prettyPrinted: Bool
) throws -> String {
  let encoder = JSONEncoder()
  encoder.outputFormatting =
    prettyPrinted
    ? [.prettyPrinted, .sortedKeys, .withoutEscapingSlashes]
    : [.sortedKeys, .withoutEscapingSlashes]
  let data = try encoder.encode(value)
  return String(decoding: data, as: UTF8.self)
}

/// Writes the compact table used by `macime list`.
func printSourceTable(_ sources: [InputSourceRecord]) {
  print(sourceTable(sources))
}

/// Renders the deterministic tab-separated table used by `macime list`.
func sourceTable(_ sources: [InputSourceRecord]) -> String {
  if sources.isEmpty {
    return "No matching input sources."
  }
  var lines = ["STATE\tKIND\tNAME\tID"]
  for source in sources {
    let state = source.selected ? "selected" : source.enabled ? "enabled" : "disabled"
    lines.append("\(state)\t\(source.kind)\t\(source.localizedName)\t\(source.id)")
  }
  return lines.joined(separator: "\n")
}

/// Writes all documented properties for a single input source.
func printSourceDetails(_ source: InputSourceRecord) {
  print("id: \(source.id)")
  print("name: \(source.localizedName)")
  print("kind: \(source.kind)")
  print("bundle-id: \(source.bundleID.isEmpty ? "-" : source.bundleID)")
  print("input-mode-id: \(source.inputModeID.isEmpty ? "-" : source.inputModeID)")
  print("languages: \(source.languages.isEmpty ? "-" : source.languages.joined(separator: ", "))")
  print("enabled: \(source.enabled)")
  print("selected: \(source.selected)")
  print("ascii-capable: \(source.asciiCapable)")
  print("enable-capable: \(source.enableCapable)")
  print("select-capable: \(source.selectCapable)")
  print("icon-url: \(source.iconURL.isEmpty ? "-" : source.iconURL)")
}

/// Writes a selection summary and optional transport/focus diagnostics.
func printSelection(_ result: SelectionRecord, verbose: Bool) {
  print(result.success ? "selected \(result.sourceID)" : "selection failed: \(result.message)")
  if verbose || !result.success {
    print("status=\(result.status) error=\(result.error) stage=\(result.stage)")
    print(
      "transport=\(result.transportStatus) tsm=\(result.tsmStatus) attempts=\(result.attemptsUsed)")
    print(
      "focus-before=\(result.focusPIDBefore) focus-after=\(result.focusPIDAfter) cycle=\(result.usedCycle) reported-match=\(result.reportedSourceMatches)"
    )
  }
}

func printError(_ text: String) {
  FileHandle.standardError.write(Data((text + "\n").utf8))
}
