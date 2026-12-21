// Copyright (C) 2005 - 2026 Settlers Freaks (sf-team at siedler25.org)
//
// SPDX-License-Identifier: GPL-2.0-or-later

#include "iwAddons.h"
#include "GlobalGameSettings.h"
#include "Loader.h"
#include "WindowManager.h"
#include "addons/Addon.h"
#include "commonDefines.h"
#include "controls/ctrlCheck.h"
#include "controls/ctrlComboBox.h"
#include "controls/ctrlOptionGroup.h"
#include "controls/ctrlScrollBar.h"
#include "controls/ctrlText.h"
#include "controls/ctrlTextButton.h"
#include "drivers/VideoDriverWrapper.h"
#include "helpers/containerUtils.h"
#include "iwAddonPresets.h"
#include "gameData/const_gui_ids.h"
#include "s25util/colors.h"
#include <algorithm>
#include <array>
#include <utility>

namespace {
enum
{
    ID_txtAddFeatures,
    ID_btApply,
    ID_btAbort,
    ID_btS2Defaults,
    ID_btSavePreset,
    ID_btLoadPreset,
    ID_grpAddonGroup,
    ID_scroll,
    ID_grpAddonsStart = 8,
    ID_changedOnly = 1000,
    ID_showDeveloper,
    ID_empty,
    ID_tabHint
};
/// Breite der Scrollbar
constexpr unsigned SCROLLBAR_WIDTH = 20;
constexpr unsigned AddonGuiLineHeight = 30;
constexpr Extent fullSize(700, 530);

/// 700x530, or the screen when it is smaller (640x480 handhelds): every control then moves left by the
/// missing width and the bottom row follows the height, so Apply and Abort stay on the screen.
Extent WindowSize()
{
    // Never below the smallest UI size: under it (a huge GUI scale) the window would not have room for its rows.
    return elMin(fullSize, elMax(VideoDriverWrapper::MinUiSize, VIDEODRIVER.getRenderSize()));
}

} // namespace

