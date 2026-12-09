#pragma once
#include <string>
void InstallChatNotice();
// A line in the native local chat history (no send, no network action), with
// its own prefix ("Trajet : ", "Metamob : "); same text within 2 s is shown
// once. Does nothing until InstallChatNotice has completed.
void PostChatNotice(const std::string& text);
