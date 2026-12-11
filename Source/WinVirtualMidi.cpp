#include "WinVirtualMidi.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
#endif

namespace v2m
{

#if JUCE_WINDOWS

namespace
{
    // teVirtualMIDI API. TX = data this app sends, which other apps receive.
    constexpr DWORD kParseRx = 1, kInstantiateTxOnly = 8;

    using CreatePortFn = void* (CALLBACK*) (LPCWSTR, void*, DWORD_PTR, DWORD, DWORD);
    using ClosePortFn  = void  (CALLBACK*) (void*);
    using SendDataFn   = BOOL  (CALLBACK*) (void*, LPBYTE, DWORD);
}

WinVirtualMidiPort::WinVirtualMidiPort (const juce::String& portName)
{
    auto module = LoadLibraryW (L"teVirtualMIDI64.dll");
    if (module == nullptr)
        return;

    dll = module;
    auto create = (CreatePortFn) GetProcAddress (module, "virtualMIDICreatePortEx2");
    closePort   = (void*) GetProcAddress (module, "virtualMIDIClosePort");
    sendData    = (void*) GetProcAddress (module, "virtualMIDISendData");

    if (create != nullptr && closePort != nullptr && sendData != nullptr)
        port = create (portName.toWideCharPointer(), nullptr, 0, 0, kParseRx | kInstantiateTxOnly);
}

WinVirtualMidiPort::~WinVirtualMidiPort()
{
    if (port != nullptr)
        ((ClosePortFn) closePort) (port);
    if (dll != nullptr)
        FreeLibrary ((HMODULE) dll);
}

void WinVirtualMidiPort::send (const juce::MidiBuffer& buffer)
{
    if (port == nullptr)
        return;

    auto sendFn = (SendDataFn) sendData;
    for (const auto metadata : buffer)
    {
        const auto msg = metadata.getMessage();
        if (! msg.isSysEx())
            sendFn (port, const_cast<juce::uint8*> (msg.getRawData()), (DWORD) msg.getRawDataSize());
    }
}

#else

WinVirtualMidiPort::WinVirtualMidiPort (const juce::String&) {}
WinVirtualMidiPort::~WinVirtualMidiPort() = default;
void WinVirtualMidiPort::send (const juce::MidiBuffer&) {}

#endif

} // namespace v2m