iwAddons::iwAddons(GlobalGameSettings& ggs, Window* parent, AddonChangeAllowed policy,
                   std::vector<AddonId> whitelistedAddons)
    : IngameWindow(CGI_ADDONS, IngameWindow::posLastOrCenter, WindowSize(), _("Addon Settings"),
                   LOADER.getImageN("resource", 41), true, CloseBehavior::Custom, parent),
      ggs(ggs), policy_(policy), whitelistedAddons_(std::move(whitelistedAddons))
{
    addText(ID_txtAddFeatures, DrawPoint(20, 30), _("Additional features:"), COLOR_YELLOW, FontStyle{}, NormalFont);

    // How much narrower than 700 the window is; 0 on 800x600 and larger screens.
    const int shift = static_cast<int>(fullSize.x - getSize().x);
    const unsigned btWidth = shift ? (getSize().x - 40 - 2 * 10) / 3 : 200;
    const auto btX = [&](const unsigned column) {
        return static_cast<int>(20 + column * (shift ? btWidth + 10 : 230));
    };
    Extent btSize(btWidth, 22);
    if(policy != AddonChangeAllowed::None)
    {
        addTextButton(ID_btSavePreset, DrawPoint(btX(0), getSize().y - 70), btSize, TextureColor::Green2, _("Save"),
                      NormalFont, _("Save Addon Preset"));
        addTextButton(ID_btLoadPreset, DrawPoint(btX(1), getSize().y - 70), btSize, TextureColor::Green2, _("Load"),
                      NormalFont, _("Load Addon Preset"));
        addTextButton(ID_btS2Defaults, DrawPoint(btX(2), getSize().y - 70), btSize, TextureColor::Grey, _("Default"),
                      NormalFont, _("Use S2 Defaults"));
        addTextButton(ID_btApply, DrawPoint(btX(0), getSize().y - 40), btSize, TextureColor::Green2, _("Apply"),
                      NormalFont, _("Apply Changes"));
    }

    addTextButton(ID_btAbort, DrawPoint(btX(1), getSize().y - 40), btSize, TextureColor::Red1, _("Abort"), NormalFont,
                  _("Close Without Saving"));

    auto* optiongroup = addOptionGroup(ID_grpAddonGroup, GroupSelectType::Check);
    const std::array<const char*, 6> labels = {
      {_("All"), _("Comfort"), _("New content"), _("World & economy"), _("Combat"), _("Easier")}};
    std::array<unsigned, 6> widths = {{55, 90, 120, 165, 90, 100}};
    if(shift)
    {
        // The six tabs share what is left of the narrower window (645 of 700 at full size).
        const unsigned available = getSize().x - 20 - 15 - 5 * 5;
        for(unsigned& width : widths)
            width = width * available / 620;
    }
    int x = 20;
    for(unsigned i = 0; i < labels.size(); ++i)
    {
        static_cast<ctrlTextButton*>(optiongroup->addTextButton(i, DrawPoint(x, 50), Extent(widths[i], 22),
                                                                TextureColor::Green2, labels[i], NormalFont))
          ->FitFont(NormalFont);
        x += widths[i] + 5;
    }
    optiongroup
      ->addTextButton(static_cast<unsigned>(AddonCategory::Developer), DrawPoint(520 - shift, 78), Extent(160, 22),
                      TextureColor::Grey, _("Developer"), NormalFont)
      ->setVisible(false);
    addCheckBox(ID_changedOnly, DrawPoint(20, 78), Extent(210, 22), TextureColor::Grey, _("Changed only"), NormalFont,
                false);
    addCheckBox(ID_showDeveloper, DrawPoint(240, 78), Extent(265 - std::min(shift, 55), 22), TextureColor::Grey,
                _("Show developer addons"), NormalFont, false);
    addText(ID_empty, DrawPoint(40, 125), _("No matching addons"), COLOR_YELLOW, FontStyle{}, NormalFont)
      ->setVisible(false);
    addText(ID_tabHint, DrawPoint(20, getSize().y - 96), _("LB / RB: category"), COLOR_YELLOW, FontStyle{}, NormalFont);

    ctrlScrollBar* scrollbar =
      addScrollBar(ID_scroll, DrawPoint(getSize().x - SCROLLBAR_WIDTH - 20, 110),
                   Extent(SCROLLBAR_WIDTH, getSize().y - 210), SCROLLBAR_WIDTH, TextureColor::Green2, 1);
    scrollbar->setPageSize(scrollbar->getSize().y / AddonGuiLineHeight);

    for(unsigned i = 0; i < ggs.getNumAddons(); ++i)
    {
        const unsigned id = ID_grpAddonsStart + i;
        const Addon& addon = assertNonNull(ggs.getAddon(i));
        addonGuis_.emplace_back(addon.createGui(*addGroup(id), isReadOnly(addon.getId())));
        const unsigned status = ggs.getSelection(addon.getId());
        stagedStatuses_.push_back(status < addon.getNumOptions() ? status : addon.getDefaultStatus());
        addonGuis_.back()->setStatus(stagedStatuses_.back());
        Window& row = addonGuis_.back()->getWindow();
        row.getCtrl<ctrlText>(0)->setMaxWidth(290 - shift);
        row.addText(4, DrawPoint(345 - shift, 4), "", COLOR_YELLOW, FontStyle{}, NormalFont)->setMaxWidth(75);
        // The addon's own control (2) and its lock (3) are placed for 700 by the addon itself.
        for(const unsigned id : {2u, 3u})
        {
            if(auto* ctrl = row.getCtrl<Window>(id))
                ctrl->setPos(ctrl->getPos() - DrawPoint(shift, 0));
        }
    }

    optiongroup->setSelection(static_cast<unsigned>(AddonCategory::All), true);
}

iwAddons::~iwAddons() = default;

void iwAddons::close()
{
    // Close an open save/load preset window: the load window holds a callback into this window,
    // so it must not outlive it
    WINDOWMANAGER.close(CGI_ADDON_PRESETS, getOwner());
    IngameWindow::close();
}

