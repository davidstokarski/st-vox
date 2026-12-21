#include "Presets.h"

namespace stvox
{

juce::PropertySet* Favorites::testStore = nullptr;

namespace
{
    juce::String favoriteKey (const st::PresetManager::Preset& p) { return "vox.favorite." + juce::String (p.isFactory ? "factory/" : "user/") + p.name; }
    const char* const kMine = "My presets";
    /** The chosen row: a light patch, with a fine warm edge where something is loaded. */
    void paintRow (juce::Graphics& g, juce::Rectangle<float> r, bool on, bool edge)
    {
        g.setColour (juce::Colours::white.withAlpha (on ? 0.07f : 0.035f));
        g.fillRoundedRectangle (r, 7.6f);
        if (! edge) return;
        g.setColour (style::controlColour().withAlpha (0.4f));
        g.drawRoundedRectangle (r.reduced (0.4f), 7.2f, 0.8f);
    }

    constexpr int kAll = 0, kFavorites = 1, groupHeight = 25, groupWidth = 142;
}

bool Favorites::contains (const st::PresetManager::Preset& p)
{
    return testStore != nullptr ? testStore->getBoolValue (favoriteKey (p), false) : st::userSettings::getBool (favoriteKey (p), false);
}

void Favorites::set (const st::PresetManager::Preset& p, bool b)
{
    if (testStore != nullptr) testStore->setValue (favoriteKey (p), b);
    else st::userSettings::setBool (favoriteKey (p), b);
}

//==============================================================================
PresetBrowser::PresetBrowser (StVoxProcessor& p) : st::Popover ("Presets"), proc (p)
{
    const auto& t = st::Theme::get();
    search.setFont (st::fonts::medium (12.5f));
    search.setTextToShowWhenEmpty ("Search", t.textFaint);
    search.setJustification (juce::Justification::centredLeft);
    search.setIndents (11, 0);
    for (auto id : { juce::TextEditor::backgroundColourId, juce::TextEditor::outlineColourId, juce::TextEditor::focusedOutlineColourId })
        search.setColour (id, juce::Colours::transparentBlack);          // its pill is drawn by paintContent
    search.setColour (juce::TextEditor::textColourId, t.text);
    search.onTextChange = [this] { refilter(); };
    search.onReturnKey = [this] { requestClose(); };
    search.addKeyListener (this);
    addAndMakeVisible (search);
    addAndMakeVisible (groupList);
    addAndMakeVisible (list);
    proc.presets.addChangeListener (this);
    rebuild();
}

PresetBrowser::~PresetBrowser()
{
    search.removeKeyListener (this);
    proc.presets.removeChangeListener (this);
}

void PresetBrowser::rebuild()
{
    const auto& all = proc.presets.getPresets();
    const auto before = groups[group];
    groups = { "All", "Favorites" };
    starred.clear();
    for (size_t i = 0; i < all.size(); ++i)
    {
        starred.push_back (Favorites::contains (all[i]));
        if (i > 0 && all[i].isFactory) groups.addIfNotAlreadyThere (all[i].category);
    }
    groups.add (kMine);
    group = juce::jmax (0, groups.indexOf (before));
    refilter();
}

void PresetBrowser::refilter()
{
    const auto& all = proc.presets.getPresets();
    juce::StringArray words;
    words.addTokens (search.getText().trim(), " ", {});
    words.removeEmptyStrings();
    shown.clear();
    for (int i = 0; i < (int) all.size(); ++i)
    {
        const auto& p = all[(size_t) i];
        bool in = true;
        if (! words.isEmpty())
        {
            const auto text = p.name + " " + p.category;
            for (auto& w : words) in = in && text.containsIgnoreCase (w);
        }
        else if (group == kFavorites) in = starred[(size_t) i];
        else if (group != kAll) in = i > 0 && (groups[group] == kMine ? ! p.isFactory : p.isFactory && p.category == groups[group]);
        if (in) shown.push_back (i);
    }
    list.centreCurrent();
    repaint();
}

void PresetBrowser::showGroup (const juce::String& name)
{
    if (const int i = groups.indexOf (name); i >= 0) group = i;
    search.setText ({}, juce::dontSendNotification);
    refilter();
}

void PresetBrowser::choose (int row)
{
    if (! juce::isPositiveAndBelow (row, (int) shown.size())) return;
    proc.presets.loadPreset (shown[(size_t) row]);
    list.reveal (row);
    repaint();
}

void PresetBrowser::step (int delta)
{
    if (shown.empty()) return;
    const auto now = std::find (shown.begin(), shown.end(), proc.presets.getCurrentIndex());
    const int n = (int) shown.size();
    choose (now == shown.end() ? (delta > 0 ? 0 : n - 1) : juce::jlimit (0, n - 1, (int) (now - shown.begin()) + delta));
}

void PresetBrowser::star (int row)
{
    if (! juce::isPositiveAndBelow (row, (int) shown.size())) return;
    const auto i = (size_t) shown[(size_t) row];
    starred[i] = ! starred[i];
    Favorites::set (proc.presets.getPresets()[i], starred[i]);
    if (group == kFavorites && ! searching()) refilter();
    repaint();
}

void PresetBrowser::showMenu (int row)
{
    if (! juce::isPositiveAndBelow (row, (int) shown.size())) return;
    const int index = shown[(size_t) row];
    const auto p = proc.presets.getPresets()[(size_t) index];
    juce::PopupMenu m;
    m.addSectionHeader (p.name);
    m.addItem (1, starred[(size_t) index] ? "Remove from Favorites" : "Add to Favorites");
    if (! p.isFactory)
    {
        m.addItem (2, st::platform::kShowInFileBrowser);
        m.addSeparator();
        m.addItem (3, "Move to Trash");
    }
    st::showMenu (m, &list, [safe = juce::Component::SafePointer<PresetBrowser> (this), row, p] (int id)
    {
        if (safe == nullptr || id <= 0) return;
        // the list may have changed while the menu was open
        const auto& all = safe->proc.presets.getPresets();
        if (! juce::isPositiveAndBelow (row, (int) safe->shown.size())) return;
        const int i = safe->shown[(size_t) row];
        if (all[(size_t) i].name != p.name || all[(size_t) i].file != p.file) return;
        if (id == 1) safe->star (row);
        if (id == 2) p.file.revealToUser();
        if (id == 3) safe->proc.presets.deleteUserPreset (i);
    }, true);
}

void PresetBrowser::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (starred.size() != proc.presets.getPresets().size()) rebuild();
    else repaint();
}

