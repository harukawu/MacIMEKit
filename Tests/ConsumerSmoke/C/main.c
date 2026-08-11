#include <MacIMEKitC.h>

#include <stdio.h>

int main(void) {
    const MacIMESelectionOptions options = MacIMEDefaultSelectionOptions();
    const MacIMERuntimeCapabilities capabilities =
        MacIMEGetRuntimeCapabilities();
    printf("attempts=%u available=%d status=%s\n", options.attempts,
           capabilities.reliableSelectionAvailable,
           MacIMEStatusString(noErr));
    return options.attempts == 6 ? 0 : 1;
}
