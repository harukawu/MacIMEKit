import CxxStdlib
import MacIMEKit

let manager = macime.IMEManager.shared()
let diagnostics = manager.runtimeDiagnostics()
print(String(diagnostics.message))

var query = macime.InputSourceQuery()
query.enabled = .enabled
let sources = manager.inputSources(query)
print("enabled keyboard sources: \(sources.size())")
