#include "editor.h"

#include "parameters.h"

#include "public.sdk/source/vst/vstcomponentbase.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>

namespace Steinberg {
namespace Vst {

using namespace VSTGUI;
using namespace catblaster;

namespace bbeditor {

namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr int kEditorWidth = 1080;
constexpr int kEditorHeight = 824;

// Animated cat pads (0-based: pads 3, 6, 9, 12 and 15) — the only cats Meow triggers.
constexpr int kAnimatedCatPads[] = {2, 5, 8, 11, 14};
constexpr int kMeowVisualTicks = 28; // 28 x 50 ms = 1.4 s staggered meow sequence

const CColor kBackground(13, 13, 18);
const CColor kPanel(23, 23, 31);
const CColor kPanelBorder(43, 43, 54);
const CColor kText(236, 236, 244);
const CColor kDimText(138, 138, 156);
const CColor kAccent(94, 230, 200);
const CColor kBodyAccent(255, 122, 69);
const CColor kTransientAccent(77, 216, 255);
const CColor kHotSauce(255, 84, 48);
const CColor kTrack(58, 58, 74);
const CColor kPadIdle(31, 31, 41);

SharedPointer<CFontDesc> fontTitle = VSTGUI::owned(new CFontDesc("Segoe UI", 20, kBoldFace));
SharedPointer<CFontDesc> fontSection = VSTGUI::owned(new CFontDesc("Segoe UI", 11, kBoldFace));
SharedPointer<CFontDesc> fontLabel = VSTGUI::owned(new CFontDesc("Segoe UI", 9));
SharedPointer<CFontDesc> fontValue = VSTGUI::owned(new CFontDesc("Segoe UI", 9, kBoldFace));
SharedPointer<CFontDesc> fontPad = VSTGUI::owned(new CFontDesc("Segoe UI", 12, kBoldFace));
SharedPointer<CFontDesc> fontPadSmall = VSTGUI::owned(new CFontDesc("Segoe UI", 8));
SharedPointer<CFontDesc> fontBig = VSTGUI::owned(new CFontDesc("Segoe UI", 13, kBoldFace));
SharedPointer<CFontDesc> fontBlast = VSTGUI::owned(new CFontDesc("Segoe UI", 18, kBoldFace));

constexpr int kNumHotSauceStages = 5;

// Hysteresis keeps the bottle artwork from flickering when the RMS level sits
// right on a stage boundary.
int nextHotStage(int current, double level) {
    static constexpr double kThresholds[4] = {0.2, 0.4, 0.6, 0.8};
    constexpr double kHysteresis = 0.02;
    int stage = std::clamp(current, 0, kNumHotSauceStages - 1);
    while (stage < kNumHotSauceStages - 1 && level >= kThresholds[stage] + kHysteresis) ++stage;
    while (stage > 0 && level <= kThresholds[stage - 1] - kHysteresis) --stage;
    return stage;
}

uint32_t hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

void strokePoly(CDrawContext* context, const std::vector<std::pair<CCoord, CCoord>>& points,
                const CColor& color, CCoord width) {
    if (points.size() < 2) return;
    context->setFrameColor(color);
    context->setLineWidth(width);
    for (size_t i = 1; i < points.size(); ++i) {
        context->drawLine(CPoint(points[i - 1].first, points[i - 1].second),
                          CPoint(points[i].first, points[i].second));
    }
}

void drawArcPoly(CDrawContext* context, CCoord cx, CCoord cy, CCoord radius,
                 float startDeg, float endDeg, const CColor& color, CCoord width, int segments = 40) {
    std::vector<std::pair<CCoord, CCoord>> pts;
    pts.reserve(static_cast<size_t>(segments) + 1);
    for (int i = 0; i <= segments; ++i) {
        const float a = (startDeg + (endDeg - startDeg) * static_cast<float>(i) / segments) * kPi / 180.f;
        pts.emplace_back(cx + radius * std::cos(a), cy + radius * std::sin(a));
    }
    strokePoly(context, pts, color, width);
}

bool rectContains(const CRect& r, const CPoint& p) {
    return p.x >= r.left && p.x < r.right && p.y >= r.top && p.y < r.bottom;
}

// Pad-face artwork shipped in the bundle's Contents/Resources (see CMakeLists.txt
// and tools/convert_pad_assets.ps1). Pad index i uses face i % kNumPadFaces.
struct PadFace {
    const char* fileName;
    int frames;        // 1 = static image
    int framesPerRow;  // sprite-sheet column count for animated faces
};

constexpr int kFaceWidth = 202;   // 2x the 101x94 on-screen pad cell
constexpr int kFaceHeight = 188;

const PadFace kPadFaces[] = {
    {"face_blac_cat.png", 1, 1},
    {"face_cathi.png", 1, 1},
    {"face_cat_kitty.png", 53, 9},
    {"face_catlook.png", 1, 1},
    {"face_catstare.png", 1, 1},
    {"face_kitten.png", 10, 5},
};
constexpr int kNumPadFaces = static_cast<int>(sizeof(kPadFaces) / sizeof(kPadFaces[0]));
} // namespace

class Knob : public CControl {
public:
    Knob(const CRect& size, EditController* controller, ParamID id,
         const std::string& label, CColor accent)
    : CControl(size, nullptr, static_cast<int32_t>(id))
    , controller_(controller)
    , id_(id)
    , label_(label)
    , accent_(accent) {
        setMin(0.f);
        setMax(1.f);
        bind(id);
    }

    CLASS_METHODS_NOCOPY(Knob, CControl)

    void bind(ParamID id) {
        id_ = id;
        const float def = static_cast<float>(plainToNormalized(id_, paramInfo(id_).defaultPlain));
        suppressNotify_ = true;
        setDefaultValue(def);
        setValue(controller_ ? static_cast<float>(controller_->getParamNormalized(id_)) : def);
        suppressNotify_ = false;
        invalid();
    }

    void rebindPad(int pad) {
        if (isPadParam(id_)) bind(padParam(pad, paramIndex(id_)));
    }