bool PresetBrowser::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::upKey)     { step (-1); return true; }
    if (k == juce::KeyPress::downKey)   { step (1); return true; }
    if (k == juce::KeyPress::returnKey) { requestClose(); return true; }
    // typing searches; the space bar stays with the host's transport
    if (const auto c = k.getTextCharacter(); juce::CharacterFunctions::isLetterOrDigit (c) && ! k.getModifiers().isCommandDown() && ! k.getModifiers().isCtrlDown())
    {
        search.grabKeyboardFocus();
        search.setText (juce::String::charToString (c), juce::sendNotification);
        search.moveCaretToEnd();
        return true;
    }
    return st::Popover::keyPressed (k);
}

bool PresetBrowser::keyPressed (const juce::KeyPress& k, juce::Component*)
{
    if (k == juce::KeyPress::upKey)   { step (-1); return true; }
    if (k == juce::KeyPress::downKey) { step (1); return true; }
    if (k == juce::KeyPress::escapeKey)
    {
        if (! searching()) { requestClose(); return true; }
        setSearch ({});
        return true;
    }
    return false;
}

void PresetBrowser::layoutContent (juce::Rectangle<int> r)
{
    auto h = getHeaderBounds();
    search.setBounds (h.removeFromRight (190).withSizeKeepingCentre (190, 26));
    r.removeFromTop (2);
    groupList.setBounds (r.removeFromLeft (groupWidth));
    r.removeFromLeft (19);
    list.setBounds (r);
    list.centreCurrent();
}

