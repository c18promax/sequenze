#include "SetlistPanel.h"
#include <cmath>

namespace
{
juce::String lengthText (double seconds)
{
    if (seconds <= 0.0) return {};
    const int s = (int) std::round (seconds);
    return juce::String (s / 60) + ":" + juce::String (s % 60).paddedLeft ('0', 2);
}

juce::String songDetails (const pbc::Song& s)
{
    juce::StringArray parts;
    const auto key = juce::String (s.currentKey());
    if (key.isNotEmpty()) parts.add (key);
    parts.add (juce::String (s.tempo.initialBpm(), std::abs (s.tempo.initialBpm() - std::round (s.tempo.initialBpm())) < 0.005 ? 0 : 1) + " BPM");
    if (s.activeArrangement >= 0 && (size_t) s.activeArrangement < s.arrangements.size())
        parts.add (juce::String (s.arrangements[(size_t) s.activeArrangement].name));
    if (s.isEmpty()) parts.add (s.generatedGuide && ! s.sections.empty() ? "click + guida" : "click + pad");
    else if (s.lengthSeconds > 0.0) parts.add (lengthText (s.lengthSeconds));
    return parts.joinIntoString ("  \xc2\xb7  ");
}
} // namespace

// ---------------------------------------------------------------------------------------------
// The rows
// ---------------------------------------------------------------------------------------------
class SetlistPanel::List : public juce::Component
{
public:
    explicit List (SetlistPanel& p) : owner (p) {}

    static constexpr int rowH = 58;

    void update()
    {
        ids = owner.visibleIds();
        setSize (getWidth(), juce::jmax (1, ids.size() * rowH + 8));
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const bool inSetlist = ! owner.showingLibrary;
        for (int i = 0; i < ids.size(); ++i)
        {
            const auto* ls = owner.library.findSong (ids[i]);
            if (ls == nullptr) continue;
            auto r = juce::Rectangle<int> (0, i * rowH, getWidth(), rowH).reduced (8, 3);
            const bool current = ids[i] == owner.currentId;
            const bool queued = ids[i] == owner.queuedId;
            const bool dragged = i == dragRow && dragging;

            g.setColour (current ? ui::col::accent.withAlpha (0.13f) : (i == hoverRow ? ui::col::panelHi : ui::col::panel));
            g.fillRoundedRectangle (r.toFloat(), 6.0f);
            if (current)
            {
                g.setColour (ui::col::accent);
                g.fillRoundedRectangle (r.removeFromLeft (4).toFloat(), 2.0f);
            }
            else
                r.removeFromLeft (4);
            if (dragged)
            {
                g.setColour (ui::col::accent.withAlpha (0.6f));
                g.drawRoundedRectangle (r.toFloat(), 6.0f, 1.0f);
            }

            r.removeFromLeft (6);
            if (inSetlist)
            {
                g.setColour (current ? ui::col::accent : ui::col::textFaint);
                g.setFont (ui::mono (15.0f));
                g.drawText (juce::String (i + 1), r.removeFromLeft (26), juce::Justification::centredLeft);
            }

            auto right = r.removeFromRight (inSetlist ? 6 : 34);
            if (! inSetlist)
            {
                const bool inList = owner.library.findSetlist (owner.setlistId) != nullptr
                                 && owner.library.findSetlist (owner.setlistId)->songIds.contains (ids[i]);
                g.setColour (inList ? ui::col::accent : ui::col::textDim);
                g.setFont (ui::heavy (19.0f));
                g.drawText (inList ? juce::String (juce::CharPointer_UTF8 ("\xe2\x9c\x93")) : juce::String ("+"),
                            right.withTrimmedRight (6), juce::Justification::centred);
            }

            auto top = r.removeFromTop (r.getHeight() / 2 + 4);
            if (queued)
            {
                auto badge = top.removeFromRight (62).reduced (0, 7);
                g.setColour (ui::col::warn);
                g.fillRoundedRectangle (badge.toFloat(), 3.0f);
                g.setColour (ui::col::bg);
                g.setFont (ui::font (10.5f, true));
                g.drawText ("PROSSIMA", badge, juce::Justification::centred);
            }
            g.setColour (current ? ui::col::text : ui::col::text.withAlpha (0.9f));
            g.setFont (ui::heavy (15.5f));
            g.drawText (juce::String (ls->song.title), top.withTrimmedBottom (1), juce::Justification::bottomLeft, true);

            g.setColour (ui::col::textDim);
            g.setFont (ui::font (12.5f));
            g.drawText (songDetails (ls->song), r.withTrimmedTop (1), juce::Justification::topLeft, true);
        }

        if (ids.isEmpty())
        {
            g.setColour (ui::col::textFaint);
            g.setFont (ui::font (13.0f));
            g.drawFittedText (owner.showingLibrary ? "Nessuna canzone.\nImporta un multitraccia con  + MULTITRACCIA."
                                                   : "Scaletta vuota.\nAggiungi canzoni dalla LIBRERIA.",
                              getLocalBounds().reduced (20, 16).withHeight (60), juce::Justification::centredTop, 3);
        }

        if (dragging && dropRow >= 0)
        {
            g.setColour (ui::col::accent);
            g.fillRect (10, dropRow * rowH - 1, getWidth() - 20, 2);
        }
    }