void iwAddons::msgButtonClick(const unsigned ctrl_id)
{
    switch(ctrl_id)
    {
        default: break;

        case ID_btApply:
        {
            if(policy_ != AddonChangeAllowed::None)
            {
                for(unsigned i = 0; i < addonGuis_.size(); ++i)
                    ggs.setSelection(addonGuis_[i]->getAddon().getId(), stagedStatuses_[i]);

                switch(policy_)
                {
                    default: break;
                    case AddonChangeAllowed::AllAndSaveToConfig: ggs.saveSettings(); break;
                    case AddonChangeAllowed::All:
                    case AddonChangeAllowed::WhitelistOnly:
                        // send message via msgboxresult
                        getParent()->msgMsgBoxResult(getID(), MsgboxResult::Yes);
                        break;
                }
            }
            close();
        }
        break;

        case ID_btAbort: // Discard changes
            close();
            break;

        case ID_btSavePreset:
        {
            std::map<unsigned, unsigned> states;
            for(unsigned i = 0; i < addonGuis_.size(); ++i)
                states[static_cast<unsigned>(addonGuis_[i]->getAddon().getId())] = stagedStatuses_[i];
            WINDOWMANAGER.show(std::make_unique<iwSaveAddonPreset>(std::move(states)));
        }
        break;

        case ID_btLoadPreset:
            WINDOWMANAGER.show(std::make_unique<iwLoadAddonPreset>(
              [this](const std::map<unsigned, unsigned>& states) { applyAddonStates(states); }));
            break;

        case ID_btS2Defaults: // Load S2 Defaults
            if(auto* combo = OpenDropdown())
                combo->CancelInput();
            for(unsigned i = 0; i < addonGuis_.size(); ++i)
            {
                const Addon& addon = addonGuis_[i]->getAddon();
                if(!isReadOnly(addon.getId()))
                {
                    stagedStatuses_[i] = addon.getDefaultStatus();
                    addonGuis_[i]->setStatus(stagedStatuses_[i]);
                }
            }
            RefreshFilter();
            break;
    }
}

void iwAddons::updateView()
{
    const auto selection = static_cast<AddonCategory>(getCtrl<ctrlOptionGroup>(ID_grpAddonGroup)->getSelection());
    const bool changedOnly = getCtrl<ctrlCheck>(ID_changedOnly)->isChecked();
    const bool showDeveloper = getCtrl<ctrlCheck>(ID_showDeveloper)->isChecked();
    std::vector<Window*> matches;
    for(unsigned i = 0; i < addonGuis_.size(); ++i)
    {
        auto& gui = *addonGuis_[i];
        const auto& addon = gui.getAddon();
        const auto category = GetAddonCategory(addon.getId()).value_or(AddonCategory::Developer);
        const bool matchesCategory = selection == AddonCategory::All || category == selection;
        const bool matchesChanged = !changedOnly || stagedStatuses_[i] != addon.getDefaultStatus();
        if(matchesCategory && matchesChanged && (showDeveloper || category != AddonCategory::Developer))
            matches.push_back(&gui.getWindow());
        gui.getWindow().setVisible(false);
        auto* effect = gui.getWindow().getCtrl<ctrlText>(4);
        switch(GetAddonDifficulty(addon, stagedStatuses_[i]))
        {
            case AddonDifficulty::Neutral: effect->setText(""); break;
            case AddonDifficulty::Easier: effect->setText(_("Easier")); break;
            case AddonDifficulty::Harder: effect->setText(_("Harder")); break;
        }
    }
    // Range must be updated before reading the position: a filter can shorten the last page.
    auto* scrollbar = getCtrl<ctrlScrollBar>(ID_scroll);
    scrollbar->setRange(static_cast<unsigned short>(matches.size()));
    const unsigned start = scrollbar->getScrollPos();
    const unsigned end = std::min<unsigned>(matches.size(), start + scrollbar->getPageSize());
    for(unsigned i = start; i < end; ++i)
    {
        matches[i]->setPos({0, 110 + static_cast<int>((i - start) * AddonGuiLineHeight)});
        matches[i]->setVisible(true);
    }
    getCtrl<ctrlText>(ID_empty)->setVisible(matches.empty());
}