    void draw(CDrawContext* context) override {
        const CRect r = getViewSize();
        const CCoord cx = (r.left + r.right) * 0.5f;
        const CCoord topLabel = r.top + 1;
        const CCoord bottomLabel = r.bottom - 14;
        const CCoord cy = (topLabel + 14 + bottomLabel) * 0.5f;
        const CCoord radius = std::min((bottomLabel - topLabel - 14) * 0.5f - 2.f,
                                       r.getWidth() * 0.34f);

        context->setFillColor(kPanel);
        context->drawRect(r, kDrawFilled);

        context->setFont(fontLabel);
        context->setFontColor(kDimText);
        context->drawString(label_.c_str(), CRect(r.left, topLabel, r.right, topLabel + 14), kCenterText);

        drawArcPoly(context, cx, cy, radius, 135.f, 405.f, kTrack, 3.f);
        const float t = std::clamp(getValue(), 0.f, 1.f);
        if (t > 0.001f) {
            drawArcPoly(context, cx, cy, radius, 135.f, 135.f + 270.f * t, accent_, 3.f,
                        std::max(2, static_cast<int>(40.f * t)));
        }
        const float angle = (135.f + 270.f * t) * kPi / 180.f;
        strokePoly(context,
                   {{cx + radius * 0.25f * std::cos(angle), cy + radius * 0.25f * std::sin(angle)},
                    {cx + radius * 0.85f * std::cos(angle), cy + radius * 0.85f * std::sin(angle)}},
                   kText, 2.f);
        const CRect knobCenter(cx - 3, cy - 3, cx + 3, cy + 3);
        context->setFillColor(kText);
        context->drawEllipse(knobCenter, kDrawFilled);

        const double plain = normalizedToPlain(id_, static_cast<double>(t));
        const std::string valueText = formatParamValue(id_, plain);
        context->setFont(fontValue);
        context->setFontColor(kText);
        context->drawString(valueText.c_str(), CRect(r.left, bottomLabel, r.right, bottomLabel + 13), kCenterText);

        if (isEditing()) {
            context->setFrameColor(accent_);
            context->setLineWidth(1.f);
            context->drawRect(r, kDrawStroked);
        }
    }

    void onMouseDownEvent(MouseDownEvent& event) override {
        if (event.buttonState.isLeft()) {
            if (!isEditing()) beginEdit();
            dragStartY_ = event.mousePosition.y;
            dragStartValue_ = getValue();
            event.consumed = true;
        } else if (event.buttonState.isRight()) {
            resetToDefault();
            event.consumed = true;
        }
    }

    void onMouseMoveEvent(MouseMoveEvent& event) override {
        if (isEditing() && event.buttonState.has(MouseButton::Left)) {
            const CCoord sensitivity = event.modifiers.is(ModifierKey::Shift) ? 600.f : 140.f;
            const float delta = static_cast<float>((dragStartY_ - event.mousePosition.y) / sensitivity);
            setValue(std::clamp(dragStartValue_ + delta, 0.f, 1.f));
            valueChanged();
            invalid();
            event.consumed = true;
        }
    }

    void onMouseUpEvent(MouseUpEvent& event) override {
        if (isEditing()) {
            endEdit();
            event.consumed = true;
        }
    }

    void onMouseCancelEvent(MouseCancelEvent& event) override {
        if (isEditing()) {
            suppressNotify_ = true;
            setValue(dragStartValue_);
            suppressNotify_ = false;
            valueChanged();
            endEdit();
            event.consumed = true;
        }
    }

    void onMouseWheelEvent(MouseWheelEvent& event) override {
        const float newValue =
            std::clamp(getValue() + static_cast<float>(event.deltaY) * 0.01f, 0.f, 1.f);
        if (!isEditing()) beginEdit();
        setValue(newValue);
        valueChanged();
        if (!isEditing()) endEdit();
        invalid();
        event.consumed = true;
    }

    void beginEdit() override {
        CControl::beginEdit();
        if (controller_) controller_->beginEdit(id_);
    }

    void endEdit() override {
        if (controller_) controller_->endEdit(id_);
        CControl::endEdit();
    }

    void valueChanged() override {
        if (suppressNotify_) return;
        if (controller_) {
            controller_->setParamNormalized(id_, getValue());
            controller_->performEdit(id_, getValue());
        }
    }

    void resetToDefault() {
        if (!isEditing()) beginEdit();
        suppressNotify_ = true;
        setValue(getDefaultValue());
        suppressNotify_ = false;
        valueChanged();
        if (isEditing()) endEdit();
        invalid();
    }

    void syncFromController() {
        if (!controller_ || isEditing()) return;
        const float norm = static_cast<float>(controller_->getParamNormalized(id_));
        if (std::abs(norm - getValue()) > 1e-5f) {
            suppressNotify_ = true;
            setValue(norm);
            suppressNotify_ = false;
            setDirty(true);
        }
    }

private:
    EditController* controller_;
    ParamID id_;
    std::string label_;
    CColor accent_;
    CCoord dragStartY_ = 0.f;
    float dragStartValue_ = 0.f;
    bool suppressNotify_ = false;
};

class HorizontalFader : public CControl {
public:
    HorizontalFader(const CRect& size, EditController* controller, ParamID id)
    : CControl(size, nullptr, static_cast<int32_t>(id))
    , controller_(controller)
    , id_(id) {
        setMin(0.f);
        setMax(1.f);
        bind();
    }

    CLASS_METHODS_NOCOPY(HorizontalFader, CControl)

    void bind() {
        const float def = static_cast<float>(plainToNormalized(id_, paramInfo(id_).defaultPlain));
        suppressNotify_ = true;
        setDefaultValue(def);
        setValue(controller_ ? static_cast<float>(controller_->getParamNormalized(id_)) : def);
        suppressNotify_ = false;
        invalid();
    }

