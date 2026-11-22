// StateLink: tells the grid macros on the Pi which kit / pack a plugin has loaded, and loads one by
// name when the Pi asks (a macro snapshot being recalled). Two ways, the same messages:
//
//   network  UDP. The plugin broadcasts to port 47140 when something loads and every 5 s, so the Pi
//            finds it on any network without knowing addresses; the Pi answers to the address it
//            heard from. Used whenever the SSP and the Pi are on the same network.
//   MIDI     SysEx over the plugin's MIDI in / out (the SSP's USB link to the Pi), for playing
//            without a network: F0 7D 53 53 50 <message> F7  (7D = non-commercial, "SSP").
//
// A message is one line of 7-bit text, fields separated by tabs:
//   ssp1 <verb> <plugin> <channel> <name>
//     plugin -> Pi   state    what is loaded now (name empty = nothing / test sounds)
//                    missing  a load asked for a name that is not on the card
//                    params   parameter values: id=value;id=value… (normalised 0..1; a ! before the
//                             id = a step parameter, which jumps instead of gliding). Sent when
//                             something changed (at most every 250 ms, only what changed), in full
//                             with the network heartbeat and when asked.
//     Pi -> plugin   load     load this name (plugin and channel must match; channel * = any)
//                    set      set parameters: id=value;… (normalised)
//                    query    plugin * and channel * = everyone: answer with a state and params
//   channel is the plugin's MIDI channel (0 = omni): two instances of one plugin are told apart by it.
//   names are percent-encoded (%XX) for tab, %, and bytes outside 0x20-0x7E.
//
// Same file in Surge (kette repo) and Hypha (schwarm repo).
#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_core/juce_core.h>

#include <atomic>
#include <functional>
#include <map>
#include <mutex>
#include <thread>

class StateLink {
public:
    static constexpr int kPiPort = 47140;

    struct Hooks {
        std::function<juce::String()> current;            // folder name of what is loaded ("" = none)
        std::function<bool(const juce::String&)> load;    // load a name; false = no such folder
        std::function<int()> channel;                     // the plugin's MIDI channel (0 = omni)
        std::function<void(const juce::MidiMessage&)> sendMidi;  // MIDI out, if connected (may drop)
        juce::AudioProcessor* processor = nullptr;        // its parameters go with the snapshot
        juce::StringArray skip;                           // parameter id prefixes left out (triggers)
    };

    StateLink(juce::String plugin, Hooks hooks);
    ~StateLink();

    // Something was loaded (or failed to): tell the Pi on both ways.
    void announce();

    // Stops listening (the destructor does it too). After this no hook is called from the link's
    // own thread; announce() still works until the object is gone.
    void stop();

    // From the plugin's MIDI input (any thread). True when it was one of our SysEx messages.
    bool handleMidi(const juce::MidiMessage& m);

    static juce::String encodeName(const juce::String& name);
    static juce::String decodeName(const juce::String& text);

private:
    enum Via { NET, MIDI };
    juce::String message(const char* verb, const juce::String& name) const;
    void sendNet(const juce::String& text, const juce::String& host, int port);
    void sendSysex(const juce::String& text);
    void received(const juce::String& text, Via via, const juce::String& host, int port);
    void run();
    // "id=v;…": all parameters, or only those changed since they were last sent (and marks them sent)
    juce::String paramsText(bool all);
    void applyParams(const juce::String& list);
    bool skipped(const juce::String& id) const;

    const juce::String plugin_;
    Hooks hooks_;
    std::unique_ptr<juce::DatagramSocket> socket_;
    std::mutex sendMutex_;
    std::mutex paramMutex_;
    std::map<juce::String, float> lastSent_;  // parameter id -> value last reported (or set by the Pi)
    std::atomic<bool> quit_{ false };
    std::thread thread_;
};