void PresetBrowser::paintContent (juce::Graphics& g)
{
    const auto field = search.getBounds().toFloat();
    const bool active = search.hasKeyboardFocus (true);
    g.setColour (juce::Colour (0xff0a090c).withAlpha (0.55f));
    g.fillRoundedRectangle (field, field.getHeight() * 0.5f);
    g.setColour (active ? style::controlColour().withAlpha (0.45f) : juce::Colours::white.withAlpha (0.13f));
    g.drawRoundedRectangle (field.reduced (0.4f), field.getHeight() * 0.5f - 0.4f, 0.8f);
    const float x = (float) groupList.getRight() + 9.5f;
    st::paint::fadedLine (g, { x, (float) list.getY() }, { x, (float) list.getBottom() }, juce::Colours::white.withAlpha (0.10f), 1.0f, 0.2f);
}

//==============================================================================
juce::Rectangle<int> PresetBrowser::Groups::row (int i) const
{
    // a little air behind Favorites and in front of My presets
    const int y = i * groupHeight + (i > 1 ? 10 : 0) + (i == owner.groups.size() - 1 ? 10 : 0);
    return { 0, y, getWidth(), groupHeight };
}

int PresetBrowser::Groups::rowAt (juce::Point<int> p) const
{
    for (int i = 0; i < owner.groups.size(); ++i) if (row (i).contains (p)) return i;
    return -1;
}

void PresetBrowser::Groups::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    for (int i = 0; i < owner.groups.size(); ++i)
    {
        const auto r = row (i);
        const bool on = owner.group == i && ! owner.searching();
        if (on || i == hover) paintRow (g, r.toFloat().reduced (0.0f, 1.0f), on, false);
        g.setFont (st::fonts::medium (12.5f));
        g.setColour (on ? t.text : i == hover ? t.text.withAlpha (0.85f) : t.textDim);
        g.drawText (owner.groups[i], r.withTrimmedLeft (10), juce::Justification::centredLeft, true);
    }
}

void PresetBrowser::Groups::mouseMove (const juce::MouseEvent& e)
{
    const int now = rowAt (e.getPosition());
    if (now == hover) return;
    hover = now;
    setMouseCursor (now < 0 ? juce::MouseCursor::NormalCursor : juce::MouseCursor::PointingHandCursor);
    repaint();
}

void PresetBrowser::Groups::mouseDown (const juce::MouseEvent& e)
{
    owner.grabKeyboardFocus();
    if (const int i = rowAt (e.getPosition()); i >= 0) owner.showGroup (owner.groups[i]);
}

//==============================================================================
int PresetBrowser::List::rowAt (float y) const
{
    const int i = (int) std::floor ((y + scroll) / (float) rowHeight);
    return juce::isPositiveAndBelow (i, (int) owner.shown.size()) ? i : -1;
}

void PresetBrowser::List::reveal (int i)
{
    const float top = (float) (i * rowHeight), bottom = top + (float) rowHeight;
    if (top < scroll) scroll = top;
    if (bottom > scroll + (float) getHeight()) scroll = bottom - (float) getHeight();
    scroll = juce::jlimit (0.0f, limit(), scroll);
}

void PresetBrowser::List::centreCurrent()
{
    const auto now = std::find (owner.shown.begin(), owner.shown.end(), owner.proc.presets.getCurrentIndex());
    const float row = now == owner.shown.end() ? 0.0f : (float) (now - owner.shown.begin()) + 0.5f;
    scroll = juce::jlimit (0.0f, limit(), row * (float) rowHeight - 0.5f * (float) getHeight());
}

