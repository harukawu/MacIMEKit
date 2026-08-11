# MacIMEKit

[![CI](https://github.com/harukawu/MacIMEKit/actions/workflows/ci.yml/badge.svg)](https://github.com/harukawu/MacIMEKit/actions/workflows/ci.yml)

MacIMEKit is a macOS Swift package for inspecting and controlling keyboard
input sources. Its reliable selection API addresses a long-standing
`TISSelectInputSource` failure where macOS reports a CJK input method as
selected while the focused application continues processing Latin input.

The repository provides three products:

- `MacIMEKitC`: a pure C17 library with a signature-compatible alternative to
  `TISSelectInputSource` and structured transaction diagnostics.
- `MacIMEKit`: a C++23 library exposing the high-level `macime::IMEManager`
  interface.
- `macime`: a Swift command-line interface built with Swift/C++ interoperability
  and Swift Argument Parser.

> [!WARNING]
> MacIMEKit dynamically uses private Apple APIs and a private HIToolbox message
> protocol. It is intended for unsandboxed utilities and research software. It
> is not suitable for the Mac App Store, and future macOS releases may require
> compatibility updates.

## How it works

The public TIS API can update global input-source state before the focused
application has activated the matching TSM/InputMethodKit controller. This can
leave the menu bar, TIS properties, and the controller processing keyboard
events out of sync.

MacIMEKit resolves the process that owns key focus and synchronously sends
HIToolbox's input-source selection request to that process. It validates the
reply, detects focus movement, retries transient failures, and verifies the
source reported by TIS.

Ordinary same-source selection sends one target request and does not add a
cycle delay. When a controller is known to be stale, the repair API—or the
`forceCycle` option—first activates a distinct ASCII-capable source and then
activates the target. This ensures the receiver cannot treat the target as an
already-completed no-op.

The runtime-resolved dependencies are:

```text
CPSGetKeyFocusProcess
CFMessagePortCreatePerProcessRemote
_CreateFlattenedInputSource
```

MacIMEKit never silently falls back to the original `TISSelectInputSource` when
the private protocol is unavailable.

## Requirements

- macOS 13.3 or newer
- Swift 6.0 or newer
- Xcode or an Apple Clang toolchain with C++23 support
- An unsandboxed process for reliable selection

The C product has no C++ or Swift runtime dependency. The package-wide macOS
13.3 deployment target is required by Swift's import of the immortal C++
reference type.

## Install the CLI

Build from source:

```bash
git clone https://github.com/harukawu/MacIMEKit.git
cd MacIMEKit
swift build -c release --product macime
install -m 755 .build/release/macime /usr/local/bin/macime
```

An arm64 release executable is also attached to each GitHub release. It is
linker-signed with an ad-hoc signature and is not notarized:

```bash
curl -LO https://github.com/harukawu/MacIMEKit/releases/latest/download/macime
chmod +x macime
./macime --help
```

Gatekeeper may require explicit approval for a downloaded, non-notarized
executable. Building from source avoids distributing a prebuilt executable and
is the preferred option when possible.

## Use as a Swift package dependency

```swift
// Package.swift
dependencies: [
    .package(
        url: "https://github.com/harukawu/MacIMEKit.git",
        from: "0.1.0"
    ),
]
```

Choose the product appropriate for the client language. Swift targets that
import the C++ product must enable C++ interoperability:

```swift
.target(
    name: "MyTool",
    dependencies: [
        .product(name: "MacIMEKit", package: "MacIMEKit"),
    ],
    swiftSettings: [
        .interoperabilityMode(.Cxx),
    ]
)
```

If the downstream package also compiles C++, select C++23 with
`cxxLanguageStandard: .cxx2b`.

## C API

The simple entry point intentionally follows Carbon's selector signature:

```c
#include <Carbon/Carbon.h>
#include <MacIMEKitC.h>

TISInputSourceRef source = /* obtained with a Carbon TIS API */;
OSStatus status = MacIMESelectInputSource(source);
if (status != noErr) {
    fprintf(stderr, "%s\n", MacIMEStatusString(status));
}
```

Use the structured API for retry policy, timeouts, optional cycling, repair,
and detailed diagnostics:

```c
MacIMESelectionOptions options = MacIMEDefaultSelectionOptions();
options.attempts = 8;
options.forceCycle = true;

MacIMESelectionResult result =
    MacIMESelectInputSourceWithOptions(source, &options);

printf("status=%d stage=%d pid=%d attempts=%u cycle=%d\n",
       result.status,
       result.stage,
       result.focusPIDAfter,
       result.attemptsUsed,
       result.usedCycle);

MacIMESelectionResult repair =
    MacIMERepairCurrentInputSourceWithOptions(&options);
```

The input-source reference is borrowed only for the duration of the call.
Options and result records include `structSize` fields for ABI versioning.

## C++23 API

```cpp
#include <MacIMEKit.h>

#include <iostream>

int main() {
    auto &manager = macime::IMEManager::shared();

    macime::InputSourceQuery query;
    query.enabled = macime::EnabledFilter::enabled;
    query.selectableOnly = true;

    for (const auto &source : manager.inputSources(query)) {
        std::cout << source.localizedName << '\t' << source.id << '\n';
    }

    macime::SelectionOptions options;
    auto result = manager.select(
        "com.apple.inputmethod.Kotoeri.RomajiTyping.Japanese", options);
    if (!result.success) {
        std::cerr << result.message << '\n';
        return 1;
    }
}
```

`IMEManager` is a noncopyable, process-lifetime singleton annotated with
`SWIFT_IMMORTAL_REFERENCE`. It supports:

- enabled or all-installed source enumeration and filtering;
- lookup by identifier or language;
- current and current ASCII-capable source queries;
- reliable selection by identifier, value, or language;
- explicit stale-controller repair;
- enable and disable operations;
- private-API and key-focus diagnostics; and
- blocking selected/enabled-source notification observation.

Public methods are non-throwing. C++ exceptions are contained internally and
reported through result values or empty optionals.

## Swift C++ interoperability

```swift
import CxxStdlib
import MacIMEKit

let manager = macime.IMEManager.shared()
let current: macime.InputSource? = Optional(
    fromCxx: manager.currentInputSource())

if let current {
    print(String(current.localizedName), String(current.id))
}

var query = macime.InputSourceQuery()
query.enabled = .enabled
manager.inputSources(query).forEach { source in
    print(String(source.id))
}
```

Convert `std::string` explicitly with `String(...)` or `std.string(...)`, and
convert `std::optional` with `Optional(fromCxx:)`. The example uses `forEach`
because Swift `for-in` can introduce an unnecessary C++ container copy.

For toolchain details, see Swift's official
[C++ interoperability guide](https://www.swift.org/documentation/cxx-interop/)
and
[mixed Swift/C++ package setup](https://www.swift.org/documentation/cxx-interop/project-build-setup/).

## CLI

Inspect sources:

```bash
macime list
macime list --all
macime list --enabled --selectable --type mode
macime list --language ja --json
macime current
macime info com.apple.inputmethod.Kotoeri.RomajiTyping.Japanese
macime doctor
```

Select a source reliably:

```bash
macime select \
  com.apple.inputmethod.Kotoeri.RomajiTyping.Japanese \
  --verbose
```

Prime with ABC and leave time to focus a text field before selecting Japanese:

```bash
macime select \
  com.apple.inputmethod.Kotoeri.RomajiTyping.Japanese \
  --from com.apple.keylayout.ABC \
  --focus-delay-ms 2000 \
  --from-delay-ms 3000 \
  --verbose
```

Repair a state where TIS reports Japanese but typing remains English:

```bash
macime repair --focus-delay-ms 2000 --verbose
```

Other operations:

```bash
macime select-language ja
macime enable INPUT_SOURCE_ID
macime disable INPUT_SOURCE_ID
macime watch
macime watch --timeout-ms 10000 --json
macime doctor --json
```

`watch --timeout-ms` continues emitting changes until the overall timeout;
`--once` exits after the first change. JSON watch output uses one object per
line.

Selection options include `--attempts`, `--retry-delay-ms`,
`--cycle-delay-ms`, `--send-timeout-ms`, `--reply-timeout-ms`,
`--force-cycle`, and `--enable-if-needed`.

Every command accepts `--json`. Exit codes are:

| Code | Meaning |
|---:|---|
| 0 | Success |
| 2 | Argument Parser usage failure |
| 3 | Required private API unavailable |
| 4 | Source missing, invalid, or disabled |
| 5 | Focus, transport, TSM, or other operation failure |
| 7 | Watch timeout |

Selection and repair still require manual verification by typing into the
focused text field. A successful protocol reply cannot prove which controller
will process a future keyboard event.

## Development

Run all non-mutating checks from the repository root:

```bash
swift build
swift test
.build/debug/MacIMEKitCDeterministicTests
swift build -c release --product macime
```

The deterministic C executable invokes the public selection and repair APIs
through an injected focus/message transport. It reads the current source as a
validated opaque test value but never sends a live TSM selection message or
modifies input-source state. The C, C++23, and Swift consumer-smoke targets
verify imports for all three supported client languages.

Automated tests deliberately do not perform live selection, repair, enable, or
disable operations.

## Compatibility and security

Private protocol names and behavior are implementation details of macOS. Check
`MacIMEGetRuntimeCapabilities` or `macime doctor` before relying on selection.
Missing symbols, missing TSM ports, serialization failures, timeouts, rejected
replies, focus races, cycle-source failures, and reported-source mismatches are
returned as distinct errors.

Do not use MacIMEKit in a sandboxed application, a Mac App Store submission, or
software that requires only documented Apple APIs. Review each macOS update
before shipping the private protocol to end users.

## License

MacIMEKit is available under the [MIT License](LICENSE).