    void draw(CDrawContext* context) override {
        const CRect r = getViewSize();
        const CCoord pad = 7.0;
        const CCoord cy = (r.top + r.bottom) * 0.5f;
        const CRect track(r.left + pad, cy - 5.0, r.right - pad, cy + 5.0);

        // Dark plate keeps the fader readable over every bottle stage.
        context->setFillColor(CColor(16, 16, 22, 205));
        context->drawRect(r, kDrawFilled);
        context->setFrameColor(CColor(236, 236, 244, 90));
        context->setLineWidth(1.f);
        context->drawRect(r, kDrawStroked);

        context->setFillColor(CColor(8, 8, 12, 235));
        context->drawRect(track, kDrawFilled);
        context->setFrameColor(CColor(236, 236, 244, 160));
        context->drawRect(track, kDrawStroked);

        const float t = std::clamp(getValue(), 0.f, 1.f);
        const CCoord thumbX = track.left + t * track.getWidth();
        if (thumbX > track.left + 1.0) {
            context->setFillColor(kHotSauce);
            context->drawRect(CRect(track.left + 1.0, track.top + 1.0, thumbX, track.bottom - 1.0),
                              kDrawFilled);
        }

        const CRect thumb(thumbX - 6.0, r.top + 2.0, thumbX + 6.0, r.bottom - 2.0);
        context->setFillColor(CColor(8, 8, 12, 140));
        context->drawRect(CRect(thumb.left + 1.5, thumb.top + 1.5, thumb.right + 1.5,
                                thumb.bottom + 1.5), kDrawFilled);
        context->setFillColor(kText);
        context->drawRect(thumb, kDrawFilled);
        context->setFrameColor(kHotSauce);
        context->setLineWidth(2.f);
        context->drawRect(thumb, kDrawStroked);
    }

    float valueFromX(CCoord x) const {
        const CRect r = getViewSize();
        const CCoord left = r.left + 7.0;
        const CCoord width = std::max<CCoord>(1.0, r.getWidth() - 14.0);
        return static_cast<float>(std::clamp((x - left) / width, 0.0, 1.0));
    }

    void onMouseDownEvent(MouseDownEvent& event) override {
        if (event.buttonState.isLeft()) {
            if (!isEditing()) beginEdit();
            dragStartX_ = event.mousePosition.x;
            dragStartValue_ = getValue();
            setValue(valueFromX(event.mousePosition.x));
            valueChanged();
            invalid();
            event.consumed = true;
        } else if (event.buttonState.isRight()) {
            resetToDefault();
            event.consumed = true;
        }
    }

    void onMouseMoveEvent(MouseMoveEvent& event) override {
        if (!isEditing() || !event.buttonState.has(MouseButton::Left)) return;
        if (event.modifiers.is(ModifierKey::Shift)) {
            const CCoord width = std::max<CCoord>(1.0, getViewSize().getWidth() - 14.0);
            const float delta =
                static_cast<float>((event.mousePosition.x - dragStartX_) / width) * 0.2f;
            setValue(std::clamp(dragStartValue_ + delta, 0.f, 1.f));
        } else {
            setValue(valueFromX(event.mousePosition.x));
        }
        valueChanged();
        invalid();
        event.consumed = true;
    }

    void onMouseUpEvent(MouseUpEvent& event) override {
        if (isEditing()) {
            endEdit();
            event.consumed = true;
        }
    }

    void onMouseCancelEvent(MouseCancelEvent& event) override {
        if (isEditing()) {
            suppressNotify_ = true;
            setValue(dragStartValue_);
            suppressNotify_ = false;
            valueChanged();
            endEdit();
            event.consumed = true;
        }
    }

    void onMouseWheelEvent(MouseWheelEvent& event) override {
        const float newValue =
            std::clamp(getValue() + static_cast<float>(event.deltaY) * 0.02f, 0.f, 1.f);
        const bool wasEditing = isEditing();
        if (!wasEditing) beginEdit();
        setValue(newValue);
        valueChanged();
        if (!wasEditing) endEdit();
        invalid();
        event.consumed = true;
    }

    void beginEdit() override {
        CControl::beginEdit();
        if (controller_) controller_->beginEdit(id_);
    }

    void endEdit() override {
        if (controller_) controller_->endEdit(id_);
        CControl::endEdit();
    }

    void valueChanged() override {
        if (suppressNotify_) return;
        if (controller_) {
            controller_->setParamNormalized(id_, getValue());
            controller_->performEdit(id_, getValue());
        }
    }

    void resetToDefault() {
        if (!isEditing()) beginEdit();
        suppressNotify_ = true;
        setValue(getDefaultValue());
        suppressNotify_ = false;
        valueChanged();
        if (isEditing()) endEdit();
        invalid();
    }

    void syncFromController() {
        if (!controller_ || isEditing()) return;
        const float norm = static_cast<float>(controller_->getParamNormalized(id_));
        if (std::abs(norm - getValue()) > 1e-5f) {
            suppressNotify_ = true;
            setValue(norm);
            suppressNotify_ = false;
            setDirty(true);
        }
    }

private:
    EditController* controller_;
    ParamID id_;
    CCoord dragStartX_ = 0.0;
    float dragStartValue_ = 0.0f;
    bool suppressNotify_ = false;
};

class ChoiceButton : public CControl {
public:
    ChoiceButton(const CRect& size, EditController* controller, ParamID id,
                 int valueIndex, const std::string& label, CColor accent)
    : CControl(size, nullptr, static_cast<int32_t>(id))
    , controller_(controller)
    , id_(id)
    , valueIndex_(valueIndex)
    , label_(label)
    , accent_(accent) {
        bind(id);
    }

    CLASS_METHODS_NOCOPY(ChoiceButton, CControl)

    void bind(ParamID id) {
        id_ = id;
        setValueNormalized(controller_
            ? static_cast<float>(controller_->getParamNormalized(id_))
            : static_cast<float>(plainToNormalized(id_, valueIndex_)));
        invalid();
    }

    void rebindPad(int pad) {
        if (isPadParam(id_)) bind(padParam(pad, paramIndex(id_)));
    }

    void draw(CDrawContext* context) override {
        const bool selected =
            static_cast<int>(std::lround(normalizedToPlain(id_, getValueNormalized()))) == valueIndex_;

        const CRect r = getViewSize();
        context->setFillColor(selected ? accent_ : CColor(38, 38, 48));
        context->drawRect(r, kDrawFilled);
        context->setFrameColor(selected ? kText : kPanelBorder);
        context->setLineWidth(1.f);
        context->drawRect(r, kDrawStroked);
        context->setFont(fontLabel);
        context->setFontColor(selected ? CColor(14, 14, 20) : kText);
        context->drawString(label_.c_str(), r, kCenterText);
    }

