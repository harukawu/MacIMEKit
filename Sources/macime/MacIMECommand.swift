import ArgumentParser

/// Root command for the MacIMEKit command-line interface.
///
/// The root intentionally performs no default operation. Users must choose an
/// explicit read or mutation subcommand, which prevents accidental selection.
@main
struct MacIMECommand: ParsableCommand {
  static let configuration = CommandConfiguration(
    commandName: "macime",
    abstract: "Inspect and reliably control macOS input sources.",
    version: "0.1.0",
    subcommands: [
      ListCommand.self,
      CurrentCommand.self,
      InfoCommand.self,
      SelectCommand.self,
      SelectLanguageCommand.self,
      RepairCommand.self,
      EnableCommand.self,
      DisableCommand.self,
      WatchCommand.self,
      DoctorCommand.self,
    ]
  )
}