void iwAddons::RefreshFilter()
{
    if(auto* combo = OpenDropdown())
        combo->CancelInput();
    getCtrl<ctrlScrollBar>(ID_scroll)->setScrollPos(0);
    updateView();
}

Window* iwAddons::OpenDropdown() const
{
    for(const auto& gui : addonGuis_)
    {
        auto* combo = gui->getWindow().getCtrl<ctrlComboBox>(2);
        if(combo && combo->IsListOpen())
            return combo;
    }
    return nullptr;
}

Window* iwAddons::SwitchPadTab(const int direction)
{
    // Browsing is still pending: neither shoulder may silently accept or discard it.
    if(auto* combo = OpenDropdown())
        return combo;
    auto* tabs = getCtrl<ctrlOptionGroup>(ID_grpAddonGroup);
    const unsigned count = getCtrl<ctrlCheck>(ID_showDeveloper)->isChecked() ? 7 : 6;
    const unsigned current = tabs->getSelection();
    const unsigned next = direction < 0 ? (current + count - 1) % count : (current + 1) % count;
    tabs->setSelection(next, true);
    return tabs->getCtrl<ctrlButton>(next);
}

void iwAddons::msgCheckboxChange(const unsigned ctrl_id, const bool checked)
{
    if(ctrl_id == ID_showDeveloper)
    {
        auto* tabs = getCtrl<ctrlOptionGroup>(ID_grpAddonGroup);
        tabs->getCtrl<ctrlButton>(static_cast<unsigned>(AddonCategory::Developer))->setVisible(checked);
        if(!checked && tabs->getSelection() == static_cast<unsigned>(AddonCategory::Developer))
            tabs->setSelection(static_cast<unsigned>(AddonCategory::All));
    }
    RefreshFilter();
}

void iwAddons::msgGroupCheckboxChange(const unsigned group_id, unsigned /*ctrl_id*/, const bool checked)
{
    stagedStatuses_.at(group_id - ID_grpAddonsStart) = checked ? 1 : 0;
    updateView();
}

void iwAddons::msgGroupComboSelectItem(const unsigned group_id, unsigned /*ctrl_id*/, const unsigned selection)
{
    stagedStatuses_.at(group_id - ID_grpAddonsStart) = selection;
    updateView();
}

void iwAddons::applyAddonStates(const std::map<unsigned, unsigned>& states)
{
    if(auto* combo = OpenDropdown())
        combo->CancelInput();
    for(unsigned i = 0; i < addonGuis_.size(); ++i)
    {
        auto& gui = addonGuis_[i];
        const Addon& addon = gui->getAddon();
        if(!isReadOnly(addon.getId()))
        {
            const auto it = states.find(static_cast<unsigned>(addon.getId()));
            const unsigned rawStatus = (it != states.end()) ? it->second : addon.getDefaultStatus();
            const unsigned status = (rawStatus < addon.getNumOptions()) ? rawStatus : addon.getDefaultStatus();
            stagedStatuses_[i] = status;
            gui->setStatus(status);
        }
    }
    RefreshFilter();
}

bool iwAddons::isReadOnly(AddonId id) const
{
    return policy_ == AddonChangeAllowed::None
           || (policy_ == AddonChangeAllowed::WhitelistOnly && !helpers::contains(whitelistedAddons_, id));
}

void iwAddons::msgOptionGroupChange(const unsigned ctrl_id, const unsigned selection)
{
    if(ctrl_id == ID_grpAddonGroup)
    {
        (void)selection;
        RefreshFilter();
    }
}

/**
 *  get scrollbar notification
 */
void iwAddons::msgScrollChange(const unsigned /*ctrl_id*/, const unsigned short /*position*/)
{
    updateView();
}

bool iwAddons::msgWheelUp(const MouseCoords& /*mc*/)
{
    if(!OpenDropdown())
        getCtrl<ctrlScrollBar>(ID_scroll)->scroll(-2);
    return true;
}

bool iwAddons::msgWheelDown(const MouseCoords& /*mc*/)
{
    if(!OpenDropdown())
        getCtrl<ctrlScrollBar>(ID_scroll)->scroll(+2);
    return true;
}