    void onMouseDownEvent(MouseDownEvent& event) override {
        if (!event.buttonState.isLeft()) return;
        const float norm = static_cast<float>(plainToNormalized(id_, valueIndex_));
        if (controller_) {
            controller_->beginEdit(id_);
            controller_->setParamNormalized(id_, norm);
            controller_->performEdit(id_, norm);
            controller_->endEdit(id_);
        }
        setValueNormalized(norm);
        invalid();
        if (getParentView()) getParentView()->invalid();
        event.consumed = true;
    }

    void syncFromController() {
        if (!controller_) return;
        const float norm = static_cast<float>(controller_->getParamNormalized(id_));
        if (std::abs(norm - getValueNormalized()) > 1e-5f) {
            setValueNormalized(norm);
            setDirty(true);
        }
    }

private:
    EditController* controller_;
    ParamID id_;
    int valueIndex_;
    std::string label_;
    CColor accent_;
};

class PadGrid : public CView {
public:
    PadGrid(const CRect& size, std::function<void(int, float)> onSelect)
    : CView(size), onSelect_(std::move(onSelect)) {
        for (int i = 0; i < kNumPadFaces; ++i) {
            faces_[static_cast<size_t>(i)] =
                VSTGUI::owned(new CBitmap(CResourceDescription(kPadFaces[i].fileName)));
        }
    }

    CLASS_METHODS_NOCOPY(PadGrid, CView)

    void setSelected(int pad) {
        if (selected_ != pad) {
            selected_ = pad;
            invalid();
        }
    }

    void setActivityMask(uint16_t mask) {
        if (activityMask_ == mask) return;
        activityMask_ = mask;
        invalid();
    }

    // Each parameter carries four 4-bit per-pad trigger counters. Every trigger
    // changes its pad's nibble, so retriggers are detected even while the pad is
    // still lit. Counters only ever increase, so a change means a new trigger.
    void setTriggerCounters(const std::array<uint16_t, kNumTriggerParams>& packed) {
        if (!triggerCountersValid_) {
            triggerCounters_ = packed;
            triggerCountersValid_ = true;
            return;
        }
        uint16_t triggered = 0;
        for (int g = 0; g < kNumTriggerParams; ++g) {
            const uint16_t before = triggerCounters_[static_cast<size_t>(g)];
            const uint16_t now = packed[static_cast<size_t>(g)];
            if (before == now) continue;
            for (int slot = 0; slot < kTriggerPadsPerParam; ++slot) {
                const int shift = slot * 4;
                if (((before >> shift) & 0x0Fu) != ((now >> shift) & 0x0Fu)) {
                    const int pad = g * kTriggerPadsPerParam + slot;
                    triggered = static_cast<uint16_t>(triggered | (1u << pad));
                }
            }
            triggerCounters_[static_cast<size_t>(g)] = now;
        }
        for (int i = 0; i < kNumPads; ++i) {
            if ((triggered & (1u << i)) != 0) startAnimation(i);
        }
    }

    void startCatBlast() {
        catBlastActive_ = true;
        catBlastTicks_ = kCatBlastTicks;
        catBlastTick_ = 0;
        catBlastSeed_ = catBlastSeed_ * 1664525u + 1013904223u;
        if (catBlastSeed_ == 0) catBlastSeed_ = 1u;
        for (int i = 0; i < kNumPads; ++i) startAnimation(i);
        invalid();
    }

    // Meow only animates the five animated cat pads; the staggered audio
    // triggers restart each pad's animation again as its meow starts.
    void startMeow() {
        for (int pad : kAnimatedCatPads) startAnimation(pad);
        invalid();
    }

    bool isCatBlasting() const { return catBlastActive_; }

    void flash(int pad) {
        flashPad_ = pad;
        flashTicks_ = 8;
        startAnimation(pad);
        invalid();
    }

    void tick() {
        bool redraw = false;
        if (flashTicks_ > 0) {
            if (--flashTicks_ == 0) flashPad_ = -1;
            redraw = true;
        }
        if (catBlastActive_) {
            if (--catBlastTicks_ <= 0) {
                catBlastActive_ = false;
                catBlastTicks_ = 0;
            }
            ++catBlastTick_;
            redraw = true;
        }
        for (int i = 0; i < kNumPads; ++i) {
            auto& state = animation_[static_cast<size_t>(i)];
            if (!state.playing) continue;
            if (state.frame + 1 >= faceForPad(i).frames) {
                if (catBlastActive_) {
                    state.frame = 0; // keep animated cats looping during the blast
                } else {
                    state = PadAnimation{}; // finished: back to the rest frame
                }
            } else {
                ++state.frame;
            }
            redraw = true;
        }
        if (redraw) invalid();
    }