    int rowAt (int y) const { const int r = y / rowH; return r >= 0 && r < ids.size() ? r : -1; }

    void mouseMove (const juce::MouseEvent& e) override { setHover (rowAt (e.y)); }
    void mouseExit (const juce::MouseEvent&) override { setHover (-1); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragRow = rowAt (e.y);
        dragging = false;
        if (dragRow < 0) return;
        if (e.mods.isPopupMenu())
        {
            owner.showSongMenu (ids[dragRow], ! owner.showingLibrary, dragRow);
            dragRow = -1;
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragRow < 0 || owner.showingLibrary) return;
        if (! dragging && e.getDistanceFromDragStart() > 6) dragging = true;
        if (dragging)
        {
            dropRow = juce::jlimit (0, ids.size(), (e.y + rowH / 2) / rowH);
            repaint();
        }
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        const int row = dragRow;
        dragRow = -1;
        if (row < 0) return;

        if (dragging)
        {
            dragging = false;
            if (auto* sl = owner.library.findSetlist (owner.setlistId))
            {
                int to = dropRow > row ? dropRow - 1 : dropRow;
                if (to != row && to >= 0)
                {
                    sl->songIds.move (row, to);
                    owner.library.saveSetlist (*sl);
                }
            }
            dropRow = -1;
            update();
            return;
        }

        if (owner.showingLibrary && e.x > getWidth() - 46)
        {
            owner.addToSetlist (ids[row]);
            return;
        }
        if (owner.onSongChosen) owner.onSongChosen (ids[row]);
    }

    juce::StringArray ids;

private:
    void setHover (int r) { if (r != hoverRow) { hoverRow = r; repaint(); } }
    SetlistPanel& owner;
    int hoverRow = -1, dragRow = -1, dropRow = -1;
    bool dragging = false;
};

// ---------------------------------------------------------------------------------------------

SetlistPanel::SetlistPanel (Library& lib) : library (lib)
{
    list = std::make_unique<List> (*this);
    viewport.setViewedComponent (list.get(), false);
    viewport.setScrollBarsShown (true, false);
    viewport.setScrollBarThickness (8);

    for (auto* c : std::initializer_list<juce::Component*> { &setlistBox, &setlistMenuButton, &setlistTab, &libraryTab,
                                                            &importButton, &emptyButton, &search, &viewport })
        addAndMakeVisible (c);

    setlistBox.setColour (juce::ComboBox::backgroundColourId, ui::col::panelHi);
    setlistBox.setColour (juce::ComboBox::outlineColourId, ui::col::line);
    setlistBox.setColour (juce::ComboBox::textColourId, ui::col::text);
    setlistBox.onChange = [this]
    {
        const int i = setlistBox.getSelectedId() - 1;
        if (i >= 0 && i < (int) library.setlists().size())
        {
            setlistId = library.setlists()[(size_t) i].id;
            list->update();
            if (onSetlistSwitched) onSetlistSwitched();
        }
    };
    setlistMenuButton.onClick = [this] { showSetlistMenu(); };

    for (auto* t : { &setlistTab, &libraryTab })
    {
        t->setToggleable (true);
        t->setFontSize (12.0f);
    }
    setlistTab.setOn (true);
    setlistTab.onClick = [this] { showingLibrary = false; setlistTab.setOn (true); libraryTab.setOn (false); resized(); list->update(); };
    libraryTab.onClick = [this] { showingLibrary = true; setlistTab.setOn (false); libraryTab.setOn (true); resized(); list->update(); };

    importButton.setFontSize (12.0f);
    emptyButton.setFontSize (12.0f);
    importButton.onClick = [this] { if (onImportMultitrack) onImportMultitrack(); };
    emptyButton.onClick = [this] { if (onNewEmptySong) onNewEmptySong(); };

    search.setTextToShowWhenEmpty ("Cerca...", ui::col::textFaint);
    search.setFont (ui::font (14.0f));
    search.setColour (juce::TextEditor::backgroundColourId, ui::col::panelHi);
    search.setColour (juce::TextEditor::outlineColourId, ui::col::line);
    search.setColour (juce::TextEditor::textColourId, ui::col::text);
    search.setIndents (8, 5);
    search.onTextChange = [this] { list->update(); };

    refresh();
}

