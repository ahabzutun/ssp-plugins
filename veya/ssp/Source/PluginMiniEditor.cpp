#include "PluginMiniEditor.h"

#include "ssp/controls/MiniControl.h"

using pcontrol_type = ssp::MiniControl;

PluginMiniEditor::PluginMiniEditor(PluginProcessor& p) : base_type(&p), processor_(p) {
    auto view = std::make_shared<ssp::MiniParamView>(&p);
    auto& pr = processor_.params_;
    view->addParam(std::make_shared<pcontrol_type>(pr.attraction, 5.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.warp, 5.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.edge, 5.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.mix, 0.05f, 0.01f));
    view->addParam(std::make_shared<pcontrol_type>(pr.root, 1.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.scale, 1.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.focus, 5.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.ring, 0.05f, 0.01f));
    view->addParam(std::make_shared<pcontrol_type>(pr.shift, 1.0f, 0.1f));
    view->addParam(std::make_shared<pcontrol_type>(pr.bend, 5.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.pivot, 0.0084f, 0.0021f));
    view->addParam(std::make_shared<pcontrol_type>(pr.smooth, 5.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.sensitivity, 5.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.hold, 1.0f, 0.5f));
    view->addParam(std::make_shared<pcontrol_type>(pr.fade, 5.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.speed, 1.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.output, 1.0f, 0.5f));
    view->addParam(std::make_shared<pcontrol_type>(pr.source, 1.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.glide, 5.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.purity, 5.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.time, 5.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.energy, 5.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.shapeCv, 1.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.modRate, 2.0f, 0.5f));
    view->addParam(std::make_shared<pcontrol_type>(pr.modShape, 1.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.modTarget, 1.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.modAmount, 5.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.folAmount, 5.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.folTarget, 1.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.life, 5.0f, 1.0f));
    view->addParam(std::make_shared<pcontrol_type>(pr.folTime, 2.0f, 0.5f));
    addView(view);
    setView(0);
}
