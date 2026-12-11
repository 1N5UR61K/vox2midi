#pragma once

// Windows has no built-in virtual MIDI ports. When Tobias Erichsen's virtualMIDI
// driver is installed (it ships with loopMIDI, which is free), this creates a
// port other apps see as a MIDI *input*, like the "Vox2Midi Out" port on macOS
// and Linux. The driver DLL is loaded at runtime, so without it nothing happens.

#include <juce_audio_basics/juce_audio_basics.h>

namespace v2m
{

class WinVirtualMidiPort
{
public:
    explicit WinVirtualMidiPort (const juce::String& portName);
    ~WinVirtualMidiPort();

    bool isOpen() const noexcept { return port != nullptr; }

    // One complete MIDI message per driver call. Safe to call from the audio thread.
    void send (const juce::MidiBuffer&);

private:
    void* dll = nullptr;
    void* closePort = nullptr;
    void* sendData = nullptr;
    void* port = nullptr;

    JUCE_DECLARE_NON_COPYABLE (WinVirtualMidiPort)
};

} // namespace v2m