    void draw(CDrawContext* context) override {
        const CRect r = getViewSize();
        context->setFillColor(kPanel);
        context->drawRect(r, kDrawFilled);
        context->setFrameColor(kPanelBorder);
        context->setLineWidth(1.f);
        context->drawRect(r, kDrawStroked);

        for (int i = 0; i < kNumPads; ++i) {
            const CRect cell = padRect(i);
            const bool selected = i == selected_;
            const bool flashing = i == flashPad_ && flashTicks_ > 0;
            const bool sounding = (activityMask_ & (1u << i)) != 0;
            const bool blasting = catBlastActive_;
            const bool lit = selected || flashing || sounding || blasting;
            CColor accent = selected ? kTransientAccent
                                     : (sounding ? kBodyAccent : kAccent);
            CColor blastColor = accent;
            int blastAlpha = 0;
            if (blasting) {
                static const CColor kBlastPalette[] = {
                    CColor(255, 66, 52),  CColor(255, 204, 0),  CColor(64, 232, 255),
                    CColor(94, 230, 200), CColor(255, 122, 69), CColor(190, 96, 255),
                    CColor(92, 255, 120), CColor(255, 255, 255),
                };
                constexpr uint32_t kPaletteCount =
                    static_cast<uint32_t>(sizeof(kBlastPalette) / sizeof(kBlastPalette[0]));
                const uint32_t h = blastHash(i);
                blastColor = kBlastPalette[h % kPaletteCount];
                blastAlpha = 120 + static_cast<int>((h >> 8) % 96);
                accent = blastColor;
            }

            context->setFillColor(blasting ? CColor(18, 18, 26)
                                    : selected ? kTransientAccent
                                    : sounding ? kBodyAccent
                                    : flashing ? kAccent
                                               : kPadIdle);
            context->drawRect(cell, kDrawFilled);

            const int faceIndex = i % kNumPadFaces;
            const PadFace& face = kPadFaces[faceIndex];
            CBitmap* bitmap = faces_[static_cast<size_t>(faceIndex)];
            const bool hasFace = bitmap != nullptr && bitmap->isLoaded();
            if (hasFace) {
                const auto& state = animation_[static_cast<size_t>(i)];
                const int frame = state.playing ? state.frame : 0;
                const int col = frame % face.framesPerRow;
                const int row = frame / face.framesPerRow;
                const CPoint source(col * kFaceWidth, row * kFaceHeight);
                // The Win32/D2D backend draws bitmaps at natural pixel size and
                // ignores the dest rect size, so scale the 2x frame down onto the
                // cell with a draw transform.
                const CGraphicsTransform transform =
                    CGraphicsTransform()
                        .scale(cell.getWidth() / kFaceWidth, cell.getHeight() / kFaceHeight)
                        .translate(cell.left, cell.top);
                {
                    CDrawContext::Transform transformGuard(*context, transform);
                    context->drawBitmap(bitmap, CRect(0, 0, kFaceWidth, kFaceHeight), source);
                }
            }

            if (blasting || (hasFace && lit)) {
                // State tint, or a per-tick flash color during Cat Blast.
                const CColor tint = blasting ? blastColor : accent;
                const int alpha = blasting ? blastAlpha : 110;
                context->setFillColor(CColor(tint.red, tint.green, tint.blue, alpha));
                context->drawRect(cell, kDrawFilled);
            }

            context->setFrameColor(blasting ? CColor(255, 255, 255)
                                            : (lit ? (hasFace ? accent : kText) : kPanelBorder));
            context->setLineWidth(blasting ? 3.f : (lit ? 2.f : 1.f));
            context->drawRect(cell, kDrawStroked);

            char label[16];
            std::snprintf(label, sizeof(label), "PAD %d", i + 1);
            char note[24];
            std::snprintf(note, sizeof(note), "NOTE %d", kPadBaseNote + i);

            const CRect labelRect(cell.left, cell.top + 8, cell.right, cell.top + 28);
            const CRect noteRect(cell.left, cell.top + 28, cell.right, cell.top + 42);
            if (hasFace) {
                // White text with a dark drop shadow stays readable over the artwork.
                const CColor shadow(8, 8, 12, 190);
                context->setFont(fontPad);
                context->setFontColor(shadow);
                context->drawString(label, CRect(labelRect.left + 1, labelRect.top + 1,
                                                 labelRect.right + 1, labelRect.bottom + 1), kCenterText);
                context->setFontColor(kText);
                context->drawString(label, labelRect, kCenterText);

                context->setFont(fontPadSmall);
                context->setFontColor(shadow);
                context->drawString(note, CRect(noteRect.left + 1, noteRect.top + 1,
                                                noteRect.right + 1, noteRect.bottom + 1), kCenterText);
                context->setFontColor(CColor(222, 222, 234));
                context->drawString(note, noteRect, kCenterText);
            } else {
                context->setFont(fontPad);
                context->setFontColor(lit ? CColor(13, 13, 18) : kText);
                context->drawString(label, labelRect, kCenterText);
                context->setFont(fontPadSmall);
                context->setFontColor(lit ? CColor(13, 13, 18) : kDimText);
                context->drawString(note, noteRect, kCenterText);
            }
        }

        char footer[80];
        std::snprintf(footer, sizeof(footer), "EDITING PAD %d  -  MIDI NOTES %d..%d",
                      selected_ + 1, kPadBaseNote, kPadBaseNote + kNumPads - 1);
        context->setFont(fontSection);
        context->setFontColor(kDimText);
        context->drawString(footer, CRect(r.left + 8, r.bottom - 20, r.right - 8, r.bottom - 4), kLeftText);
    }

    void onMouseDownEvent(MouseDownEvent& event) override {
        if (!event.buttonState.isLeft()) return;
        for (int i = 0; i < kNumPads; ++i) {
            const CRect cell = padRect(i);
            if (rectContains(cell, event.mousePosition)) {
                selected_ = i;
                const float relative = static_cast<float>(
                    (event.mousePosition.y - cell.top) / std::max<CCoord>(1.0, cell.getHeight()));
                const float velocity = 0.35f + 0.65f * std::clamp(relative, 0.f, 1.f);
                flash(i);
                if (onSelect_) onSelect_(i, velocity);
                event.consumed = true;
                return;
            }
        }
    }

private:
    struct PadAnimation {
        int frame = 0;
        bool playing = false;
    };

    static const PadFace& faceForPad(int pad) {
        return kPadFaces[static_cast<size_t>(pad % kNumPadFaces)];
    }

    uint32_t blastHash(int pad) const {
        return hash32(catBlastSeed_ ^ (catBlastTick_ * 0x9E3779B1u) ^
                      (static_cast<uint32_t>(pad + 1) * 0x85EBCA6Bu));
    }

    void startAnimation(int pad) {
        if (pad < 0 || pad >= kNumPads) return;
        if (faceForPad(pad).frames <= 1) return; // static faces do not animate
        animation_[static_cast<size_t>(pad)] = PadAnimation{0, true};
        invalid();
    }

    CRect padRect(int i) const {
        const CRect r = getViewSize();
        const CCoord gap = 8;
        const CCoord footer = 24;
        const CCoord cellW = (r.getWidth() - 3 * gap) / 4;
        const CCoord cellH = (r.getHeight() - footer - 3 * gap) / 4;
        const int col = i % 4;
        const int row = 3 - i / 4; // pad 1 bottom-left, pad 16 top-right
        const CCoord x = r.left + col * (cellW + gap);
        const CCoord y = r.top + row * (cellH + gap);
        return CRect(x, y, x + cellW, y + cellH);
    }

    static constexpr int kCatBlastTicks = 40; // 40 x 50 ms editor ticks = 2 s

