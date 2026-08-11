#ifndef MAC_IME_KIT_IME_MANAGER_HPP
#define MAC_IME_KIT_IME_MANAGER_HPP

#include <swift/bridging>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace macime {

/// Broad Carbon keyboard-source categories exposed by MacIMEKit.
enum class InputSourceKind : std::uint8_t {
    /// No kind filter, or a source type MacIMEKit does not recognize.
    unknown = 0,
    /// A hardware-independent keyboard layout such as ABC.
    keyboardLayout = 1,
    /// A keyboard input method represented without an individual mode.
    inputMethod = 2,
    /// An individual mode supplied by an input method, such as Hiragana.
    inputMethodMode = 3,
};

/// Three-state filter used for Boolean input-source properties.
enum class MatchFilter : std::uint8_t {
    /// Do not filter on the property.
    any = 0,
    /// Require the property to be true.
    yes = 1,
    /// Require the property to be false.
    no = 2,
};

/// Filter for the enabled state of installed input sources.
enum class EnabledFilter : std::uint8_t {
    /// Include both enabled and disabled sources.
    any = 0,
    /// Include only sources currently enabled in System Settings.
    enabled = 1,
    /// Include only installed but disabled sources.
    disabled = 2,
};

/// Stable high-level error classes independent of raw OSStatus values.
enum class ErrorCode : std::uint8_t {
    /// The operation completed successfully.
    none = 0,
    /// No installed input source has the requested identifier or language.
    sourceNotFound = 1,
    /// The source is not a selectable keyboard input source.
    sourceInvalid = 2,
    /// The source is disabled and enable-if-needed was not requested.
    sourceDisabled = 3,
    /// A private function required by reliable selection is unavailable.
    privateAPIUnavailable = 4,
    /// The process that owns key focus could not be identified.
    focusUnavailable = 5,
    /// Request construction, port connection, send, or reply decoding failed.
    transportFailure = 6,
    /// The foreground Text Services Manager returned a nonzero status.
    tsmRejected = 7,
    /// Keyboard focus moved between request construction and reply handling.
    focusChanged = 8,
    /// No distinct source was available for the required repair cycle.
    noCycleSource = 9,
    /// The globally reported source did not match the target afterward.
    reportedSourceMismatch = 10,
    /// A public Carbon operation returned an unclassified failure.
    systemFailure = 11,
    /// A blocking notification wait reached its deadline.
    timedOut = 12,
    /// MacIMEKit caught an unexpected internal C++ failure.
    internalFailure = 13,
};

/// Progress marker identifying the final stage reached by selection.
enum class SelectionStage : std::uint8_t {
    /// No stage has begun.
    none = 0,
    /// Validate options and target properties.
    validate = 1,
    /// Resolve private protocol entry points.
    resolvePrivateAPI = 2,
    /// Find a distinct ASCII-capable cycle source.
    findCycleSource = 3,
    /// Activate the intermediate cycle source.
    cycle = 4,
    /// Resolve the key-focus process.
    resolveFocus = 5,
    /// Flatten the TIS source for cross-process transport.
    flattenSource = 6,
    /// Serialize the private property-list request.
    serializeRequest = 7,
    /// Connect to the focused process's TSM port.
    connectTSMPort = 8,
    /// Send the request and wait for its reply.
    sendRequest = 9,
    /// Decode the foreground TSM reply.
    decodeReply = 10,
    /// Evaluate the TSM activation result.
    tsmActivation = 11,
    /// Verify that keyboard focus did not move.
    verifyFocus = 12,
    /// Compare TIS's reported source with the target.
    verifyReportedSource = 13,
    /// All observable transaction stages succeeded.
    complete = 14,
};

/// Carbon distributed-notification categories observed by waitForChange().
enum class ChangeKind : std::uint8_t {
    /// No notification was delivered.
    none = 0,
    /// The selected keyboard input source changed.
    selectedInputSource = 1,
    /// The set of enabled keyboard input sources changed.
    enabledInputSources = 2,
};

/// Outcome of a blocking input-source notification wait.
enum class WaitOutcome : std::uint8_t {
    /// A selected-source or enabled-sources notification was delivered.
    changed = 0,
    /// The requested timeout elapsed without a matching notification.
    timedOut = 1,
    /// Observer setup or event processing failed.
    failed = 2,
};

