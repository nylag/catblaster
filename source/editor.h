#pragma once

#include "parameters.h"

#include "public.sdk/source/vst/vstguieditor.h"

#include <vector>

namespace Steinberg {
namespace Vst {

namespace bbeditor {
class Knob;
class ChoiceButton;
class PadGrid;
class HotSaucePanel;
class HorizontalFader;
class CatBlastButton;
class MeowButton;
} // namespace bbeditor

class CatBlasterEditor : public VSTGUIEditor {
public:
    explicit CatBlasterEditor(void* controller);
    ~CatBlasterEditor() override;

    bool PLUGIN_API open(void* parent, const VSTGUI::PlatformType& platformType) override;
    void PLUGIN_API close() override;
    VSTGUI::CMessageResult notify(VSTGUI::CBaseObject* sender, const char* message) override;

    EditController* getEditController() const { return controller; }

private:
    void buildUI();
    void selectPad(int pad);
    void previewPad(int pad, float velocity);
    void triggerCatBlast();
    void triggerMeow();
    void refreshControls();

    int selectedPad_ = 0;
    std::vector<bbeditor::Knob*> knobs_;
    std::vector<bbeditor::ChoiceButton*> choiceButtons_;
    bbeditor::PadGrid* padGrid_ = nullptr;
    bbeditor::HotSaucePanel* hotPanel_ = nullptr;
    bbeditor::HorizontalFader* hotFader_ = nullptr;
    bbeditor::CatBlastButton* catBlastButton_ = nullptr;
    bbeditor::MeowButton* meowButton_ = nullptr;

    int hotStage_ = 0;
    bool catBlastCounterValid_ = false;
    uint16_t catBlastCounter_ = 0;
    int pendingLocalCatBlasts_ = 0;
    int meowVisualTicks_ = 0;
    bool meowCounterValid_ = false;
    uint16_t meowCounter_ = 0;
    int pendingLocalMeows_ = 0;
};

} // namespace Vst
} // namespace Steinberg
