#pragma once
#include "Common.h"

namespace stvox
{

/** ST Vox's card in the multiview (st::MultiView via StVoxProcessor::createStripView). Small: the note being sung and how far
    Tune moves it. Otherwise the last seconds as notes: the notes of the scale as bars, the voice as it is sung in purple,
    as it comes out in warm white. The open card adds the key (click it) and the main knob of the stages. */
class StripView : public st::CardView
{
public:
    explicit StripView (StVoxProcessor&);

private:
    StVoxProcessor& proc;
    juce::String note;
    float cents = 0.0f, presence = 0.0f, middle = 60.0f;      // middle: the note in the middle of the picture
    uint32_t seen = 0;
    double head = 0.0;                                        // the frame at the right edge, gliding
    static constexpr double seconds = 5.0;
    static constexpr int rows = 9;

    void paintPicture (juce::Graphics&, juce::Rectangle<float>, Mode) override;
    void paintNotes (juce::Graphics&, juce::Rectangle<float>) const;
    bool advance (double dt) override;
    Heading getHeading() const override;
    std::vector<KnobSpec> getKnobs() const override;
    juce::String keyText() const;
    void showKeyMenu();
};

} // namespace stvox