/// Owned snapshot of a Carbon TISInputSourceRef and its useful properties.
///
/// The record contains no borrowed Core Foundation references. Its strings and
/// language vector remain valid independently of the source list used to create
/// it, which also makes the value safe to consume through Swift C++ interop.
struct SWIFT_SELF_CONTAINED InputSource {
    /// Stable kTISPropertyInputSourceID value used for lookup and selection.
    std::string id;
    /// Bundle identifier of the layout or input-method provider.
    std::string bundleID;
    /// Input-mode identifier, empty for sources that do not represent a mode.
    std::string inputModeID;
    /// User-facing name localized by macOS.
    std::string localizedName;
    /// Raw kTISPropertyInputSourceCategory string.
    std::string category;
    /// Raw kTISPropertyInputSourceType string.
    std::string type;
    /// Icon URL string, which can be relative to the provider bundle.
    std::string iconURL;
    /// BCP-47-like language identifiers declared by the source.
    std::vector<std::string> languages;
    /// Normalized high-level source kind.
    InputSourceKind kind = InputSourceKind::unknown;
    /// Whether the source is currently enabled.
    bool enabled = false;
    /// Whether TIS currently marks the source selected.
    bool selected = false;
    /// Whether the source can produce ASCII input.
    bool asciiCapable = false;
    /// Whether TISEnableInputSource/TISDisableInputSource can modify it.
    bool enableCapable = false;
    /// Whether the source can be passed to a selection API.
    bool selectCapable = false;
};

/// Query applied to installed keyboard input sources.
///
/// Empty language and bundleID strings disable those filters. A kind of
/// InputSourceKind::unknown means any recognized keyboard kind.
struct SWIFT_SELF_CONTAINED InputSourceQuery {
    /// Ask Carbon to include installed sources that are currently disabled.
    bool includeAllInstalled = false;
    /// Enabled-state filter.
    EnabledFilter enabled = EnabledFilter::any;
    /// ASCII-capability filter.
    MatchFilter asciiCapable = MatchFilter::any;
    /// Require kTISPropertyInputSourceIsSelectCapable.
    bool selectableOnly = false;
    /// Source-kind filter; unknown disables kind filtering.
    InputSourceKind kind = InputSourceKind::unknown;
    /// Language tag to match exactly or by base-language component.
    std::string language;
    /// Exact provider bundle identifier to match.
    std::string bundleID;
};

/// Retry and timeout policy for a reliable selection transaction.
struct SWIFT_SELF_CONTAINED SelectionOptions {
    /// Maximum focus/transport attempts; must be greater than zero.
    std::uint32_t attempts = 6;
    /// Delay between failed attempts.
    std::uint32_t retryDelayMilliseconds = 50;
    /// Delay between intermediate ASCII and target activations.
    std::uint32_t cycleDelayMilliseconds = 100;
    /// CFMessagePort send timeout.
    std::uint32_t sendTimeoutMilliseconds = 500;
    /// Foreground TSM reply timeout.
    std::uint32_t replyTimeoutMilliseconds = 1500;
    /// Opt in to an ASCII/target cycle before selecting the requested source.
    ///
    /// Normal selection does not cycle merely because the target is already
    /// current. Set this for repair semantics, or call repairCurrentInputSource.
    bool forceCycle = false;
    /// Enable a disabled target before attempting selection.
    bool enableIfNeeded = false;
};

/// Result shared by enable, disable, and notification support operations.
struct SWIFT_SELF_CONTAINED OperationResult {
    /// True only when status is zero.
    bool success = false;
    /// Stable high-level error classification.
    ErrorCode error = ErrorCode::internalFailure;
    /// Raw OSStatus value returned by the underlying operation.
    std::int32_t status = 0;
    /// Human-readable, process-owned UTF-8 description.
    std::string message;
};

/// Detailed result of reliable selection or stale-state repair.
struct SWIFT_SELF_CONTAINED SelectionResult {
    /// True only after transport, focus, TSM, and reported-source checks pass.
    bool success = false;
    /// Stable high-level error classification.
    ErrorCode error = ErrorCode::internalFailure;
    /// Last transaction stage reached.
    SelectionStage stage = SelectionStage::none;
    /// Raw OSStatus or MacIMEKitC status.
    std::int32_t status = 0;
    /// Raw CFMessagePort status, or INT32_MIN if no request was sent.
    std::int32_t transportStatus = 0;
    /// Raw foreground TSM reply status, or INT32_MIN without a valid reply.
    std::int32_t tsmStatus = 0;
    /// Key-focus PID immediately before the final attempted request.
    std::int32_t focusPIDBefore = 0;
    /// Key-focus PID immediately after the final attempted request.
    std::int32_t focusPIDAfter = 0;
    /// Attempts used by the last activation leg.
    std::uint32_t attemptsUsed = 0;
    /// Whether an intermediate cycle source was activated.
    bool usedCycle = false;
    /// Whether TIS reported sourceID after the transaction.
    bool reportedSourceMatches = false;
    /// Human-readable status description.
    std::string message;
    /// Identifier requested, or repaired current identifier when available.
    std::string sourceID;
};