    int selected_ = 0;
    int flashPad_ = -1;
    int flashTicks_ = 0;
    uint16_t activityMask_ = 0;
    std::array<uint16_t, kNumTriggerParams> triggerCounters_{};
    bool triggerCountersValid_ = false;
    bool catBlastActive_ = false;
    int catBlastTicks_ = 0;
    uint32_t catBlastTick_ = 0;
    uint32_t catBlastSeed_ = 0x51ED270Bu;
    std::array<SharedPointer<CBitmap>, kNumPadFaces> faces_{};
    std::array<PadAnimation, kNumPads> animation_{};
    std::function<void(int, float)> onSelect_;
};

class HotSaucePanel : public CView {
public:
    explicit HotSaucePanel(const CRect& size) : CView(size) {
        setMouseEnabled(false);
        for (int i = 0; i < kNumHotSauceStages; ++i) {
            char name[16];
            std::snprintf(name, sizeof(name), "%03d.png", i);
            images_[static_cast<size_t>(i)] =
                VSTGUI::owned(new CBitmap(CResourceDescription(name)));
        }
    }

    CLASS_METHODS_NOCOPY(HotSaucePanel, CView)

    void setStage(int stage) {
        stage = std::clamp(stage, 0, kNumHotSauceStages - 1);
        if (stage_ == stage) return;
        stage_ = stage;
        invalid();
    }

    void draw(CDrawContext* context) override {
        const CRect r = getViewSize();
        context->setFillColor(CColor(250, 250, 252));
        context->drawRect(r, kDrawFilled);

        CBitmap* bitmap = images_[static_cast<size_t>(stage_)];
        if (bitmap != nullptr && bitmap->isLoaded()) {
            // The bottle artwork is 1792x576 (3.11:1). Fit it to the panel width
            // and center it vertically so the spray at the left edge is never
            // cropped. The D2D backend needs a transform to scale bitmaps.
            constexpr float kSourceW = 1792.0f;
            constexpr float kSourceH = 576.0f;
            const float scale = static_cast<float>(r.getWidth()) / kSourceW;
            const CCoord top = r.top + (r.getHeight() - kSourceH * scale) * 0.5;
            const CGraphicsTransform transform =
                CGraphicsTransform().scale(scale, scale).translate(r.left, top);
            CDrawContext::Transform transformGuard(*context, transform);
            context->drawBitmap(bitmap, CRect(0, 0, kSourceW, kSourceH));
        }

        context->setFrameColor(kPanelBorder);
        context->setLineWidth(1.f);
        context->drawRect(r, kDrawStroked);
    }

private:
    std::array<SharedPointer<CBitmap>, kNumHotSauceStages> images_{};
    int stage_ = 0;
};

class CatBlastButton : public CView {
public:
    CatBlastButton(const CRect& size, std::function<void()> onTrigger)
    : CView(size), onTrigger_(std::move(onTrigger)) {}

    CLASS_METHODS_NOCOPY(CatBlastButton, CView)

    void setActive(bool active) {
        if (active_ == active) return;
        active_ = active;
        invalid();
    }

    void draw(CDrawContext* context) override {
        const CRect r = getViewSize();
        context->setFillColor(active_ ? kHotSauce : CColor(92, 30, 22));
        context->drawRect(r, kDrawFilled);
        context->setFrameColor(active_ ? CColor(255, 244, 220) : kHotSauce);
        context->setLineWidth(active_ ? 3.f : 2.f);
        context->drawRect(r, kDrawStroked);
        context->setFont(fontBlast);
        context->setFontColor(active_ ? CColor(18, 10, 8) : CColor(255, 214, 196));
        context->drawString("CAT BLAST", r, kCenterText);
    }

    void onMouseDownEvent(MouseDownEvent& event) override {
        if (!event.buttonState.isLeft()) return;
        if (onTrigger_) onTrigger_();
        event.consumed = true;
    }

private:
    std::function<void()> onTrigger_;
    bool active_ = false;
};

class MeowButton : public CView {
public:
    MeowButton(const CRect& size, std::function<void()> onTrigger)
    : CView(size), onTrigger_(std::move(onTrigger)) {}

    CLASS_METHODS_NOCOPY(MeowButton, CView)

    void setActive(bool active) {
        if (active_ == active) return;
        active_ = active;
        invalid();
    }

    void draw(CDrawContext* context) override {
        const CRect r = getViewSize();
        context->setFillColor(active_ ? CColor(255, 188, 92) : CColor(72, 46, 20));
        context->drawRect(r, kDrawFilled);
        context->setFrameColor(active_ ? CColor(255, 246, 224) : CColor(255, 188, 92));
        context->setLineWidth(active_ ? 3.f : 2.f);
        context->drawRect(r, kDrawStroked);
        context->setFont(fontBlast);
        context->setFontColor(active_ ? CColor(26, 14, 6) : CColor(255, 224, 170));
        context->drawString("MEOW", r, kCenterText);
    }

    void onMouseDownEvent(MouseDownEvent& event) override {
        if (!event.buttonState.isLeft()) return;
        if (onTrigger_) onTrigger_();
        event.consumed = true;
    }

private:
    std::function<void()> onTrigger_;
    bool active_ = false;
};

class BackgroundView : public CView {
public:
    BackgroundView(const CRect& size) : CView(size) { setMouseEnabled(false); }

    CLASS_METHODS_NOCOPY(BackgroundView, CView)

