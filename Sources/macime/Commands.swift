import ArgumentParser
import CxxStdlib
import Foundation
import MacIMEKit

/// Output controls shared by every CLI subcommand.
struct OutputOptions: ParsableArguments {
  @Flag(help: "Emit stable machine-readable JSON.")
  var json = false

  @Flag(name: .shortAndLong, help: "Show transaction diagnostics.")
  var verbose = false
}

/// User-facing spelling for `InputSourceKind` filters.
enum SourceKindArgument: String, ExpressibleByArgument, CaseIterable {
  case layout
  case method
  case mode

  var cxxValue: macime.InputSourceKind {
    switch self {
    case .layout: .keyboardLayout
    case .method: .inputMethod
    case .mode: .inputMethodMode
    }
  }
}

/// Reliable-selection policy shared by select, select-language, and repair.
struct SelectionArguments: ParsableArguments {
  @Option(help: "Number of foreground activation attempts.")
  var attempts: UInt32 = 6

  @Option(name: .customLong("retry-delay-ms"), help: "Delay between retries in milliseconds.")
  var retryDelayMilliseconds: UInt32 = 50

  @Option(
    name: .customLong("cycle-delay-ms"), help: "Delay between cycle and target in milliseconds.")
  var cycleDelayMilliseconds: UInt32 = 100

  @Option(name: .customLong("send-timeout-ms"), help: "Message-port send timeout in milliseconds.")
  var sendTimeoutMilliseconds: UInt32 = 500

  @Option(
    name: .customLong("reply-timeout-ms"), help: "Message-port reply timeout in milliseconds.")
  var replyTimeoutMilliseconds: UInt32 = 1500

  @Flag(help: "Opt in to an ASCII/target cycle before selection.")
  var forceCycle = false

  @Flag(help: "Enable a disabled target before selecting it.")
  var enableIfNeeded = false

  func cxxValue() -> macime.SelectionOptions {
    var options = macime.SelectionOptions()
    options.attempts = attempts
    options.retryDelayMilliseconds = retryDelayMilliseconds
    options.cycleDelayMilliseconds = cycleDelayMilliseconds
    options.sendTimeoutMilliseconds = sendTimeoutMilliseconds
    options.replyTimeoutMilliseconds = replyTimeoutMilliseconds
    options.forceCycle = forceCycle
    options.enableIfNeeded = enableIfNeeded
    return options
  }
}

/// Enumerates keyboard input sources using the C++ query API.
struct ListCommand: ParsableCommand {
  static let configuration = CommandConfiguration(
    commandName: "list",
    abstract: "List keyboard layouts, input methods, and input modes."
  )

  @OptionGroup var output: OutputOptions
  @Flag(name: .customLong("all"), help: "Include disabled installed sources.")
  var allInstalled = false
  @Flag(help: "Only show enabled sources.") var enabled = false
  @Flag(help: "Only show disabled sources.") var disabled = false
  @Flag(help: "Only show selectable sources.") var selectable = false
  @Flag(help: "Only show ASCII-capable sources.") var asciiCapable = false
  @Flag(help: "Only show non-ASCII-capable sources.") var nonAsciiCapable = false
  @Option(help: "Filter by a BCP-47 language tag.") var language: String?
  @Option(help: "Filter by exact bundle identifier.") var bundleID: String?
  @Option(help: "Filter by source kind: layout, method, or mode.")
  var type: SourceKindArgument?

  mutating func run() throws {
    if enabled && disabled {
      throw ValidationError("--enabled and --disabled are mutually exclusive")
    }
    if asciiCapable && nonAsciiCapable {
      throw ValidationError("--ascii-capable and --non-ascii-capable are mutually exclusive")
    }
    var query = macime.InputSourceQuery()
    query.includeAllInstalled = allInstalled || disabled
    query.enabled = enabled ? .enabled : disabled ? .disabled : .any
    query.asciiCapable = asciiCapable ? .yes : nonAsciiCapable ? .no : .any
    query.selectableOnly = selectable
    if let language { query.language = std.string(language) }
    if let bundleID { query.bundleID = std.string(bundleID) }
    if let type { query.kind = type.cxxValue }

    let values = macime.IMEManager.shared().inputSources(query)
    var records: [InputSourceRecord] = []
    values.forEach { records.append(InputSourceRecord($0)) }
    if output.json { try printJSON(records) } else { printSourceTable(records) }
  }
}

/// Prints the keyboard input source currently reported by Carbon.
struct CurrentCommand: ParsableCommand {
  static let configuration = CommandConfiguration(
    commandName: "current",
    abstract: "Show the currently reported keyboard input source."
  )
  @OptionGroup var output: OutputOptions

  mutating func run() throws {
    let value: macime.InputSource? = Optional(
      fromCxx: macime.IMEManager.shared().currentInputSource())
    guard let value else {
      printError("No current keyboard input source was reported.")
      throw ExitCode(4)
    }
    let record = InputSourceRecord(value)
    if output.json { try printJSON(record) } else { printSourceDetails(record) }
  }
}