SetlistPanel::~SetlistPanel() = default;

void SetlistPanel::refresh()
{
    if (library.setlists().empty())
        library.addSetlist ("Scaletta");
    if (library.findSetlist (setlistId) == nullptr)
        setlistId = library.setlists().front().id;

    setlistBox.clear (juce::dontSendNotification);
    for (size_t i = 0; i < library.setlists().size(); ++i)
    {
        const auto& sl = library.setlists()[i];
        setlistBox.addItem (sl.name, (int) i + 1);
        if (sl.id == setlistId)
            setlistBox.setSelectedId ((int) i + 1, juce::dontSendNotification);
    }
    list->update();
}

void SetlistPanel::selectSetlist (const juce::String& id)
{
    if (library.findSetlist (id) != nullptr)
        setlistId = id;
    refresh();
}

void SetlistPanel::setCurrent (const juce::String& songId, const juce::String& queued)
{
    if (songId == currentId && queued == queuedId) return;
    currentId = songId;
    queuedId = queued;
    list->repaint();
}

juce::StringArray SetlistPanel::visibleIds() const
{
    juce::StringArray ids;
    if (showingLibrary)
    {
        const auto filter = search.getText().trim();
        for (const auto& s : library.songs())
            if (filter.isEmpty() || juce::String (s.song.title).containsIgnoreCase (filter))
                ids.add (s.id);
    }
    else if (auto* sl = const_cast<Library&> (library).findSetlist (setlistId))
        ids = sl->songIds;
    return ids;
}

juce::String SetlistPanel::nextSongInSetlist (const juce::String& fromSongId, int direction) const
{
    auto* sl = const_cast<Library&> (library).findSetlist (setlistId);
    if (sl == nullptr || sl->songIds.isEmpty()) return {};
    const int i = sl->songIds.indexOf (fromSongId);
    const int j = i < 0 ? 0 : i + direction;
    return j >= 0 && j < sl->songIds.size() ? sl->songIds[j] : juce::String();
}

void SetlistPanel::addToSetlist (const juce::String& songId)
{
    if (auto* sl = library.findSetlist (setlistId))
    {
        if (sl->songIds.contains (songId))
            sl->songIds.removeString (songId); // the tick toggles it off again
        else
            sl->songIds.add (songId);
        library.saveSetlist (*sl);
        list->update();
    }
}

void SetlistPanel::askName (const juce::String& title, const juce::String& initial, std::function<void (juce::String)> done)
{
    auto* w = new juce::AlertWindow (title, {}, juce::MessageBoxIconType::NoIcon, this);
    w->addTextEditor ("name", initial);
    w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Annulla", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, done] (int r)
    {
        const auto name = w->getTextEditorContents ("name").trim();
        if (r == 1 && name.isNotEmpty()) done (name);
    }), true);
}

