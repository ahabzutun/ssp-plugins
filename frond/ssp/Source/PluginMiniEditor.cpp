#include "PluginMiniEditor.h"

#include "ssp/controls/MiniControl.h"

using pcontrol_type = ssp::MiniControl;

PluginMiniEditor::PluginMiniEditor(PluginProcessor& p) : base_type(&p), processor_(p) {
    auto view = std::make_shared<ssp::MiniParamView>(&p);
    auto& pr = processor_.params_;
    view->addParam(std::make_shared<pcontrol_type>(pr.kChance, 0.05f, 0.01f));
    view->addParam(std::make_shared<pcontrol_type>(pr.sChance, 0.05f, 0.01f));
    view->addParam(std::make_shared<pcontrol_type>(pr.branch, 0.05f, 0.01f));
    view->addParam(std::make_shared<pcontrol_type>(pr.depth, 1.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.speed, 1.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.spread, 0.05f, 0.01f));
    view->addParam(std::make_shared<pcontrol_type>(pr.distance, 0.05f, 0.01f));
    view->addParam(std::make_shared<pcontrol_type>(pr.level, 0.05f, 0.01f));
    addView(view);
    setView(0);
}
