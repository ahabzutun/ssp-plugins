#include "PluginMiniEditor.h"

#include "ssp/controls/MiniControl.h"

using pcontrol_type = ssp::MiniControl;

PluginMiniEditor::PluginMiniEditor(PluginProcessor& p) : base_type(&p), processor_(p) {
    auto view = std::make_shared<ssp::MiniParamView>(&p);
    auto& pr = processor_.params_;
    // the macros (0.5 = the settings as they are)
    for (auto* m : { &pr.wander, &pr.bloom, &pr.contagion, &pr.weather, &pr.mDensity, &pr.rust, &pr.room })
        view->addParam(std::make_shared<pcontrol_type>(*m, 0.025f, 0.005f));
    view->addParam(std::make_shared<pcontrol_type>(pr.level, 0.05f, 0.01f));
    addView(view);
    setView(0);
}