void SetlistPanel::showSetlistMenu()
{
    juce::PopupMenu m;
    m.addItem (1, "Nuova scaletta...");
    m.addItem (2, "Rinomina...");
    m.addItem (3, "Duplica");
    m.addSeparator();
    m.addItem (4, "Elimina scaletta", library.setlists().size() > 1);
    juce::Component::SafePointer<SetlistPanel> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (setlistMenuButton), [safe] (int r)
    {
        if (safe == nullptr) return;
        auto& self = *safe;
        auto* sl = self.library.findSetlist (self.setlistId);
        if (r == 1)
            self.askName ("Nuova scaletta", juce::Time::getCurrentTime().formatted ("Culto %d/%m"), [safe] (juce::String n)
            {
                if (safe == nullptr) return;
                safe->setlistId = safe->library.addSetlist (n);
                safe->refresh();
                if (safe->onSetlistSwitched) safe->onSetlistSwitched();
            });
        else if (r == 2 && sl != nullptr)
            self.askName ("Rinomina scaletta", sl->name, [safe] (juce::String n)
            {
                if (safe == nullptr) return;
                if (auto* s = safe->library.findSetlist (safe->setlistId)) { s->name = n; safe->library.saveSetlist (*s); }
                safe->refresh();
            });
        else if (r == 3 && sl != nullptr)
        {
            const auto ids = sl->songIds;
            const auto id = self.library.addSetlist (sl->name + " (copia)");
            if (auto* copy = self.library.findSetlist (id)) { copy->songIds = ids; self.library.saveSetlist (*copy); }
            self.setlistId = id;
            self.refresh();
        }
        else if (r == 4 && sl != nullptr)
        {
            self.library.removeSetlist (self.setlistId);
            self.setlistId.clear();
            self.refresh();
            if (self.onSetlistSwitched) self.onSetlistSwitched();
        }
    });
}

void SetlistPanel::showSongMenu (const juce::String& songId, bool inSetlist, int row)
{
    juce::PopupMenu m;
    m.addItem (1, "Carica");
    if (inSetlist)
    {
        m.addItem (2, "Sposta su", row > 0);
        m.addItem (3, "Sposta giu'");
        m.addItem (4, "Togli dalla scaletta");
    }
    else
        m.addItem (5, "Aggiungi / togli dalla scaletta");
    m.addSeparator();
    m.addItem (6, "Elimina dalla libreria (i file audio restano)");

    juce::Component::SafePointer<SetlistPanel> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options(), [safe, songId, row] (int r)
    {
        if (safe == nullptr) return;
        auto& self = *safe;
        auto* sl = self.library.findSetlist (self.setlistId);
        switch (r)
        {
            case 1: if (self.onSongChosen) self.onSongChosen (songId); break;
            case 2: if (sl && row > 0) { sl->songIds.move (row, row - 1); self.library.saveSetlist (*sl); } break;
            case 3: if (sl && row + 1 < sl->songIds.size()) { sl->songIds.move (row, row + 1); self.library.saveSetlist (*sl); } break;
            case 4: if (sl) { sl->songIds.remove (row); self.library.saveSetlist (*sl); } break;
            case 5: self.addToSetlist (songId); break;
            case 6:
            {
                auto opts = juce::MessageBoxOptions().withTitle ("Elimina canzone")
                                .withMessage ("Eliminare la canzone dalla libreria e da tutte le scalette? I file audio non vengono toccati.")
                                .withButton ("Elimina").withButton ("Annulla").withAssociatedComponent (&self);
                juce::AlertWindow::showAsync (opts, [safe, songId] (int b)
                {
                    if (safe == nullptr || b != 1) return;
                    safe->library.removeSong (songId);
                    safe->list->update();
                    if (safe->onSongRemovedFromLibrary) safe->onSongRemovedFromLibrary (songId);
                });
                break;
            }
            default: break;
        }
        self.list->update();
    });
}

void SetlistPanel::paint (juce::Graphics& g)
{
    g.fillAll (ui::col::panel);
    g.setColour (ui::col::line);
    g.fillRect (getWidth() - 1, 0, 1, getHeight());
}

void SetlistPanel::resized()
{
    auto r = getLocalBounds().withTrimmedRight (1);
    auto top = r.removeFromTop (52).reduced (10, 10);
    setlistMenuButton.setBounds (top.removeFromRight (36));
    top.removeFromRight (6);
    setlistBox.setBounds (top);

    auto tabs = r.removeFromTop (34).reduced (10, 0);
    setlistTab.setBounds (tabs.removeFromLeft (tabs.getWidth() / 2).withTrimmedRight (3));
    libraryTab.setBounds (tabs.withTrimmedLeft (3));
    r.removeFromTop (8);

    auto bottom = r.removeFromBottom (52).reduced (10, 9);
    importButton.setBounds (bottom.removeFromLeft (bottom.getWidth() * 3 / 5).withTrimmedRight (3));
    emptyButton.setBounds (bottom.withTrimmedLeft (3));

    search.setVisible (showingLibrary);
    if (showingLibrary)
        search.setBounds (r.removeFromTop (34).reduced (10, 2));

    viewport.setBounds (r);
    list->setSize (r.getWidth() - (viewport.isVerticalScrollBarShown() ? 8 : 0), list->getHeight());
    list->update();
}
