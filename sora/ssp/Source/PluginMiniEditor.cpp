#include "PluginMiniEditor.h"

#include "ssp/controls/MiniControl.h"

using pcontrol_type = ssp::MiniControl;

PluginMiniEditor::PluginMiniEditor(PluginProcessor& p) : base_type(&p), processor_(p) {
    auto view = std::make_shared<ssp::MiniParamView>(&p);
    auto& pr = processor_.params_;
    view->addParam(std::make_shared<pcontrol_type>(pr.morph, 0.05f, 0.01f));
    view->addParam(std::make_shared<pcontrol_type>(pr.front, 0.05f, 0.01f));
    view->addParam(std::make_shared<pcontrol_type>(pr.flow, 0.05f, 0.01f));
    view->addParam(std::make_shared<pcontrol_type>(pr.glide, 0.1f, 0.01f));
    view->addParam(std::make_shared<pcontrol_type>(pr.fade, 0.1f, 0.01f));
    view->addParam(std::make_shared<pcontrol_type>(pr.drift, 0.05f, 0.01f));
    view->addParam(std::make_shared<pcontrol_type>(pr.shift, 1.0f, 0.1f));
    view->addParam(std::make_shared<pcontrol_type>(pr.mix, 0.05f, 0.01f));
    view->addParam(std::make_shared<pcontrol_type>(pr.level, 0.05f, 0.01f));
    addView(view);
    setView(0);
}