/// Read-only report describing reliable-selection runtime availability.
struct SWIFT_SELF_CONTAINED RuntimeDiagnostics {
    /// True only when every private entry point required by selection exists.
    bool reliableSelectionAvailable = false;
    /// Availability of CPSGetKeyFocusProcess.
    bool hasKeyFocusProcessAPI = false;
    /// Availability of CFMessagePortCreatePerProcessRemote.
    bool hasPerProcessMessagePortAPI = false;
    /// Availability of _CreateFlattenedInputSource.
    bool hasFlattenInputSourceAPI = false;
    /// Current key-focus process identifier, or zero when unavailable.
    std::int32_t keyFocusPID = 0;
    /// Raw status from the key-focus lookup.
    std::int32_t focusStatus = 0;
    /// Human-readable capability summary.
    std::string message;
};

/// Result of waiting for a selected/enabled input-source notification.
struct SWIFT_SELF_CONTAINED InputSourceChange {
    /// Whether a change arrived, the timeout elapsed, or observation failed.
    WaitOutcome outcome = WaitOutcome::failed;
    /// Notification category when outcome is WaitOutcome::changed.
    ChangeKind kind = ChangeKind::none;
    /// Whether currentInputSource contains a refreshed source snapshot.
    bool hasCurrentInputSource = false;
    /// Current source after the notification when available.
    InputSource currentInputSource;
    /// Diagnostic status for the wait operation.
    OperationResult operation;
};

/// Process-lifetime, thread-safe facade for macOS input-source management.
///
/// The singleton is annotated as an immortal reference so Swift imports it as
/// a reference type without attempting to copy, retain, or destroy it. Methods
/// never let a C++ exception cross the public ABI; failures are represented by
/// result values or empty std::optional values.
class SWIFT_IMMORTAL_REFERENCE IMEManager final {
public:
    /// Returns the process-lifetime manager singleton.
    static IMEManager &shared() noexcept;

    /// Returns private-symbol and current key-focus diagnostics without selecting.
    RuntimeDiagnostics runtimeDiagnostics() const noexcept;

    /// Returns owned snapshots of keyboard sources matching query.
    std::vector<InputSource>
    inputSources(const InputSourceQuery &query) const noexcept;

    /// Looks up an installed source by exact kTISPropertyInputSourceID.
    std::optional<InputSource>
    inputSource(const std::string &identifier) const noexcept;

    /// Returns the source currently reported by TIS.
    std::optional<InputSource> currentInputSource() const noexcept;

    /// Returns Carbon's current ASCII-capable source.
    std::optional<InputSource>
    currentASCIICapableInputSource() const noexcept;

    /// Returns Carbon's preferred input source for a language tag.
    std::optional<InputSource>
    inputSourceForLanguage(const std::string &language) const noexcept;

    /// Reliably selects the installed source identified by identifier.
    SelectionResult select(const std::string &identifier,
                           const SelectionOptions &options) const noexcept;

    /// Reliably selects source using its stable identifier.
    SelectionResult select(const InputSource &source,
                           const SelectionOptions &options) const noexcept;

    /// Resolves Carbon's preferred source for language and reliably selects it.
    SelectionResult
    selectForLanguage(const std::string &language,
                      const SelectionOptions &options) const noexcept;

    /// Repairs a stale focused-app controller for TIS's current source.
    SelectionResult
    repairCurrentInputSource(const SelectionOptions &options) const noexcept;

    /// Enables the installed source identified by identifier.
    OperationResult enable(const std::string &identifier) const noexcept;

    /// Disables the installed source identified by identifier.
    OperationResult disable(const std::string &identifier) const noexcept;

    /// Blocks for a Carbon selected/enabled-source distributed notification.
    ///
    /// A timeout of zero waits indefinitely. The returned source is refreshed
    /// after a notification rather than borrowed from notification user data.
    InputSourceChange
    waitForChange(std::uint32_t timeoutMilliseconds) const noexcept;

    IMEManager(const IMEManager &) = delete;
    IMEManager &operator=(const IMEManager &) = delete;

private:
    IMEManager() = default;
};

}  // namespace macime

#endif
