#include "PluginMiniEditor.h"

#include "ssp/controls/MiniControl.h"

using pcontrol_type = ssp::MiniControl;

PluginMiniEditor::PluginMiniEditor(PluginProcessor& p) : base_type(&p), processor_(p) {
    auto view = std::make_shared<ssp::MiniParamView>(&p);
    auto& pr = processor_.params_;
    view->addParam(std::make_shared<pcontrol_type>(pr.decay, 0.05f, 0.01f));
    view->addParam(std::make_shared<pcontrol_type>(pr.pitch, 1.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.chance, 0.05f, 0.01f));
    view->addParam(std::make_shared<pcontrol_type>(pr.seed, 1.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.clockSrc, 1.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.bpm, 1.0f, 0.1f));
    view->addParam(std::make_shared<pcontrol_type>(pr.level, 0.05f, 0.01f));
    addView(view);
    setView(0);
}
