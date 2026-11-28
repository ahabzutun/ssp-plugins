#include "PluginMiniEditor.h"

#include "ssp/controls/MiniControl.h"

using pcontrol_type = ssp::MiniControl;

// Compact view for TRAX / XMX: the global controls and the four thresholds.
PluginMiniEditor::PluginMiniEditor(PluginProcessor& p) : base_type(&p), processor_(p) {
    auto view = std::make_shared<ssp::MiniParamView>(&p);
    auto& pr = processor_.params_;
    view->addParam(std::make_shared<pcontrol_type>(pr.input, 1.0f, 0.1f));
    view->addParam(std::make_shared<pcontrol_type>(pr.output, 1.0f, 0.1f));
    view->addParam(std::make_shared<pcontrol_type>(pr.mix, 0.05f, 0.01f));
    view->addParam(std::make_shared<pcontrol_type>(pr.link, 1.0f, 1.0f));
    for (size_t k = 0; k < 4; ++k) view->addParam(std::make_shared<pcontrol_type>(*pr.thr[k], 1.0f, 0.1f));
    addView(view);
    setView(0);
}