void PresetBrowser::List::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto& all = owner.proc.presets.getPresets();
    const int current = owner.proc.presets.getCurrentIndex();
    const bool mixed = owner.searching() || owner.group <= kFavorites;
    if (owner.shown.empty())
    {
        g.setFont (st::fonts::medium (12.5f));
        g.setColour (t.textFaint);
        g.drawFittedText (owner.searching() ? "Nothing found" : owner.group == kFavorites ? "Click the star beside a preset to keep it here" : "Save a preset and it appears here",
                          getLocalBounds().withHeight (60).reduced (8, 0), juce::Justification::centredLeft, 2);
        return;
    }
    for (int i = juce::jmax (0, (int) (scroll / (float) rowHeight)); i < (int) owner.shown.size(); ++i)
    {
        const auto r = juce::Rectangle<float> (0.0f, (float) (i * rowHeight) - scroll, (float) getWidth() - 8.0f, (float) rowHeight);
        if (r.getY() > (float) getHeight()) break;
        const int index = owner.shown[(size_t) i];
        const auto& p = all[(size_t) index];
        const bool on = index == current, over = i == hover, kept = owner.starred[(size_t) index];
        if (on || over) paintRow (g, r.reduced (0.0f, 1.0f), on, on);
        if (on)
        {
            // the mark of the chosen: three short threads
            for (int k = -1; k <= 1; ++k)
            {
                g.setColour (t.accent.withAlpha (k == 0 ? 1.0f : 0.45f));
                g.fillRoundedRectangle (juce::Rectangle<float> (7.0f, k == 0 ? 1.5f : 0.8f).withCentre ({ r.getX() + 12.0f, r.getCentreY() + 2.1f * (float) k }), 0.7f);
            }
        }
        g.setFont (st::fonts::medium (13.0f));
        g.setColour (on ? t.text : t.text.withAlpha (over ? 0.95f : 0.80f));
        g.drawText (p.name, r.withTrimmedLeft (21.0f).withTrimmedRight (150.0f), juce::Justification::centredLeft, true);
        if (mixed && index > 0)
        {
            g.setFont (st::fonts::medium (11.0f));
            g.setColour (t.textFaint);
            g.drawText (p.isFactory ? p.category : p.category == "User" ? juce::String (kMine) : p.category, r.withTrimmedRight (36.0f), juce::Justification::centredRight, true);
        }
        if (kept || over)
            st::icons::draw (g, st::icons::Icon::star, juce::Rectangle<float> (13.0f, 13.0f).withCentre ({ r.getRight() - 17.0f, r.getCentreY() }),
                             kept ? t.accent2 : t.textFaint.withAlpha (0.8f), kept ? 2.0f : 1.3f);
    }
    if (const float most = limit(); most > 0.0f)
    {
        const float h = (float) getHeight(), thumb = juce::jmax (30.0f, h * h / (h + most));
        g.setColour (juce::Colours::white.withAlpha (0.20f));
        g.fillRoundedRectangle ((float) getWidth() - 3.0f, (h - thumb) * scroll / most, 3.0f, thumb, 1.5f);
    }
}

void PresetBrowser::List::mouseMove (const juce::MouseEvent& e)
{
    const int now = rowAt (e.position.y);
    setMouseCursor (now < 0 ? juce::MouseCursor::NormalCursor : juce::MouseCursor::PointingHandCursor);
    if (now == hover) return;
    hover = now;
    repaint();
}

void PresetBrowser::List::mouseDown (const juce::MouseEvent& e)
{
    owner.grabKeyboardFocus();
    const int i = rowAt (e.position.y);
    if (i < 0) return;
    if (e.mods.isPopupMenu()) owner.showMenu (i);
    else if (onStar (e.position)) owner.star (i);
    else owner.choose (i);
}

void PresetBrowser::List::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! onStar (e.position) && rowAt (e.position.y) >= 0) owner.requestClose();
}

void PresetBrowser::List::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    scroll = juce::jlimit (0.0f, limit(), scroll - w.deltaY * (w.isReversed ? -1.0f : 1.0f) * 300.0f);
    hover = rowAt (e.position.y);
    repaint();
}

//==============================================================================
PresetName::PresetName (StVoxProcessor& p, st::HeaderBar& h) : proc (p), header (h)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setTooltip ("Presets: click to browse and search");
}

void PresetName::paint (juce::Graphics& g)
{
    if (! isMouseOver()) return;
    const auto& t = st::Theme::get();
    const float w = juce::jmin ((float) getWidth() - 40.0f, st::fonts::stringWidth (st::fonts::medium (14.0f), proc.presets.getCurrentName()));
    const float x = (float) getWidth() * 0.5f - w * 0.5f - 13.0f;
    style::paintChevron (g, { x, (float) getHeight() * 0.5f + 0.5f }, t.textDim);
}

void PresetName::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu()) header.mouseDown (e.getEventRelativeTo (&header));
    else if (onClick) onClick();
}

} // namespace stvox
