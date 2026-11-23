#include "PluginMiniEditor.h"

#include "ssp/controls/MiniControl.h"

using pcontrol_type = ssp::MiniControl;

// Spore needs the full screen (supportCompactUI_ is false in SSPApi.cpp); this compact view only
// exists so the class is complete if that is ever switched on.
PluginMiniEditor::PluginMiniEditor(PluginProcessor& p) : base_type(&p), processor_(p) {
    auto view = std::make_shared<ssp::MiniParamView>(&p);
    auto& pr = processor_.params_;
    view->addParam(std::make_shared<pcontrol_type>(pr.pitch, 1.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.time, 0.05f, 0.01f));
    view->addParam(std::make_shared<pcontrol_type>(pr.tilt, 0.5f, 0.1f));
    view->addParam(std::make_shared<pcontrol_type>(pr.field, 1.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.speed, 0.02f, 0.002f));
    view->addParam(std::make_shared<pcontrol_type>(pr.level, 0.05f, 0.01f));
    addView(view);
    setView(0);
}
