#include "StateLink.h"

#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <vector>

namespace {
constexpr uint8_t kSysexHead[] = { 0x7D, 0x53, 0x53, 0x50 };  // non-commercial, "SSP"
constexpr int kHeartbeatMs = 5000;
constexpr int kParamsMs = 250;  // changed parameters are reported at most this often
const char* kVersion = "ssp1";
}  // namespace

StateLink::StateLink(juce::String plugin, Hooks hooks) : plugin_(std::move(plugin)), hooks_(std::move(hooks)) {
    socket_ = std::make_unique<juce::DatagramSocket>(true);  // broadcasting on
    if (!socket_->bindToPort(0)) {
        fprintf(stderr, "%s: state link: no UDP socket, network off (MIDI still works)\n", plugin_.toRawUTF8());
        socket_.reset();
    }
    thread_ = std::thread([this] { run(); });
}

StateLink::~StateLink() {
    stop();
}

void StateLink::stop() {
    quit_.store(true);
    if (thread_.joinable()) thread_.join();  // the reader wakes every 50 ms
}

juce::String StateLink::encodeName(const juce::String& name) {
    juce::String out;
    const char* p = name.toRawUTF8();
    for (; *p; ++p) {
        const auto c = uint8_t(*p);
        if (c < 0x20 || c > 0x7E || c == '%') out << "%" << juce::String::toHexString(int(c)).paddedLeft('0', 2).toUpperCase();
        else out << juce::String::charToString(juce::juce_wchar(c));
    }
    return out;
}

juce::String StateLink::decodeName(const juce::String& text) {
    juce::MemoryBlock bytes;
    const char* p = text.toRawUTF8();
    while (*p) {
        if (p[0] == '%' && p[1] && p[2]) {
            const char hex[3] = { p[1], p[2], 0 };
            const uint8_t b = uint8_t(std::strtol(hex, nullptr, 16));
            bytes.append(&b, 1);
            p += 3;
        } else {
            bytes.append(p, 1);
            ++p;
        }
    }
    return juce::String::fromUTF8(static_cast<const char*>(bytes.getData()), int(bytes.getSize()));
}

juce::String StateLink::message(const char* verb, const juce::String& name) const {
    const int ch = hooks_.channel ? hooks_.channel() : 0;
    return juce::String(kVersion) + "\t" + verb + "\t" + plugin_ + "\t" + juce::String(ch) + "\t" + encodeName(name);
}

void StateLink::sendNet(const juce::String& text, const juce::String& host, int port) {
    if (!socket_) return;
    std::lock_guard<std::mutex> l(sendMutex_);
    socket_->write(host, port, text.toRawUTF8(), int(text.getNumBytesAsUTF8()));
}

void StateLink::sendSysex(const juce::String& text) {
    if (!hooks_.sendMidi) return;
    juce::MemoryBlock data(kSysexHead, sizeof kSysexHead);
    const char* p = text.toRawUTF8();
    for (; *p; ++p) {
        const uint8_t b = uint8_t(*p) & 0x7F;  // the text is 7-bit already (names are encoded)
        data.append(&b, 1);
    }
    std::lock_guard<std::mutex> l(sendMutex_);
    hooks_.sendMidi(juce::MidiMessage::createSysExMessage(data.getData(), int(data.getSize())));
}

bool StateLink::skipped(const juce::String& id) const {
    for (const auto& p : hooks_.skip)
        if (id.startsWith(p)) return true;
    return false;
}

juce::String StateLink::paramsText(bool all) {
    if (!hooks_.processor) return {};
    juce::String out;
    std::lock_guard<std::mutex> l(paramMutex_);
    for (auto* p : hooks_.processor->getParameters()) {
        auto* r = dynamic_cast<juce::RangedAudioParameter*>(p);
        if (!r || skipped(r->paramID)) continue;
        const float v = r->getValue();
        auto it = lastSent_.find(r->paramID);
        if (!all && it != lastSent_.end() && std::abs(it->second - v) < 1e-5f) continue;
        lastSent_[r->paramID] = v;
        const bool step = r->isBoolean() || r->isDiscrete() || dynamic_cast<juce::AudioParameterInt*>(r) != nullptr;
        if (out.isNotEmpty()) out << ";";
        out << (step ? "!" : "") << r->paramID << "=" << juce::String(v, 5);
    }
    return out;
}

