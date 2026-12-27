/// Main-loop bridge that lets the local web UI replace an active text draft.
#ifndef POCKETINK_UI_REMOTE_TEXT_INPUT_H
#define POCKETINK_UI_REMOTE_TEXT_INPUT_H

#include <stddef.h>

/// Registers one bounded C-string buffer. Re-registering the same owner updates
/// its buffer; a different owner replaces stale state from a previous screen.
bool remoteTextInputRegister(void *owner, char *buffer, size_t capacity);
void remoteTextInputUnregister(void *owner);
bool remoteTextInputActive();
size_t remoteTextInputCapacity();
/// Replaces the active draft after rejecting controls and oversized input.
bool remoteTextInputReplace(const char *text, size_t length);
/// Returns true once after the owner's draft was replaced and needs a redraw.
bool remoteTextInputTakeChanged(void *owner);

#endif
