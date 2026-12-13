// Soundstage's chorus, flanger, vibrato and choir as a LADSPA plugin, the plugin
// format PipeWire's filter-chain loads. The sound itself is dsp::Modulation;
// this file only hands it PipeWire's buffers and controls.
#include "modulation.h"


// LADSPA's interface, declared here from its public specification (version
// 1.1) rather than from ladspa.h, which Arch ships in no package a desktop
// has installed. Only what this plugin uses.
extern "C" {
typedef float LADSPA_Data;
typedef int LADSPA_Properties;
typedef int LADSPA_PortDescriptor;
typedef int LADSPA_PortRangeHintDescriptor;
typedef void *LADSPA_Handle;

struct LADSPA_PortRangeHint {
    LADSPA_PortRangeHintDescriptor HintDescriptor;
    LADSPA_Data LowerBound;
    LADSPA_Data UpperBound;
};

struct LADSPA_Descriptor {
    unsigned long UniqueID;
    const char *Label;
    LADSPA_Properties Properties;
    const char *Name;
    const char *Maker;
    const char *Copyright;
    unsigned long PortCount;
    const LADSPA_PortDescriptor *PortDescriptors;
    const char *const *PortNames;
    const LADSPA_PortRangeHint *PortRangeHints;
    void *ImplementationData;
    LADSPA_Handle (*instantiate)(const LADSPA_Descriptor *, unsigned long sampleRate);
    void (*connect_port)(LADSPA_Handle, unsigned long port, LADSPA_Data *location);
    void (*activate)(LADSPA_Handle);
    void (*run)(LADSPA_Handle, unsigned long frames);
    void (*run_adding)(LADSPA_Handle, unsigned long frames);
    void (*set_run_adding_gain)(LADSPA_Handle, LADSPA_Data gain);
    void (*deactivate)(LADSPA_Handle);
    void (*cleanup)(LADSPA_Handle);
};

__attribute__((visibility("default"))) const LADSPA_Descriptor *ladspa_descriptor(unsigned long index);
}

namespace {

constexpr int kRealtime = 0x1, kHardRealtime = 0x4;
constexpr int kInput = 0x1, kOutput = 0x2, kControl = 0x4, kAudio = 0x8;
constexpr int kBelow = 0x1, kAbove = 0x2, kToggled = 0x4, kInteger = 0x20;
constexpr int kDefaultMinimum = 0x40, kDefaultLow = 0x80, kDefaultMiddle = 0xC0, kDefaultZero = 0x200;

// New ports go at the end, so a graph written for an older plugin still
// addresses the ports it knows by the same numbers.
enum Port { InL, InR, OutL, OutR, Mode, Rate, Depth, Mix, Feedback, Spread, LowCut, Voices, Focus, Listen, PortCount };

// The control names are what the engine's config and pw-cli address them by.
const char *const kNames[PortCount] = {"In L",  "In R",     "Out L",  "Out R",        "Mode", "Rate (Hz)",
                                       "Depth", "Mix",      "Feedback", "Spread",     "Low cut (Hz)", "Voices",
                                       "Focus", "Listen"};
const LADSPA_PortDescriptor kPorts[PortCount] = {
    kInput | kAudio,   kInput | kAudio,   kOutput | kAudio,  kOutput | kAudio,
    kInput | kControl, kInput | kControl, kInput | kControl, kInput | kControl,
    kInput | kControl, kInput | kControl, kInput | kControl, kInput | kControl,
    kInput | kControl, kInput | kControl,
};
const LADSPA_PortRangeHint kHints[PortCount] = {
    {0, 0, 0},
    {0, 0, 0},
    {0, 0, 0},
    {0, 0, 0},
    {kBelow | kAbove | kInteger | kDefaultMinimum, 0, 3},
    {kBelow | kAbove | kDefaultLow, 0.01f, 10},
    {kBelow | kAbove | kDefaultMiddle, 0, 1},
    {kBelow | kAbove | kDefaultMinimum, 0, 1},
    {kBelow | kAbove | kDefaultMiddle, 0, 0.85f},
    {kBelow | kAbove | kDefaultMiddle, 0, 1},
    {kBelow | kAbove | kDefaultLow, 10, 2000},
    {kBelow | kAbove | kInteger | kDefaultLow, 2, 8},
    {kBelow | kAbove | kDefaultMiddle, 0, 1},
    {kToggled | kDefaultZero, 0, 0},
};

struct Instance {
    explicit Instance(unsigned long rate) : effect(double(rate)) {}
    dsp::Modulation effect;
    LADSPA_Data *ports[PortCount] = {};
};

float value(const Instance *self, Port port, float fallback) {
    return self->ports[port] ? *self->ports[port] : fallback;
}

// The host is C: running out of memory here is a null handle, never an
// exception through it.
LADSPA_Handle instantiate(const LADSPA_Descriptor *, unsigned long rate) {
    try {
        return new Instance(rate);
    } catch (...) {
        return nullptr;
    }
}

void connectPort(LADSPA_Handle handle, unsigned long port, LADSPA_Data *location) {
    if (port < PortCount)
        static_cast<Instance *>(handle)->ports[port] = location;
}

void activate(LADSPA_Handle handle) { static_cast<Instance *>(handle)->effect.reset(); }

void run(LADSPA_Handle handle, unsigned long frames) {
    auto *self = static_cast<Instance *>(handle);
    if (!self->ports[InL] || !self->ports[InR] || !self->ports[OutL] || !self->ports[OutR])
        return;
    dsp::Modulation::Settings settings;
    settings.mode = int(value(self, Mode, 0) + 0.5f);
    settings.rate = value(self, Rate, settings.rate);
    settings.depth = value(self, Depth, settings.depth);
    settings.mix = value(self, Mix, 0);
    settings.feedback = value(self, Feedback, settings.feedback);
    settings.spread = value(self, Spread, settings.spread);
    settings.lowCut = value(self, LowCut, settings.lowCut);
    settings.voices = int(value(self, Voices, float(settings.voices)) + 0.5f);
    settings.focus = value(self, Focus, settings.focus);
    settings.listen = value(self, Listen, 0) > 0.5f;
    self->effect.process(self->ports[InL], self->ports[InR], self->ports[OutL], self->ports[OutR], frames, settings);
}

void cleanup(LADSPA_Handle handle) { delete static_cast<Instance *>(handle); }

const LADSPA_Descriptor kDescriptor = {
    0x50554d, // an id of its own, outside the ranges LADSPA's registry hands out
    "soundstage_modulation",
    kRealtime | kHardRealtime,
    "Soundstage modulation (chorus, flanger, vibrato, choir)",
    "Soundstage",
    "MIT",
    PortCount,
    kPorts,
    kNames,
    kHints,
    nullptr,
    instantiate,
    connectPort,
    activate,
    run,
    nullptr,
    nullptr,
    nullptr,
    cleanup,
};

} // namespace

const LADSPA_Descriptor *ladspa_descriptor(unsigned long index) { return index == 0 ? &kDescriptor : nullptr; }