/// Resolves one source identifier and prints its complete owned snapshot.
struct InfoCommand: ParsableCommand {
  static let configuration = CommandConfiguration(
    commandName: "info",
    abstract: "Show complete metadata for an input source."
  )
  @Argument(help: "Input-source identifier.") var id: String
  @OptionGroup var output: OutputOptions

  mutating func run() throws {
    let value: macime.InputSource? = Optional(
      fromCxx: macime.IMEManager.shared().inputSource(std.string(id)))
    guard let value else {
      printError("Input source not found: \(id)")
      throw ExitCode(4)
    }
    let record = InputSourceRecord(value)
    if output.json { try printJSON(record) } else { printSourceDetails(record) }
  }
}

/// Performs reliable selection, optionally after a reproducibility priming leg.
struct SelectCommand: ParsableCommand {
  static let configuration = CommandConfiguration(
    commandName: "select",
    abstract: "Reliably select an input source in the focused process."
  )
  @Argument(help: "Target input-source identifier.") var id: String
  @OptionGroup var selection: SelectionArguments
  @OptionGroup var output: OutputOptions
  @Option(
    name: .customLong("focus-delay-ms"),
    help: "Wait before selection so a text field can be focused.")
  var focusDelayMilliseconds: UInt32 = 0
  @Option(name: .customLong("from"), help: "Select this source before the target.")
  var fromID: String?
  @Option(
    name: .customLong("from-delay-ms"), help: "Delay after selecting --from, in milliseconds.")
  var fromDelayMilliseconds: UInt32 = 3000

  mutating func run() throws {
    if focusDelayMilliseconds > 0 {
      if !output.json {
        print("waiting \(focusDelayMilliseconds) ms; focus the text field now")
      }
      Thread.sleep(forTimeInterval: Double(focusDelayMilliseconds) / 1000.0)
    }
    let manager = macime.IMEManager.shared()
    let options = selection.cxxValue()
    if let fromID {
      let priming = SelectionRecord(
        manager.select(std.string(fromID), options))
      guard priming.success else {
        try emitSelectionFailure(priming, output: output)
      }
      if fromDelayMilliseconds > 0 {
        Thread.sleep(forTimeInterval: Double(fromDelayMilliseconds) / 1000.0)
      }
    }
    let result = SelectionRecord(manager.select(std.string(id), options))
    if output.json {
      try printJSON(result)
    } else {
      printSelection(result, verbose: output.verbose)
    }
    if !result.success { throw cliExitCode(forErrorName: result.error) }
  }
}

/// Selects Carbon's preferred input source for a BCP-47 language tag.
struct SelectLanguageCommand: ParsableCommand {
  static let configuration = CommandConfiguration(
    commandName: "select-language",
    abstract: "Resolve and reliably select a source for a language."
  )
  @Argument(help: "BCP-47 language tag.") var language: String
  @OptionGroup var selection: SelectionArguments
  @OptionGroup var output: OutputOptions

  mutating func run() throws {
    let result = SelectionRecord(
      macime.IMEManager.shared().selectForLanguage(
        std.string(language), selection.cxxValue()))
    if output.json {
      try printJSON(result)
    } else {
      printSelection(result, verbose: output.verbose)
    }
    if !result.success { throw cliExitCode(forErrorName: result.error) }
  }
}

/// Forces an ASCII/target transition to repair a stale focused-app controller.
struct RepairCommand: ParsableCommand {
  static let configuration = CommandConfiguration(
    commandName: "repair",
    abstract: "Repair a stale foreground controller for the current source."
  )
  @OptionGroup var selection: SelectionArguments
  @OptionGroup var output: OutputOptions
  @Option(
    name: .customLong("focus-delay-ms"), help: "Wait before repair so a text field can be focused.")
  var focusDelayMilliseconds: UInt32 = 0

  mutating func run() throws {
    if focusDelayMilliseconds > 0 {
      if !output.json {
        print("waiting \(focusDelayMilliseconds) ms; focus the text field now")
      }
      Thread.sleep(forTimeInterval: Double(focusDelayMilliseconds) / 1000.0)
    }
    let result = SelectionRecord(
      macime.IMEManager.shared().repairCurrentInputSource(
        selection.cxxValue()))
    if output.json {
      try printJSON(result)
    } else {
      printSelection(result, verbose: output.verbose)
    }
    if !result.success { throw cliExitCode(forErrorName: result.error) }
  }
}

/// Enables an installed source through Carbon.
struct EnableCommand: ParsableCommand {
  static let configuration = CommandConfiguration(
    commandName: "enable", abstract: "Enable an installed input source.")
  @Argument(help: "Input-source identifier.") var id: String
  @OptionGroup var output: OutputOptions
  mutating func run() throws {
    try runStateOperation(macime.IMEManager.shared().enable(std.string(id)))
  }
  private func runStateOperation(_ result: macime.OperationResult) throws {
    let record = OperationRecord(result)
    if output.json { try printJSON(record) } else { print(record.message) }
    if !record.success { throw cliExitCode(forErrorName: record.error) }
  }
}

