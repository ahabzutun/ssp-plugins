// MIDI input by name. ALSA ids like "24-0" change when USB devices come up in another order (e.g.
// after a Pi reboot), so a module remembers its MIDI input's device name next to the base class's
// id and reconnects by name. (Found while building Kette; TheTechnobear's pmix / mmx4 have it too.)
//
//   void PluginProcessor::midiToXml(XmlElement* xml) {
//       BaseProcessor::midiToXml(xml);
//       midiIn_.toXml(xml, String(getMidiInId()));
//   }
//   void PluginProcessor::midiFromXml(XmlElement* xml) {
//       midiIn_.fromXml(xml);  // before the base class: points MIDI_IN at the id the name has now
//       BaseProcessor::midiFromXml(xml);
//   }
//   housekeeping, every 2 s:
//       const String to = midiIn_.reconnect(String(getMidiInId()));
//       if (to.isNotEmpty()) setMidiInDevice(to.toStdString());
#pragma once

#include <mutex>

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_core/juce_core.h>

namespace sspkit {

class MidiByName {
public:
    static constexpr const char* kIdTag = "MIDI_IN";         // written by ssp::BaseProcessor
    static constexpr const char* kNameTag = "MIDI_IN_NAME";  // ours

    static juce::String nameFor(const juce::String& id) {
        for (const auto& d : juce::MidiInput::getAvailableDevices())
            if (d.identifier == id) return d.name;
        return {};
    }
    static juce::String idFor(const juce::String& name) {
        for (const auto& d : juce::MidiInput::getAvailableDevices())
            if (d.name == name) return d.identifier;
        return {};
    }

    void toXml(juce::XmlElement* xml, const juce::String& currentId) const {
        const juce::String n = nameFor(currentId);
        xml->setAttribute(kNameTag, n.isNotEmpty() ? n : name());
    }

    void fromXml(juce::XmlElement* xml) {
        const juce::String id = xml->getStringAttribute(kIdTag);
        const juce::String n = xml->getStringAttribute(kNameTag);
        setName(n);
        if (id.isNotEmpty() && n.isNotEmpty() && nameFor(id) != n) {
            const juce::String now = idFor(n);
            if (now.isNotEmpty()) xml->setAttribute(kIdTag, now);
        }
    }

    // The id to switch to because the device's id has gone, or "" (nothing to do).
    juce::String reconnect(const juce::String& currentId) {
        if (currentId.isEmpty()) return {};
        const juce::String n = nameFor(currentId);
        if (n.isNotEmpty()) {
            setName(n);
            return {};
        }
        const juce::String want = name();
        if (want.isEmpty()) return {};
        const juce::String now = idFor(want);
        return now.isNotEmpty() && now != currentId ? now : juce::String();
    }

    juce::String name() const {
        std::lock_guard<std::mutex> l(m_);
        return name_;
    }

private:
    void setName(const juce::String& n) {
        std::lock_guard<std::mutex> l(m_);
        name_ = n;
    }
    mutable std::mutex m_;  // housekeeping thread vs. state save / recall
    juce::String name_;
};

}  // namespace sspkit
