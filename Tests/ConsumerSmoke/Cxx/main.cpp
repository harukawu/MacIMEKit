#include <MacIMEKit.h>

#include <iostream>

int main() {
    const auto diagnostics =
        macime::IMEManager::shared().runtimeDiagnostics();
    macime::InputSourceQuery query;
    query.enabled = macime::EnabledFilter::enabled;
    const auto sources = macime::IMEManager::shared().inputSources(query);
    std::cout << diagnostics.message << "\n"
              << "enabled keyboard sources: " << sources.size() << "\n";
    return 0;
}
