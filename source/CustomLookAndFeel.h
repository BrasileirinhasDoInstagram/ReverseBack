#pragma once
#include <JuceHeader.h>

//==============================================================================
namespace Theme
{
    inline const juce::Colour bg       { 0xff111215 };
    inline const juce::Colour card     { 0xff191B20 };
    inline const juce::Colour border   { 0xff282C34 };
    inline const juce::Colour text     { 0xffF0F2F5 };
    inline const juce::Colour textDim  { 0xff8A93A2 };
    inline const juce::Colour accent   { 0xff8B5CF6 };
    inline const juce::Colour red      { 0xffEF4444 };
}

//==============================================================================
/** Fonte compatível com JUCE 7 (Font(size, style)) e JUCE 8 (FontOptions).
    Nota: juce::FontOptions NÃO existe no JUCE 7.0.12 - usar direto quebraria o build. */
inline juce::Font makeFont (float size, bool bold = false)
{
   #if JUCE_MAJOR_VERSION >= 8
    return juce::Font (juce::FontOptions (size, bold ? juce::Font::bold : juce::Font::plain));
   #else
    return juce::Font (size, bold ? juce::Font::bold : juce::Font::plain);
   #endif
}

/** Largura real do texto (sem depender de APIs depreciadas). */
inline float textWidth (const juce::Font& font, const juce::String& s)
{
    juce::GlyphArrangement ga;
    ga.addLineOfText (font, s, 0.0f, 0.0f);
    return ga.getBoundingBox (0, -1, true).getWidth();
}

//==============================================================================
class CustomLookAndFeel : public juce::LookAndFeel_V4
{
public:
    CustomLookAndFeel()
    {
        setColour (juce::ResizableWindow::backgroundColourId, Theme::bg);
        setColour (juce::TooltipWindow::backgroundColourId, Theme::card);
        setColour (juce::TooltipWindow::textColourId, Theme::text);
    }

    //----------------------------------------------------------------------------
    // Knob vetorial: trilho escuro + arco iluminado + indicador limpo
    void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                           float startAngle, float endAngle, juce::Slider& s) override
    {
        auto area = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (4.0f);
        const float d  = juce::jmin (area.getWidth(), area.getHeight());
        auto box       = juce::Rectangle<float> (d, d).withCentre (area.getCentre());
        const float cx = box.getCentreX(), cy = box.getCentreY();

        const float lineW = 4.0f;
        const float arcR  = d * 0.5f - lineW * 0.5f;
        const bool bipolar = (bool) s.getProperties()["bipolar"];
        const bool hot = s.isMouseOverOrDragging() && s.isEnabled();

        // trilho
        juce::Path track;
        track.addCentredArc (cx, cy, arcR, arcR, 0.0f, startAngle, endAngle, true);
        g.setColour (Theme::border);
        g.strokePath (track, juce::PathStrokeType (lineW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // arco do valor
        const float angle = startAngle + pos * (endAngle - startAngle);
        const float from  = bipolar ? (startAngle + endAngle) * 0.5f : startAngle;

        if (std::abs (angle - from) > 0.001f)
        {
            juce::Path val;
            val.addCentredArc (cx, cy, arcR, arcR, 0.0f, juce::jmin (from, angle), juce::jmax (from, angle), true);

            g.setColour (Theme::accent.withAlpha (hot ? 0.30f : 0.18f));                 // brilho
            g.strokePath (val, juce::PathStrokeType (lineW + 5.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour (Theme::accent);
            g.strokePath (val, juce::PathStrokeType (lineW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        // corpo do knob
        const float bodyR = arcR - lineW - 3.0f;
        g.setGradientFill (juce::ColourGradient (Theme::card.brighter (0.18f), cx, cy - bodyR,
                                                 Theme::card.darker (0.35f), cx, cy + bodyR, false));
        g.fillEllipse (cx - bodyR, cy - bodyR, bodyR * 2.0f, bodyR * 2.0f);
        g.setColour (Theme::border);
        g.drawEllipse (cx - bodyR, cy - bodyR, bodyR * 2.0f, bodyR * 2.0f, 1.0f);

        // indicador
        const float r0 = bodyR * 0.25f, r1 = bodyR * 0.82f;
        juce::Line<float> line (cx + r0 * std::sin (angle), cy - r0 * std::cos (angle),
                                cx + r1 * std::sin (angle), cy - r1 * std::cos (angle));
        g.setColour (Theme::text);
        g.drawLine (line, 2.2f);
    }

    //----------------------------------------------------------------------------
    // Botões de transporte (CAPTURE / PREVIEW)
    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&,
                               bool highlighted, bool down) override
    {
        auto r = b.getLocalBounds().toFloat().reduced (2.0f);
        const bool enabled   = b.isEnabled();
        const bool active    = (bool) b.getProperties()["active"];
        const bool isCapture = b.getProperties()["kind"].toString() == "capture";
        const float pulse    = (float) (double) b.getProperties().getWithDefault ("pulse", 0.0);

        juce::Colour fill = Theme::card, outline = Theme::border;

        if (active)
        {
            const auto c = isCapture ? Theme::red : Theme::accent;
            fill    = c.withAlpha (0.16f + 0.22f * pulse);
            outline = c;
            g.setColour (c.withAlpha (0.10f + 0.20f * pulse));                        // brilho pulsante
            g.drawRoundedRectangle (r.expanded (1.5f), 10.0f, 3.0f);
        }
        else if (enabled)
        {
            if (highlighted) fill = fill.brighter (0.10f);
            outline = isCapture ? Theme::accent.withAlpha (0.55f) : Theme::border.brighter (0.2f);
        }
        if (down && enabled) fill = fill.darker (0.2f);

        g.setColour (fill);
        g.fillRoundedRectangle (r, 9.0f);
        g.setColour (enabled ? outline : Theme::border.withAlpha (0.5f));
        g.drawRoundedRectangle (r, 9.0f, 1.3f);
    }

    void drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool) override
    {
        const bool enabled   = b.isEnabled();
        const bool active    = (bool) b.getProperties()["active"];
        const bool isCapture = b.getProperties()["kind"].toString() == "capture";

        auto r = b.getLocalBounds();

        if (isCapture)   // ponto de gravação à esquerda do texto
        {
            g.setColour (active ? Theme::red : (enabled ? Theme::textDim : Theme::border));
            g.fillEllipse ((float) r.getX() + 14.0f, (float) r.getCentreY() - 4.0f, 8.0f, 8.0f);
            r.removeFromLeft (10);
        }

        g.setFont (makeFont (12.0f, true).withExtraKerningFactor (0.06f));
        g.setColour (enabled ? Theme::text : Theme::textDim.withAlpha (0.5f));
        g.drawText (b.getButtonText(), r, juce::Justification::centred, false);
    }
};