    void draw(CDrawContext* context) override {
        const CRect r = getViewSize();
        context->setFillColor(kBackground);
        context->drawRect(r, kDrawFilled);

        context->setFont(fontTitle);
        context->setFontColor(kText);
        context->drawString("CATBLASTER", CRect(20, 8, 300, 40), kLeftText);
        context->setFont(fontLabel);
        context->setFontColor(kDimText);
        context->drawString("16-PAD DRUM SYNTHESIZER  /  BODY + INDEPENDENT TRANSIENT",
                            CRect(206, 20, 800, 38), kLeftText);
        context->drawString("Drag knobs vertically (Shift = fine, right-click = reset)",
                            CRect(680, 20, 1064, 38), kRightText);

        const CRect padsPanel(16, 62, 464, 808);
        const CRect bodyPanel(474, 62, 1064, 280);
        const CRect transientPanel(474, 290, 1064, 520);
        const CRect hotSauceAdjustPanel(474, 530, 1064, 584);

        auto panel = [&](const CRect& pr, const char* title, CColor accent) {
            context->setFillColor(kPanel);
            context->drawRect(pr, kDrawFilled);
            context->setFrameColor(kPanelBorder);
            context->setLineWidth(1.f);
            context->drawRect(pr, kDrawStroked);
            context->setFont(fontSection);
            context->setFontColor(accent);
            context->drawString(title, CRect(pr.left + 10, pr.top + 5, pr.right - 10, pr.top + 22), kLeftText);
        };
        panel(padsPanel, "PADS", kAccent);
        panel(bodyPanel, "BODY OSCILLATOR", kBodyAccent);
        panel(transientPanel, "TRANSIENT GENERATOR  (INDEPENDENT)", kTransientAccent);

        // Hot Sauce adjustment panel: a plain frame around the horizontal fader
        // (no label or readout text). The bottle artwork panel sits below it
        // and is drawn entirely by HotSaucePanel.
        context->setFillColor(kPanel);
        context->drawRect(hotSauceAdjustPanel, kDrawFilled);
        context->setFrameColor(kPanelBorder);
        context->setLineWidth(1.f);
        context->drawRect(hotSauceAdjustPanel, kDrawStroked);

        context->setFont(fontLabel);
        context->setFontColor(kDimText);
        context->drawString("OSC SHAPE", CRect(486, 90, 620, 106), kLeftText);
        context->drawString("OSC SHAPE", CRect(486, 318, 620, 334), kLeftText);
        context->drawString("NOISE TYPE", CRect(486, 362, 620, 378), kLeftText);
        // The pads info block is replaced by the MEOW and CAT BLAST buttons.
    }
};

} // namespace bbeditor

using namespace bbeditor;

CatBlasterEditor::CatBlasterEditor(void* controllerPtr)
: VSTGUIEditor(controllerPtr, new ViewRect(0, 0, kEditorWidth, kEditorHeight)) {
    setIdleRate(50);
}

CatBlasterEditor::~CatBlasterEditor() {
    knobs_.clear();
    choiceButtons_.clear();
    padGrid_ = nullptr;
    hotPanel_ = nullptr;
    hotFader_ = nullptr;
    catBlastButton_ = nullptr;
    meowButton_ = nullptr;
}

bool PLUGIN_API CatBlasterEditor::open(void* parent, const PlatformType& platformType) {
    frame = new CFrame(CRect(0, 0, kEditorWidth, kEditorHeight), this);
    buildUI();
    frame->open(parent, platformType);
    return true;
}

void PLUGIN_API CatBlasterEditor::close() {
    knobs_.clear();
    choiceButtons_.clear();
    padGrid_ = nullptr;
    hotPanel_ = nullptr;
    hotFader_ = nullptr;
    catBlastButton_ = nullptr;
    meowButton_ = nullptr;
    if (frame) {
        frame->forget();
        frame = nullptr;
    }
}

CMessageResult CatBlasterEditor::notify(CBaseObject* sender, const char* message) {
    if (message == CVSTGUITimer::kMsgTimer) {
        if (frame) {
            frame->idle();
            refreshControls();
        }
        return kMessageNotified;
    }
    return VSTGUIEditor::notify(sender, message);
}

void CatBlasterEditor::buildUI() {
    if (!frame) return;

    frame->addView(new BackgroundView(CRect(0, 0, kEditorWidth, kEditorHeight)));

    hotPanel_ = new HotSaucePanel(CRect(474, 594, 1064, 808));
    frame->addView(hotPanel_);

    padGrid_ = new PadGrid(CRect(26, 82, 454, 506), [this](int pad, float velocity) {
        selectPad(pad);
        previewPad(pad, velocity);
    });
    frame->addView(padGrid_);

    auto addKnob = [&](const CRect& rect, ParamID id, const char* label, CColor accent) {
        auto* knob = new Knob(rect, controller, id, label, accent);
        frame->addView(knob);
        knobs_.push_back(knob);
    };
    auto addChoice = [&](const CRect& rect, ParamID id, int index, const char* label, CColor accent) {
        auto* button = new ChoiceButton(rect, controller, id, index, label, accent);
        frame->addView(button);
        choiceButtons_.push_back(button);
    };

    // Pad FX + master. Hot Sauce is a horizontal fader in its own panel below
    // the Transient Generator; the bottle artwork panel beneath it is the
    // reactive RMS meter (no label/readout text on either panel).
    addKnob(CRect(30, 550, 170, 670), padParam(0, kFold), "Fold", kAccent);
    addKnob(CRect(170, 550, 310, 670), padParam(0, kCrush), "Crush", kAccent);
    addKnob(CRect(310, 550, 450, 670), pMasterVolume, "Master", kAccent);
    hotFader_ = new HorizontalFader(CRect(494, 542, 1044, 572), controller, pHotSauce);
    frame->addView(hotFader_);

    meowButton_ = new MeowButton(CRect(26, 686, 454, 726), [this]() { triggerMeow(); });
    frame->addView(meowButton_);

    catBlastButton_ =
        new CatBlastButton(CRect(26, 734, 454, 782), [this]() { triggerCatBlast(); });
    frame->addView(catBlastButton_);

    // Body.
    static const char* const kShapeLabels[] = {"Sine", "Tri", "Saw", "Rev", "Sqr"};
    for (int i = 0; i < kNumShapes; ++i) {
        addChoice(CRect(486 + i * 56, 108, 486 + i * 56 + 52, 130),
                  padParam(0, kBShape), i, kShapeLabels[i], kBodyAccent);
    }
    addKnob(CRect(486, 140, 596, 270), padParam(0, kBPitch), "Pitch", kBodyAccent);
    addKnob(CRect(596, 140, 706, 270), padParam(0, kBSweep), "Sweep", kBodyAccent);
    addKnob(CRect(706, 140, 816, 270), padParam(0, kBDecay), "Decay", kBodyAccent);
    addKnob(CRect(816, 140, 926, 270), padParam(0, kBLevel), "Level", kBodyAccent);

    // Transient.
    for (int i = 0; i < kNumShapes; ++i) {
        addChoice(CRect(486 + i * 56, 336, 486 + i * 56 + 52, 358),
                  padParam(0, kTShape), i, kShapeLabels[i], kTransientAccent);
    }
    static const char* const kNoiseLabels[] = {"White", "Pink", "Brown"};
    for (int i = 0; i < kNumNoiseTypes; ++i) {
        addChoice(CRect(486 + i * 66, 380, 486 + i * 66 + 62, 402),
                  padParam(0, kTNoise), i, kNoiseLabels[i], kTransientAccent);
    }
    addKnob(CRect(486, 410, 590, 510), padParam(0, kTLength), "Length", kTransientAccent);
    addKnob(CRect(598, 410, 702, 510), padParam(0, kTPitch), "Pitch", kTransientAccent);
    addKnob(CRect(710, 410, 814, 510), padParam(0, kTMix), "Noise Mix", kTransientAccent);
    addKnob(CRect(822, 410, 926, 510), padParam(0, kTShaping), "Shaping", kTransientAccent);
    addKnob(CRect(934, 410, 1038, 510), padParam(0, kTLevel), "Level", kTransientAccent);

    refreshControls();
}

void CatBlasterEditor::selectPad(int pad) {
    selectedPad_ = std::clamp(pad, 0, kNumPads - 1);
    if (padGrid_) padGrid_->setSelected(selectedPad_);
    for (auto* knob : knobs_) knob->rebindPad(selectedPad_);
    for (auto* button : choiceButtons_) button->rebindPad(selectedPad_);
}

void CatBlasterEditor::previewPad(int pad, float velocity) {
    if (!controller) return;

    auto* component = static_cast<ComponentBase*>(controller);
    IMessage* message = component->allocateMessage();
    if (!message) return;

    message->setMessageID("CatBlasterPadPreview");
    if (IAttributeList* attributes = message->getAttributes()) {
        attributes->setInt("pad", pad);
        attributes->setFloat("velocity", static_cast<double>(velocity));
    }

    component->sendMessage(message);
    message->release();
}

void CatBlasterEditor::triggerCatBlast() {
    if (padGrid_) padGrid_->startCatBlast();
    if (catBlastButton_) catBlastButton_->setActive(true);
    if (!controller) return;

    auto* component = static_cast<ComponentBase*>(controller);
    IMessage* message = component->allocateMessage();
    if (!message) return;
    message->setMessageID("CatBlasterCatBlast");
    const tresult sent = component->sendMessage(message);
    message->release();
    if (sent == kResultTrue) ++pendingLocalCatBlasts_;
}

void CatBlasterEditor::triggerMeow() {
    if (padGrid_) padGrid_->startMeow();
    if (meowButton_) meowButton_->setActive(true);
    meowVisualTicks_ = kMeowVisualTicks;
    if (!controller) return;

    auto* component = static_cast<ComponentBase*>(controller);
    IMessage* message = component->allocateMessage();
    if (!message) return;
    message->setMessageID("CatBlasterMeow");
    const tresult sent = component->sendMessage(message);
    message->release();
    if (sent == kResultTrue) ++pendingLocalMeows_;
}

void CatBlasterEditor::refreshControls() {
    if (!controller) return;
    for (auto* knob : knobs_) knob->syncFromController();
    for (auto* button : choiceButtons_) button->syncFromController();
    if (hotFader_) hotFader_->syncFromController();
    if (padGrid_) {
        const double activity = controller->getParamNormalized(pPadActivity);
        const auto mask = static_cast<uint16_t>(
            std::lround(normalizedToPlain(pPadActivity, activity)));
        std::array<uint16_t, kNumTriggerParams> triggers{};
        for (int g = 0; g < kNumTriggerParams; ++g) {
            const ParamID id = static_cast<ParamID>(pPadTrigger0 + g);
            const double norm = controller->getParamNormalized(id);
            triggers[static_cast<size_t>(g)] = static_cast<uint16_t>(
                std::lround(normalizedToPlain(id, norm)));
        }
        // Advance running animations first so a trigger detected below starts
        // on frame 0 and gets a full tick before it advances.
        padGrid_->tick();
        padGrid_->setActivityMask(mask);
        padGrid_->setTriggerCounters(triggers);

        // Cat Blast feedback counter: catches MIDI note 52 / host triggers.
        // Local button clicks already started the visual, so consume the echo
        // of those presses instead of restarting the same burst a tick later.
        const uint16_t blastCounter = static_cast<uint16_t>(std::lround(
            normalizedToPlain(pCatBlast, controller->getParamNormalized(pCatBlast))));
        if (catBlastCounterValid_) {
            const uint16_t diff = static_cast<uint16_t>(blastCounter - catBlastCounter_);
            if (diff != 0) {
                catBlastCounter_ = blastCounter;
                int external = static_cast<int>(diff);
                if (pendingLocalCatBlasts_ > 0) {
                    const int consumed = std::min(pendingLocalCatBlasts_, external);
                    pendingLocalCatBlasts_ -= consumed;
                    external -= consumed;
                }
                if (external > 0) padGrid_->startCatBlast();
            }
        } else {
            catBlastCounterValid_ = true;
            catBlastCounter_ = blastCounter;
        }

        // Meow feedback counter: catches MIDI note 53 / host triggers. Local
        // button clicks already started the visual, so consume the echo of
        // those presses instead of restarting the sequence a tick later.
        const uint16_t meowCounter = static_cast<uint16_t>(std::lround(
            normalizedToPlain(pMeow, controller->getParamNormalized(pMeow))));
        if (meowCounterValid_) {
            const uint16_t diff = static_cast<uint16_t>(meowCounter - meowCounter_);
            if (diff != 0) {
                meowCounter_ = meowCounter;
                int external = static_cast<int>(diff);
                if (pendingLocalMeows_ > 0) {
                    const int consumed = std::min(pendingLocalMeows_, external);
                    pendingLocalMeows_ -= consumed;
                    external -= consumed;
                }
                if (external > 0) {
                    padGrid_->startMeow();
                    meowVisualTicks_ = kMeowVisualTicks;
                }
            }
        } else {
            meowCounterValid_ = true;
            meowCounter_ = meowCounter;
        }
        if (meowVisualTicks_ > 0) --meowVisualTicks_;
        if (meowButton_) meowButton_->setActive(meowVisualTicks_ > 0);

        // Hot Sauce bottle stage follows the smoothed final-output RMS.
        const double outputLevel = normalizedToPlain(
            pOutputRms, controller->getParamNormalized(pOutputRms));
        hotStage_ = nextHotStage(hotStage_, outputLevel);
        if (hotPanel_) hotPanel_->setStage(hotStage_);

        if (catBlastButton_) catBlastButton_->setActive(padGrid_->isCatBlasting());
    }
}

} // namespace Vst
} // namespace Steinberg