void StateLink::applyParams(const juce::String& list) {
    if (!hooks_.processor) return;
    std::map<juce::String, float> want;
    for (const auto& item : juce::StringArray::fromTokens(list, ";", "")) {
        const juce::String id = item.upToFirstOccurrenceOf("=", false, false).trimCharactersAtStart("!");
        if (id.isEmpty() || skipped(id)) continue;
        want[id] = juce::jlimit(0.0f, 1.0f, item.fromFirstOccurrenceOf("=", false, false).getFloatValue());
    }
    for (auto* p : hooks_.processor->getParameters()) {
        auto* r = dynamic_cast<juce::RangedAudioParameter*>(p);
        if (!r) continue;
        auto it = want.find(r->paramID);
        if (it == want.end()) continue;
        {
            std::lock_guard<std::mutex> l(paramMutex_);
            lastSent_[r->paramID] = it->second;  // the Pi knows this value: no report back
        }
        if (std::abs(r->getValue() - it->second) > 1e-6f) r->setValueNotifyingHost(it->second);
    }
}

void StateLink::announce() {
    const juce::String text = message("state", hooks_.current ? hooks_.current() : juce::String());
    sendNet(text, "255.255.255.255", kPiPort);
    sendSysex(text);
}

bool StateLink::handleMidi(const juce::MidiMessage& m) {
    if (!m.isSysEx()) return false;
    const uint8_t* d = m.getSysExData();
    const int n = m.getSysExDataSize();
    if (n < int(sizeof kSysexHead) || memcmp(d, kSysexHead, sizeof kSysexHead) != 0) return false;
    received(juce::String::fromUTF8(reinterpret_cast<const char*>(d + sizeof kSysexHead), n - int(sizeof kSysexHead)),
             MIDI, {}, 0);
    return true;
}

void StateLink::received(const juce::String& text, Via via, const juce::String& host, int port) {
    juce::StringArray f;
    f.addTokens(text, "\t", "");
    if (f.size() < 4 || f[0] != kVersion) return;
    const juce::String verb = f[1], plugin = f[2], channel = f[3];
    const int ch = hooks_.channel ? hooks_.channel() : 0;
    if (plugin != "*" && plugin != plugin_) return;
    if (channel != "*" && channel.getIntValue() != ch) return;
    auto reply = [&](const juce::String& t) {
        if (via == NET) sendNet(t, host, port);
        else sendSysex(t);
    };
    if (verb == "query") {
        reply(message("state", hooks_.current ? hooks_.current() : juce::String()));
        const juce::String all = paramsText(true);
        if (all.isNotEmpty()) reply(message("params", all));
    } else if (verb == "set" && f.size() >= 5) {
        applyParams(decodeName(f[4]));
    } else if (verb == "load" && f.size() >= 5) {
        const juce::String name = decodeName(f[4]);
        if (hooks_.current && hooks_.current() == name) {
            reply(message("state", name));  // already loaded: nothing to do
        } else if (!hooks_.load || !hooks_.load(name)) {
            reply(message("missing", name));
        }
        // a successful load announces itself when it is done (announce(), both ways)
    } else if (verb == "load" && f.size() == 4) {  // empty name: nothing / test sounds
        if (hooks_.load) hooks_.load({});
    }
}

void StateLink::run() {
    std::vector<char> buf(32768);
    auto nextBeat = juce::Time::getMillisecondCounter();
    auto nextParams = nextBeat + kParamsMs;
    while (!quit_.load()) {
        const auto now = juce::Time::getMillisecondCounter();
        if (now >= nextBeat) {  // heartbeat: the Pi learns the address, what is loaded and all parameters
            nextBeat = now + kHeartbeatMs;
            if (socket_) {
                sendNet(message("state", hooks_.current ? hooks_.current() : juce::String()), "255.255.255.255", kPiPort);
                const juce::String all = paramsText(true);
                if (all.isNotEmpty()) sendNet(message("params", all), "255.255.255.255", kPiPort);
            }
        } else if (now >= nextParams) {  // a parameter moved (encoder, MIDI, CV): report what changed
            nextParams = now + kParamsMs;
            const juce::String changed = paramsText(false);
            if (changed.isNotEmpty()) {
                const juce::String text = message("params", changed);
                sendNet(text, "255.255.255.255", kPiPort);
                sendSysex(text);
            }
        }
        if (!socket_) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }
        if (socket_->waitUntilReady(true, 50) != 1) continue;
        juce::String host;
        int port = 0;
        const int got = socket_->read(buf.data(), int(buf.size()) - 1, false, host, port);
        if (got <= 0) continue;
        received(juce::String::fromUTF8(buf.data(), got).trimCharactersAtEnd("\r\n"), NET, host, port);
    }
}