/// Disables an installed source through Carbon.
struct DisableCommand: ParsableCommand {
  static let configuration = CommandConfiguration(
    commandName: "disable", abstract: "Disable an installed input source.")
  @Argument(help: "Input-source identifier.") var id: String
  @OptionGroup var output: OutputOptions
  mutating func run() throws {
    let result = OperationRecord(
      macime.IMEManager.shared().disable(std.string(id)))
    if output.json { try printJSON(result) } else { print(result.message) }
    if !result.success { throw cliExitCode(forErrorName: result.error) }
  }
}

/// Streams selected/enabled input-source distributed notifications.
struct WatchCommand: ParsableCommand {
  static let configuration = CommandConfiguration(
    commandName: "watch",
    abstract: "Watch selected/enabled input-source notifications."
  )
  @OptionGroup var output: OutputOptions
  @Option(
    name: .customLong("timeout-ms"),
    help: "Stop after this many milliseconds; zero waits indefinitely.")
  var timeoutMilliseconds: UInt32 = 0
  @Flag(help: "Exit after the first change.") var once = false

  mutating func run() throws {
    let manager = macime.IMEManager.shared()
    let deadline =
      timeoutMilliseconds > 0
      ? Date().addingTimeInterval(Double(timeoutMilliseconds) / 1000.0)
      : nil

    while true {
      let waitMilliseconds: UInt32
      if let deadline {
        let remaining = deadline.timeIntervalSinceNow
        if remaining <= 0 { throw ExitCode(7) }
        waitMilliseconds = UInt32(
          min(Double(UInt32.max), max(1, ceil(remaining * 1000.0))))
      } else {
        // Periodic wakeups let normal SIGINT termination remain prompt.
        waitMilliseconds = 1000
      }

      let change = ChangeRecord(manager.waitForChange(waitMilliseconds))
      if change.outcome == "changed" {
        try emit(change)
        if once { return }
        continue
      }
      if change.outcome == "timed-out" {
        if deadline != nil {
          try emit(change)
          throw ExitCode(7)
        }
        continue
      }
      if change.outcome == "failed" { throw ExitCode(5) }
    }
  }

  private func emit(_ change: ChangeRecord) throws {
    if output.json {
      try printJSONLine(change)
    } else if let current = change.currentInputSource {
      print("\(change.kind): \(current.localizedName)\t\(current.id)")
    } else if change.kind != "none" {
      print(change.kind)
    } else {
      print(change.operation.message)
    }
  }
}

/// Reports private-symbol availability and current key-focus diagnostics.
struct DoctorCommand: ParsableCommand {
  static let configuration = CommandConfiguration(
    commandName: "doctor",
    abstract: "Report runtime support and foreground diagnostics."
  )
  @OptionGroup var output: OutputOptions

  mutating func run() throws {
    let manager = macime.IMEManager.shared()
    let current: macime.InputSource? = Optional(
      fromCxx: manager.currentInputSource())
    let diagnostics = DiagnosticsRecord(
      manager.runtimeDiagnostics(),
      currentInputSource: current.map(InputSourceRecord.init))
    if output.json {
      try printJSON(diagnostics)
    } else {
      print(
        "reliable-selection: \(diagnostics.reliableSelectionAvailable ? "available" : "unavailable")"
      )
      print("CPSGetKeyFocusProcess: \(diagnostics.hasKeyFocusProcessAPI)")
      print("CFMessagePortCreatePerProcessRemote: \(diagnostics.hasPerProcessMessagePortAPI)")
      print("_CreateFlattenedInputSource: \(diagnostics.hasFlattenInputSourceAPI)")
      print("key-focus-pid: \(diagnostics.keyFocusPID)")
      print("focus-status: \(diagnostics.focusStatus)")
      if let current = diagnostics.currentInputSource {
        print("current-source: \(current.localizedName)\t\(current.id)")
      } else {
        print("current-source: unavailable")
      }
      print(diagnostics.message)
    }
    if !diagnostics.reliableSelectionAvailable { throw ExitCode(3) }
  }
}

private func emitSelectionFailure(
  _ result: SelectionRecord,
  output: OutputOptions
) throws -> Never {
  if output.json { try printJSON(result) } else { printSelection(result, verbose: true) }
  throw cliExitCode(forErrorName: result.error)
}

func cliExitCode(forErrorName error: String) -> ExitCode {
  switch error {
  case "private-api-unavailable": ExitCode(3)
  case "source-not-found", "source-invalid", "source-disabled": ExitCode(4)
  case "timed-out": ExitCode(7)
  default: ExitCode(5)
  }
}
