/**
 * @file IMEManager.cpp
 *
 * Converts Carbon's borrowed Core Foundation objects into owned C++ records,
 * delegates reliable selection to MacIMEKitC, and contains every exception so
 * no C++ exception crosses into a Swift caller.
 */

#include "IMEManager.hpp"

#include <MacIMEKitC.h>

#include <Carbon/Carbon.h>
#include <CoreFoundation/CoreFoundation.h>

#include <algorithm>
#include <cctype>
#include <climits>
#include <exception>
#include <utility>

namespace macime {
namespace {

/** Copies a CFString into an independently owned UTF-8 std::string. */
std::string copyUTF8(CFStringRef value) {
    if (value == nullptr) {
        return {};
    }
    const CFIndex length = CFStringGetLength(value);
    const CFIndex capacity =
        CFStringGetMaximumSizeForEncoding(length, kCFStringEncodingUTF8) + 1;
    std::string output(static_cast<std::size_t>(capacity), '\0');
    if (!CFStringGetCString(value, output.data(), capacity,
                            kCFStringEncodingUTF8)) {
        return {};
    }
    output.resize(std::char_traits<char>::length(output.c_str()));
    return output;
}

CFStringRef stringProperty(TISInputSourceRef source, CFStringRef key) {
    if (source == nullptr) {
        return nullptr;
    }
    const void *value = TISGetInputSourceProperty(source, key);
    return value != nullptr && CFGetTypeID(value) == CFStringGetTypeID()
               ? static_cast<CFStringRef>(value)
               : nullptr;
}

bool booleanProperty(TISInputSourceRef source, CFStringRef key) {
    if (source == nullptr) {
        return false;
    }
    const void *value = TISGetInputSourceProperty(source, key);
    return value != nullptr && CFGetTypeID(value) == CFBooleanGetTypeID() &&
           CFBooleanGetValue(static_cast<CFBooleanRef>(value));
}

InputSourceKind sourceKind(CFStringRef type) {
    if (type == nullptr) {
        return InputSourceKind::unknown;
    }
    if (CFEqual(type, kTISTypeKeyboardLayout)) {
        return InputSourceKind::keyboardLayout;
    }
    if (CFEqual(type, kTISTypeKeyboardInputMethodWithoutModes) ||
        CFEqual(type, kTISTypeKeyboardInputMethodModeEnabled)) {
        return InputSourceKind::inputMethod;
    }
    if (CFEqual(type, kTISTypeKeyboardInputMode)) {
        return InputSourceKind::inputMethodMode;
    }
    return InputSourceKind::unknown;
}

InputSource convertInputSource(TISInputSourceRef source) {
    InputSource result;
    const CFStringRef category =
        stringProperty(source, kTISPropertyInputSourceCategory);
    const CFStringRef type =
        stringProperty(source, kTISPropertyInputSourceType);
    result.id = copyUTF8(stringProperty(source, kTISPropertyInputSourceID));
    result.bundleID = copyUTF8(stringProperty(source, kTISPropertyBundleID));
    result.inputModeID =
        copyUTF8(stringProperty(source, kTISPropertyInputModeID));
    result.localizedName =
        copyUTF8(stringProperty(source, kTISPropertyLocalizedName));
    result.category = copyUTF8(category);
    result.type = copyUTF8(type);
    result.kind = sourceKind(type);
    result.enabled =
        booleanProperty(source, kTISPropertyInputSourceIsEnabled);
    result.selected =
        booleanProperty(source, kTISPropertyInputSourceIsSelected);
    result.asciiCapable =
        booleanProperty(source, kTISPropertyInputSourceIsASCIICapable);
    result.enableCapable =
        booleanProperty(source, kTISPropertyInputSourceIsEnableCapable);
    result.selectCapable =
        booleanProperty(source, kTISPropertyInputSourceIsSelectCapable);

    const void *languagesValue =
        TISGetInputSourceProperty(source, kTISPropertyInputSourceLanguages);
    if (languagesValue != nullptr &&
        CFGetTypeID(languagesValue) == CFArrayGetTypeID()) {
        const auto languages = static_cast<CFArrayRef>(languagesValue);
        for (CFIndex index = 0; index < CFArrayGetCount(languages); ++index) {
            const void *value = CFArrayGetValueAtIndex(languages, index);
            if (value != nullptr &&
                CFGetTypeID(value) == CFStringGetTypeID()) {
                result.languages.push_back(
                    copyUTF8(static_cast<CFStringRef>(value)));
            }
        }
    }

    const void *iconValue =
        TISGetInputSourceProperty(source, kTISPropertyIconImageURL);
    if (iconValue != nullptr && CFGetTypeID(iconValue) == CFURLGetTypeID()) {
        result.iconURL = copyUTF8(
            CFURLGetString(static_cast<CFURLRef>(iconValue)));
    }
    return result;
}

/** Matches language tags exactly or by a shared base-language component. */
bool equalsIgnoringCase(const std::string &left, const std::string &right) {
    return left.size() == right.size() &&
           std::equal(left.begin(), left.end(), right.begin(),
                      [](unsigned char lhs, unsigned char rhs) {
                          return std::tolower(lhs) == std::tolower(rhs);
                      });
}

bool languageMatches(const std::vector<std::string> &languages,
                     const std::string &requested) {
    if (requested.empty()) {
        return true;
    }
    return std::any_of(languages.begin(), languages.end(),
                       [&](const std::string &language) {
                           if (equalsIgnoringCase(language, requested)) {
                               return true;
                           }
                           const std::size_t shorter =
                               std::min(language.size(), requested.size());
                           return shorter > 0 &&
                                  (language.size() == shorter ||
                                   language[shorter] == '-') &&
                                  (requested.size() == shorter ||
                                   requested[shorter] == '-') &&
                                  equalsIgnoringCase(
                                      language.substr(0, shorter),
                                      requested.substr(0, shorter));
                       });
}

bool matches(const InputSource &source, const InputSourceQuery &query) {
    if (query.enabled == EnabledFilter::enabled && !source.enabled) return false;
    if (query.enabled == EnabledFilter::disabled && source.enabled) return false;
    if (query.asciiCapable == MatchFilter::yes && !source.asciiCapable)
        return false;
    if (query.asciiCapable == MatchFilter::no && source.asciiCapable)
        return false;
    if (query.selectableOnly && !source.selectCapable) return false;
    if (query.kind != InputSourceKind::unknown && source.kind != query.kind)
        return false;
    if (!query.bundleID.empty() && source.bundleID != query.bundleID)
        return false;
    return languageMatches(source.languages, query.language);
}

TISInputSourceRef copySourceByID(const std::string &identifier) {
    CFStringRef sourceID = CFStringCreateWithCString(
        kCFAllocatorDefault, identifier.c_str(), kCFStringEncodingUTF8);
    if (sourceID == nullptr) return nullptr;
    const void *keys[] = {kTISPropertyInputSourceID};
    const void *values[] = {sourceID};
    CFDictionaryRef filter = CFDictionaryCreate(
        kCFAllocatorDefault, keys, values, 1,
        &kCFTypeDictionaryKeyCallBacks,
        &kCFTypeDictionaryValueCallBacks);
    CFRelease(sourceID);
    if (filter == nullptr) return nullptr;
    CFArrayRef sources = TISCreateInputSourceList(filter, true);
    CFRelease(filter);
    if (sources == nullptr) return nullptr;
    TISInputSourceRef result = nullptr;
    if (CFArrayGetCount(sources) > 0) {
        result = static_cast<TISInputSourceRef>(
            const_cast<void *>(CFArrayGetValueAtIndex(sources, 0)));
        CFRetain(result);
    }
    CFRelease(sources);
    return result;
}

/** Maps low-level OSStatus values to the stable high-level error taxonomy. */
ErrorCode mapError(OSStatus status) {
    switch (status) {
        case noErr: return ErrorCode::none;
        case kMacIMEErrorInvalidInputSource: return ErrorCode::sourceInvalid;
        case kMacIMEErrorInputSourceDisabled: return ErrorCode::sourceDisabled;
        case kMacIMEErrorPrivateAPIUnavailable:
            return ErrorCode::privateAPIUnavailable;
        case kMacIMEErrorNoKeyFocusProcess:
            return ErrorCode::focusUnavailable;
        case kMacIMEErrorNoTSMPort:
        case kMacIMEErrorSerialization:
        case kMacIMEErrorInvalidReply:
        case kMacIMEErrorTransport:
            return ErrorCode::transportFailure;
        case kMacIMEErrorTSMRejected: return ErrorCode::tsmRejected;
        case kMacIMEErrorFocusChanged: return ErrorCode::focusChanged;
        case kMacIMEErrorNoCycleSource: return ErrorCode::noCycleSource;
        case kMacIMEErrorReportedSourceMismatch:
            return ErrorCode::reportedSourceMismatch;
        case kMacIMEErrorTimedOut: return ErrorCode::timedOut;
        case kMacIMEErrorInternal: return ErrorCode::internalFailure;
        default: return ErrorCode::systemFailure;
    }
}

SelectionStage mapStage(MacIMESelectionStage stage) {
    return static_cast<SelectionStage>(stage);
}

MacIMESelectionOptions convertOptions(const SelectionOptions &options) {
    MacIMESelectionOptions output = MacIMEDefaultSelectionOptions();
    output.attempts = options.attempts;
    output.retryDelayMilliseconds = options.retryDelayMilliseconds;
    output.cycleDelayMilliseconds = options.cycleDelayMilliseconds;
    output.sendTimeoutMilliseconds = options.sendTimeoutMilliseconds;
    output.replyTimeoutMilliseconds = options.replyTimeoutMilliseconds;
    output.forceCycle = options.forceCycle;
    return output;
}

SelectionResult convertResult(const MacIMESelectionResult &input,
                              std::string sourceID) {
    SelectionResult result;
    result.success = input.status == noErr;
    result.error = mapError(input.status);
    result.stage = mapStage(input.stage);
    result.status = input.status;
    result.transportStatus = input.transportStatus;
    result.tsmStatus = input.tsmStatus;
    result.focusPIDBefore = input.focusPIDBefore;
    result.focusPIDAfter = input.focusPIDAfter;
    result.attemptsUsed = input.attemptsUsed;
    result.usedCycle = input.usedCycle;
    result.reportedSourceMatches = input.reportedSourceMatches;
    result.message = MacIMEStatusString(input.status);
    result.sourceID = std::move(sourceID);
    return result;
}

OperationResult operationResult(OSStatus status) {
    OperationResult result;
    result.success = status == noErr;
    result.error = mapError(status);
    result.status = status;
    result.message = status == noErr ? "success" : MacIMEStatusString(status);
    return result;
}

struct NotificationState {
    bool changed = false;
    ChangeKind kind = ChangeKind::none;
};

void notificationCallback(CFNotificationCenterRef,
                          void *observer,
                          CFNotificationName name,
                          const void *,
                          CFDictionaryRef) {
    auto *state = static_cast<NotificationState *>(observer);
    state->changed = true;
    if (CFEqual(name, kTISNotifySelectedKeyboardInputSourceChanged)) {
        state->kind = ChangeKind::selectedInputSource;
    } else if (CFEqual(name, kTISNotifyEnabledKeyboardInputSourcesChanged)) {
        state->kind = ChangeKind::enabledInputSources;
    }
    CFRunLoopStop(CFRunLoopGetCurrent());
}

}  // namespace

/** The static object satisfies SWIFT_IMMORTAL_REFERENCE lifetime semantics. */
IMEManager &IMEManager::shared() noexcept {
    static IMEManager manager;
    return manager;
}

RuntimeDiagnostics IMEManager::runtimeDiagnostics() const noexcept {
    try {
        const MacIMERuntimeCapabilities capabilities =
            MacIMEGetRuntimeCapabilities();
        RuntimeDiagnostics result;
        result.reliableSelectionAvailable =
            capabilities.reliableSelectionAvailable;
        result.hasKeyFocusProcessAPI = capabilities.hasKeyFocusProcessAPI;
        result.hasPerProcessMessagePortAPI =
            capabilities.hasPerProcessMessagePortAPI;
        result.hasFlattenInputSourceAPI =
            capabilities.hasFlattenInputSourceAPI;
        pid_t pid = 0;
        result.focusStatus = MacIMEGetKeyFocusProcessID(&pid);
        result.keyFocusPID = pid;
        result.message = result.reliableSelectionAvailable
                             ? "reliable selection private APIs are available"
                             : "one or more reliable selection private APIs are missing";
        return result;
    } catch (...) {
        RuntimeDiagnostics result;
        result.message = "unexpected C++ failure while collecting diagnostics";
        return result;
    }
}

std::vector<InputSource>
IMEManager::inputSources(const InputSourceQuery &query) const noexcept {
    try {
        std::vector<InputSource> result;
        CFArrayRef sources =
            TISCreateInputSourceList(nullptr, query.includeAllInstalled);
        if (sources == nullptr) return result;
        const CFIndex count = CFArrayGetCount(sources);
        result.reserve(static_cast<std::size_t>(count));
        for (CFIndex index = 0; index < count; ++index) {
            auto source = static_cast<TISInputSourceRef>(
                const_cast<void *>(CFArrayGetValueAtIndex(sources, index)));
            CFStringRef category =
                stringProperty(source, kTISPropertyInputSourceCategory);
            if (category == nullptr ||
                !CFEqual(category, kTISCategoryKeyboardInputSource)) {
                continue;
            }
            InputSource converted = convertInputSource(source);
            if (matches(converted, query)) {
                result.push_back(std::move(converted));
            }
        }
        CFRelease(sources);
        std::sort(result.begin(), result.end(),
                  [](const InputSource &left, const InputSource &right) {
                      if (left.localizedName != right.localizedName)
                          return left.localizedName < right.localizedName;
                      return left.id < right.id;
                  });
        return result;
    } catch (...) {
        return {};
    }
}

std::optional<InputSource>
IMEManager::inputSource(const std::string &identifier) const noexcept {
    try {
        TISInputSourceRef source = copySourceByID(identifier);
        if (source == nullptr) return std::nullopt;
        InputSource result = convertInputSource(source);
        CFRelease(source);
        return result;
    } catch (...) {
        return std::nullopt;
    }
}

std::optional<InputSource> IMEManager::currentInputSource() const noexcept {
    try {
        TISInputSourceRef source = TISCopyCurrentKeyboardInputSource();
        if (source == nullptr) return std::nullopt;
        InputSource result = convertInputSource(source);
        CFRelease(source);
        return result;
    } catch (...) {
        return std::nullopt;
    }
}

std::optional<InputSource>
IMEManager::currentASCIICapableInputSource() const noexcept {
    try {
        TISInputSourceRef source =
            TISCopyCurrentASCIICapableKeyboardInputSource();
        if (source == nullptr) return std::nullopt;
        InputSource result = convertInputSource(source);
        CFRelease(source);
        return result;
    } catch (...) {
        return std::nullopt;
    }
}

std::optional<InputSource>
IMEManager::inputSourceForLanguage(const std::string &language) const noexcept {
    try {
        CFStringRef value = CFStringCreateWithCString(
            kCFAllocatorDefault, language.c_str(), kCFStringEncodingUTF8);
        if (value == nullptr) return std::nullopt;
        TISInputSourceRef source = TISCopyInputSourceForLanguage(value);
        CFRelease(value);
        if (source == nullptr) return std::nullopt;
        InputSource result = convertInputSource(source);
        CFRelease(source);
        return result;
    } catch (...) {
        return std::nullopt;
    }
}

SelectionResult IMEManager::select(
    const std::string &identifier,
    const SelectionOptions &options) const noexcept {
    try {
        TISInputSourceRef source = copySourceByID(identifier);
        if (source == nullptr) {
            SelectionResult result;
            result.error = ErrorCode::sourceNotFound;
            result.status = kMacIMEErrorInvalidInputSource;
            result.message = "input source not found";
            result.sourceID = identifier;
            return result;
        }
        if (!booleanProperty(source, kTISPropertyInputSourceIsEnabled) &&
            options.enableIfNeeded) {
            const OSStatus enableStatus = TISEnableInputSource(source);
            if (enableStatus != noErr) {
                SelectionResult result;
                result.error = ErrorCode::sourceDisabled;
                result.status = enableStatus;
                result.message = "could not enable input source";
                result.sourceID = identifier;
                CFRelease(source);
                return result;
            }
        }
        const MacIMESelectionOptions cOptions = convertOptions(options);
        const MacIMESelectionResult cResult =
            MacIMESelectInputSourceWithOptions(source, &cOptions);
        CFRelease(source);
        return convertResult(cResult, identifier);
    } catch (...) {
        SelectionResult result;
        result.error = ErrorCode::internalFailure;
        result.status = kMacIMEErrorInternal;
        result.message = "unexpected C++ failure during selection";
        result.sourceID = identifier;
        return result;
    }
}

SelectionResult IMEManager::select(
    const InputSource &source,
    const SelectionOptions &options) const noexcept {
    return select(source.id, options);
}

SelectionResult IMEManager::selectForLanguage(
    const std::string &language,
    const SelectionOptions &options) const noexcept {
    const auto source = inputSourceForLanguage(language);
    if (!source) {
        SelectionResult result;
        result.error = ErrorCode::sourceNotFound;
        result.status = kMacIMEErrorInvalidInputSource;
        result.message = "no input source found for language";
        return result;
    }
    return select(source->id, options);
}

SelectionResult IMEManager::repairCurrentInputSource(
    const SelectionOptions &options) const noexcept {
    try {
        const auto current = currentInputSource();
        const std::string identifier = current ? current->id : std::string{};
        const MacIMESelectionOptions cOptions = convertOptions(options);
        return convertResult(
            MacIMERepairCurrentInputSourceWithOptions(&cOptions), identifier);
    } catch (...) {
        SelectionResult result;
        result.error = ErrorCode::internalFailure;
        result.status = kMacIMEErrorInternal;
        result.message = "unexpected C++ failure during repair";
        return result;
    }
}

OperationResult IMEManager::enable(
    const std::string &identifier) const noexcept {
    try {
        TISInputSourceRef source = copySourceByID(identifier);
        if (source == nullptr) {
            OperationResult result;
            result.error = ErrorCode::sourceNotFound;
            result.status = kMacIMEErrorInvalidInputSource;
            result.message = "input source not found";
            return result;
        }
        const OSStatus status = TISEnableInputSource(source);
        CFRelease(source);
        return operationResult(status);
    } catch (...) {
        OperationResult result;
        result.error = ErrorCode::internalFailure;
        result.status = kMacIMEErrorInternal;
        result.message = "unexpected C++ failure while enabling source";
        return result;
    }
}

OperationResult IMEManager::disable(
    const std::string &identifier) const noexcept {
    try {
        TISInputSourceRef source = copySourceByID(identifier);
        if (source == nullptr) {
            OperationResult result;
            result.error = ErrorCode::sourceNotFound;
            result.status = kMacIMEErrorInvalidInputSource;
            result.message = "input source not found";
            return result;
        }
        const OSStatus status = TISDisableInputSource(source);
        CFRelease(source);
        return operationResult(status);
    } catch (...) {
        OperationResult result;
        result.error = ErrorCode::internalFailure;
        result.status = kMacIMEErrorInternal;
        result.message = "unexpected C++ failure while disabling source";
        return result;
    }
}

InputSourceChange IMEManager::waitForChange(
    std::uint32_t timeoutMilliseconds) const noexcept {
    try {
        NotificationState state;
        CFNotificationCenterRef center =
            CFNotificationCenterGetDistributedCenter();
        CFNotificationCenterAddObserver(
            center, &state, notificationCallback,
            kTISNotifySelectedKeyboardInputSourceChanged, nullptr,
            CFNotificationSuspensionBehaviorDeliverImmediately);
        CFNotificationCenterAddObserver(
            center, &state, notificationCallback,
            kTISNotifyEnabledKeyboardInputSourcesChanged, nullptr,
            CFNotificationSuspensionBehaviorDeliverImmediately);

        const CFTimeInterval timeout = timeoutMilliseconds == 0
                                           ? 1.0e20
                                           : timeoutMilliseconds / 1000.0;
        const CFAbsoluteTime deadline = CFAbsoluteTimeGetCurrent() + timeout;
        while (!state.changed) {
            const CFTimeInterval remaining =
                deadline - CFAbsoluteTimeGetCurrent();
            if (remaining <= 0) break;
            CFRunLoopRunInMode(kCFRunLoopDefaultMode,
                               std::min(remaining, 0.25), true);
        }

        CFNotificationCenterRemoveObserver(
            center, &state, kTISNotifySelectedKeyboardInputSourceChanged,
            nullptr);
        CFNotificationCenterRemoveObserver(
            center, &state, kTISNotifyEnabledKeyboardInputSourcesChanged,
            nullptr);

        InputSourceChange result;
        if (!state.changed) {
            result.outcome = WaitOutcome::timedOut;
            result.operation.success = false;
            result.operation.error = ErrorCode::timedOut;
            result.operation.status = kMacIMEErrorTimedOut;
            result.operation.message = "wait timed out";
            return result;
        }
        result.outcome = WaitOutcome::changed;
        result.kind = state.kind;
        result.operation.success = true;
        result.operation.error = ErrorCode::none;
        result.operation.message = "input source state changed";
        const auto current = currentInputSource();
        if (current) {
            result.hasCurrentInputSource = true;
            result.currentInputSource = *current;
        }
        return result;
    } catch (...) {
        InputSourceChange result;
        result.outcome = WaitOutcome::failed;
        result.operation.error = ErrorCode::internalFailure;
        result.operation.status = kMacIMEErrorInternal;
        result.operation.message = "unexpected C++ failure while waiting";
        return result;
    }
}

}  // namespace macime
