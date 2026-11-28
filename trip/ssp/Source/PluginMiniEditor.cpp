#include "PluginMiniEditor.h"

#include "ssp/controls/MiniControl.h"

using pcontrol_type = ssp::MiniControl;

PluginMiniEditor::PluginMiniEditor(PluginProcessor& p) : base_type(&p), processor_(p) {
    auto view = std::make_shared<ssp::MiniParamView>(&p);
    auto& pr = processor_.params_;
    view->addParam(std::make_shared<pcontrol_type>(pr.x, 0.02f, 0.002f));
    view->addParam(std::make_shared<pcontrol_type>(pr.y, 0.02f, 0.002f));
    view->addParam(std::make_shared<pcontrol_type>(pr.spread, 0.02f, 0.005f));
    view->addParam(std::make_shared<pcontrol_type>(pr.glide, 0.1f, 0.01f));
    view->addParam(std::make_shared<pcontrol_type>(pr.speed, 0.05f, 0.01f));
    view->addParam(std::make_shared<pcontrol_type>(pr.wander, 0.05f, 0.01f));
    view->addParam(std::make_shared<pcontrol_type>(pr.cutoff, 0.01f, 0.002f));
    view->addParam(std::make_shared<pcontrol_type>(pr.level, 0.05f, 0.01f));
    addView(view);
    setView(0);
}
